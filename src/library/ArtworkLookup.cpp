#include "ArtworkLookup.h"
#include "LibrarySession.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkDiskCache>
#include <QNetworkReply>
#include <QPainter>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QThread>
#include <QTimer>
#include <QUrlQuery>

#include <chrono>
#include <mutex>

namespace mampod {

QImage prepareArtwork(const QImage& source) {
    if (source.isNull())
        return {};
    QImage image = source;
    if (std::max(image.width(), image.height()) > kArtworkMaxSide)
        image = image.scaled(kArtworkMaxSide, kArtworkMaxSide, Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);
    if (!image.hasAlphaChannel())
        return image.convertToFormat(QImage::Format_RGB888);

    QImage opaque(image.size(), QImage::Format_RGB888);
    opaque.fill(Qt::white);
    QPainter painter(&opaque);
    painter.drawImage(0, 0, image);
    painter.end();
    return opaque;
}

bool saveArtworkJpeg(const QImage& image, const QString& path, QString* error) {
    if (error)
        error->clear();
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        QImageWriter writer(&file, "jpeg");
        writer.setQuality(90);
        if (!writer.write(prepareArtwork(image))) {
            if (error)
                *error = writer.errorString();
            return false;
        }
        if (file.commit())
            return true;
    }
    if (error)
        *error = file.errorString();
    return false;
}

QStringList folderArtworkFiles(const QString& folder) {
    struct Match {
        QString path;
        int preference;
        qint64 pixels;
    };
    const QStringList names{"cover", "folder", "front", "album"};
    const QStringList extensions{"jpg", "jpeg", "png"};
    QList<Match> matches;
    for (const QFileInfo& file : QDir(folder).entryInfoList(QDir::Files, QDir::Name)) {
        const QString name = file.completeBaseName().toCaseFolded();
        const auto preference = names.indexOf(name);
        if ((!name.startsWith("albumart") && preference < 0)
            || !extensions.contains(file.suffix().toCaseFolded()))
            continue;
        const QImage image(file.absoluteFilePath());
        if (image.width() >= 50 && image.height() >= 50)
            matches.append({file.absoluteFilePath(), int(preference < 0 ? names.size() : preference),
                            qint64(image.width()) * image.height()});
    }
    std::stable_sort(matches.begin(), matches.end(), [](const Match& a, const Match& b) {
        if (a.preference != b.preference)
            return a.preference < b.preference;
        return a.pixels > b.pixels;
    });
    QStringList paths;
    for (const auto& match : matches)
        paths.append(match.path);
    return paths;
}

