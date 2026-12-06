#include "MusicBrainz.h"
#include "LibrarySession.h"

#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkDiskCache>
#include <QNetworkReply>
#include <QThread>
#include <QTimer>

#include <chrono>
#include <memory>
#include <mutex>

namespace mampod::musicbrainz {

namespace {
constexpr auto userAgent = "mamPod/" MAMPOD_VERSION " ( https://github.com/matmar2134/mamPod )";

} // namespace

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

static bool waitForMusicBrainz(const std::atomic<bool>& cancel) {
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

Response get(QNetworkAccessManager& manager, const QUrl& url, bool musicBrainz,
             const std::atomic<bool>& cancel) {
    if (cancel) return {};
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
    QTimer cancellation;
    QObject::connect(&cancellation, &QTimer::timeout, reply.get(), [&] {
        if (cancel) reply->abort();
    });
    if (!reply->isFinished()) {
        cancellation.start(25);
        timeout.start(20000);
        loop.exec();
    }
    if (cancel) return {};
    Response response;
    response.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    response.timedOut = timedOut;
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
        if (cached) {
            const QByteArray body = cached->readAll();
            if (QJsonDocument::fromJson(body).isObject()) return {200, body, {}};
        }
        cache.remove(url);
    }

    if (!waitForMusicBrainz(cancel))
        return {};
    Response response = get(manager, url, true, cancel);
    // 503 means MusicBrainz is limiting requests from this address (other
    // programs on the network may share it). Back off and try again.
    for (int wait = 2; response.status == 503 && wait <= 8; wait *= 2) {
        const auto retryAt = std::chrono::steady_clock::now() + std::chrono::seconds(wait);
        while (!cancel && std::chrono::steady_clock::now() < retryAt)
            QThread::msleep(20);
        if (!waitForMusicBrainz(cancel))
            return {};
        response = get(manager, url, true, cancel);
    }
    if (response.status == 200 && response.error.isEmpty() && QJsonDocument::fromJson(response.body).isObject()) {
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

// Letters and digits only, so "Don't" matches "Don’t" and "AM." matches "AM".
QString titleKey(const QString& title) {
    QString key;
    for (QChar ch : title.toCaseFolded())
        if (ch.isLetterOrNumber()) key += ch;
    return key;
}

QString artistCredit(const QJsonObject& entity) {
    QString artist;
    const auto credits = entity.value("artist-credit").toArray();
    for (const auto& credit : credits) {
        const auto item = credit.toObject();
        artist += item.value("name").toString(item.value("artist").toObject().value("name").toString());
        artist += item.value("joinphrase").toString();
    }
    return artist;
}

QNetworkDiskCache& installCache(QNetworkAccessManager& manager) {
    auto* cache = new QNetworkDiskCache(&manager);
    cache->setCacheDirectory(QFileInfo(LibrarySession::defaultPath()).dir().filePath("artwork-cache"));
    cache->setMaximumCacheSize(200 * 1024 * 1024);
    manager.setCache(cache);
    return *cache;
}

} // namespace mampod::musicbrainz