namespace {

constexpr int candidateLimit = 4;
constexpr auto userAgent = "mamPod/" MAMPOD_VERSION " ( https://github.com/matmar2134/mamPod )";

QString lucenePhrase(const QString& value) {
    static const QString special = QStringLiteral("+-&|!(){}[]^\"~*?:\\/");
    QString escaped;
    for (QChar ch : value) {
        if (special.contains(ch))
            escaped += u'\\';
        escaped += ch;
    }
    return u'"' + escaped + u'"';
}

QUrl serviceUrl(QString base, const QString& path) {
    while (base.endsWith(u'/'))
        base.chop(1);
    return QUrl(base + path);
}

bool waitForMusicBrainz(const std::atomic<bool>& cancel) {
    using Clock = std::chrono::steady_clock;
    static std::mutex mutex;
    static Clock::time_point nextRequest = Clock::time_point::min();
    while (!cancel) {
        {
            const std::lock_guard lock(mutex);
            const auto now = Clock::now();
            if (now >= nextRequest) {
                nextRequest = now + std::chrono::seconds(1);
                return true;
            }
        }
        QThread::msleep(10);
    }
    return false;
}

struct Response {
    int status = 0;
    QByteArray body;
    QString error;
};

Response get(QNetworkAccessManager& manager, const QUrl& url, bool musicBrainz) {
    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", userAgent);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                         musicBrainz ? QNetworkRequest::AlwaysNetwork : QNetworkRequest::PreferCache);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, !musicBrainz);
    std::unique_ptr<QNetworkReply> reply(manager.get(request));
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    bool timedOut = false;
    QObject::connect(&timeout, &QTimer::timeout, reply.get(), [&] {
        timedOut = true;
        reply->abort();
    });
    if (!reply->isFinished()) {
        timeout.start(20000);
        loop.exec();
    }
    Response response;
    response.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (timedOut)
        response.error = QObject::tr("Request timed out");
    else if (reply->error() != QNetworkReply::NoError)
        response.error = reply->errorString();
    else
        response.body = reply->readAll();
    return response;
}

Response search(QNetworkAccessManager& manager, QNetworkDiskCache& cache, const QUrl& url,
                const std::atomic<bool>& cancel) {
    const auto metadata = cache.metaData(url);
    if (metadata.expirationDate() > QDateTime::currentDateTimeUtc()) {
        const std::unique_ptr<QIODevice> cached(cache.data(url));
        if (cached)
            return {200, cached->readAll(), {}};
    }

    if (!waitForMusicBrainz(cancel))
        return {};
    Response response = get(manager, url, true);
    // 503 means MusicBrainz is limiting requests from this address (other
    // programs on the network may share it). Back off and try again.
    for (int wait = 2; response.status == 503 && wait <= 8; wait *= 2) {
        const auto retryAt = std::chrono::steady_clock::now() + std::chrono::seconds(wait);
        while (!cancel && std::chrono::steady_clock::now() < retryAt)
            QThread::msleep(20);
        if (!waitForMusicBrainz(cancel))
            return {};
        response = get(manager, url, true);
    }
    if (response.status == 200 && response.error.isEmpty()) {
        QNetworkCacheMetaData entry;
        entry.setUrl(url);
        entry.setSaveToDisk(true);
        entry.setRawHeaders({{"Content-Type", "application/json"}});
        entry.setExpirationDate(QDateTime::currentDateTimeUtc().addDays(7));
        if (auto* output = cache.prepare(entry)) {
            output->write(response.body);
            cache.insert(output);
        }
    }
    return response;
}

struct ReleaseGroup {
    QString id;
    QString title;
    QString artist;
    QString year;
    int score;
};

// Letters and digits only, so "Don't" matches "Don’t" and "AM." matches "AM".
QString titleKey(const QString& title) {
    QString key;
    for (QChar ch : title.toCaseFolded())
        if (ch.isLetterOrNumber()) key += ch;
    return key;
}

QList<ReleaseGroup> rankGroups(const QByteArray& json, const AlbumQuery& album, bool compilation) {
    QList<ReleaseGroup> groups;
    QList<ReleaseGroup> similar;  // other titles, used only without an exact match
    const QString wanted = titleKey(album.album);
    const QString wantedArtist = titleKey(album.artist.section(u';', 0, 0));
    const auto results = QJsonDocument::fromJson(json).object().value("release-groups").toArray();
    static const QRegularExpression idPattern(
        QStringLiteral("^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$"));
    for (const auto& result : results) {
        const auto group = result.toObject();
        const QString id = group.value("id").toString();
        if (!idPattern.match(id).hasMatch())
            continue;
        const QString title = group.value("title").toString();
        const QString year = group.value("first-release-date").toString().left(4);
        int score = group.value("score").toVariant().toInt();
        const bool exact = !wanted.isEmpty() && titleKey(title) == wanted;
        if (exact)
            score += 15;
        if (group.value("primary-type").toString() == "Album")
            score += 5;
        if (album.year > 0 && year.toInt() == album.year)
            score += 10;
        if (compilation && group.value("secondary-types").toArray().contains("Compilation"))
            score += 15;
        if (score < 85)
            continue;
        QString artist;
        bool sameArtist = compilation;
        const auto credits = group.value("artist-credit").toArray();
        for (const auto& credit : credits) {
            const auto item = credit.toObject();
            const QString name = item.value("name").toString(item.value("artist").toObject().value("name").toString());
            sameArtist = sameArtist || titleKey(name) == wantedArtist;
            artist += name + item.value("joinphrase").toString();
        }
        sameArtist = sameArtist || titleKey(artist) == wantedArtist;
        if (exact)
            groups.append({id, title, artist, year, score});
        else if (sameArtist)  // another title is only worth showing from the same artist
            similar.append({id, title, artist, year, score});
    }
    // A sampler or a single that shares words with the album has a different
    // cover; offer those only when nothing has the album's own title.
    if (groups.isEmpty())
        groups = similar;
    std::stable_sort(groups.begin(), groups.end(), [](const ReleaseGroup& a, const ReleaseGroup& b) {
        return a.score > b.score;
    });
    return groups;
}

void appendCandidate(QList<ArtworkCandidate>& candidates, QSet<QByteArray>& hashes,
                     ArtworkCandidate::Source source, const QString& description,
                     const QString& url, const QImage& original) {
    const QImage image = prepareArtwork(original);
    if (image.isNull())
        return;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (int row = 0; row < image.height(); ++row) {
        hash.addData(QByteArrayView(reinterpret_cast<const char*>(image.constScanLine(row)),
                                    qsizetype(image.width()) * 3));
    }
    const QByteArray key = QByteArray::number(image.width()) + ':' + hash.result();
    if (!hashes.contains(key)) {
        hashes.insert(key);
        candidates.append({source, description, url, image, original.size()});
    }
}

} // namespace

struct ArtworkLookup::Private {
    QString musicBrainz = QStringLiteral("https://musicbrainz.org");
    QString coverArtArchive = QStringLiteral("https://coverartarchive.org");
};

ArtworkLookup::ArtworkLookup(QObject* parent) : QObject(parent), d(std::make_unique<Private>()) {
    qRegisterMetaType<QList<ArtworkCandidate>>();
}

ArtworkLookup::~ArtworkLookup() = default;

void ArtworkLookup::setServiceUrls(const QString& musicBrainz, const QString& coverArtArchive) {
    d->musicBrainz = musicBrainz;
    d->coverArtArchive = coverArtArchive;
}

void ArtworkLookup::lookUp(const QList<AlbumQuery>& albums, bool online) {
    QNetworkAccessManager manager;
    auto* cache = new QNetworkDiskCache(&manager);
    cache->setCacheDirectory(QFileInfo(LibrarySession::defaultPath()).dir().filePath("artwork-cache"));
    cache->setMaximumCacheSize(200 * 1024 * 1024);
    manager.setCache(cache);

    for (int index = 0; index < albums.size() && !m_cancel; ++index) {
        const auto& album = albums.at(index);
        QList<ArtworkCandidate> candidates;
        QSet<QByteArray> hashes;
        QString error;
        for (const QString& folder : album.folders) {
            if (m_cancel || candidates.size() == candidateLimit)
                break;
            for (const QString& path : folderArtworkFiles(folder)) {
                if (m_cancel || candidates.size() == candidateLimit)
                    break;
                appendCandidate(candidates, hashes, ArtworkCandidate::Source::Folder,
                                QFileInfo(path).fileName(), {}, QImage(path));
            }
        }
        if (online && !m_cancel && candidates.size() < candidateLimit) {
            // "A;B" holds several album artists; search for the first.
            const QString artist = album.artist.section(u';', 0, 0).trimmed();
            const bool compilation = artist.isEmpty()
                || artist.compare(QStringLiteral("Various Artists"), Qt::CaseInsensitive) == 0;
            QString phrase = QStringLiteral("releasegroup:") + lucenePhrase(album.album.trimmed());
            if (!compilation)
                phrase += QStringLiteral(" AND artist:") + lucenePhrase(artist);
            QUrl url = serviceUrl(d->musicBrainz, QStringLiteral("/ws/2/release-group/"));
            // Encode literal percent signs and plus signs too. QUrlQuery preserves
            // existing percent escapes and leaves '+' untouched.
            QUrlQuery query;
            query.addQueryItem("query", QString::fromLatin1(QUrl::toPercentEncoding(phrase)));
            query.addQueryItem("fmt", "json");
            query.addQueryItem("limit", "10");
            url.setQuery(query);
            const auto response = search(manager, *cache, url, m_cancel);
            if (!m_cancel && response.status == 503)
                error = tr("MusicBrainz is busy. Try again in a minute.");
            else if (!m_cancel && !response.error.isEmpty())
                error = tr("Couldn't reach MusicBrainz. Check your internet connection.");
            for (const auto& group : rankGroups(response.body, album, compilation)) {
                if (m_cancel || candidates.size() == candidateLimit)
                    break;
                const QString path = QStringLiteral("/release-group/") + group.id + u'/';
                auto cover = get(manager, serviceUrl(d->coverArtArchive, path + "front-1200"), false);
                if (cover.status == 404 && !m_cancel)
                    cover = get(manager, serviceUrl(d->coverArtArchive, path + "front-500"), false);
                if (cover.status != 404 && !cover.error.isEmpty() && error.isEmpty())
                    error = tr("Couldn't download some covers from the Cover Art Archive.");
                QString description = group.title;
                if (!group.artist.isEmpty())
                    description += QStringLiteral(" \u2014 ") + group.artist;
                if (!group.year.isEmpty())
                    description += QStringLiteral(" (%1)").arg(group.year);
                appendCandidate(candidates, hashes, ArtworkCandidate::Source::Online, description,
                                QStringLiteral("https://musicbrainz.org/release-group/") + group.id,
                                QImage::fromData(cover.body));
            }
        }
        Q_EMIT albumFound(index, candidates, error);
        Q_EMIT progress(index + 1, int(albums.size()));
    }
    m_cancel = false;
    Q_EMIT finished();
}

} // namespace mampod
