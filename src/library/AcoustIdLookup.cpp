#include "library/AcoustIdLookup.h"

#include "library/LibraryDatabase.h"
#include "library/MusicBrainz.h"
#include "media/CpuInfo.h"

#include <QCryptographicHash>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QScopeGuard>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QUrlQuery>
#include <QUuid>

#include <chrono>
#include <deque>
#include <future>
#include <limits>
#include <mutex>

namespace mampod {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct LookupResponse {
    QByteArray body;
    QString error;
    bool needsUserKey = false;
};

LookupResponse requestLookup(QNetworkAccessManager& manager, const QUrl& url, const QString& key,
                             const QString& userKey, const AudioFingerprint& fingerprint,
                             const std::atomic<bool>& cancel) {
    static std::mutex mutex;
    static auto nextRequest = Clock::time_point::min();
    std::unique_lock lock(mutex, std::defer_lock);
    while (!cancel && !lock.try_lock()) QThread::msleep(20);
    if (cancel) return {};

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    request.setRawHeader("User-Agent", "mamPod/" MAMPOD_VERSION " ( https://github.com/matmar2134/mamPod )");
    request.setRawHeader("Acoustid-App-Key", key.toUtf8());
    if (!userKey.isEmpty()) request.setRawHeader("Acoustid-User-Key", userKey.toUtf8());
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    const QByteArray form = "duration=" + QByteArray::number(fingerprint.duration)
        + "&fingerprint=" + QUrl::toPercentEncoding(QString::fromLatin1(fingerprint.encoded))
        + "&meta=recordings%20releasegroups%20compress";

    for (int backoff : {1, 2, 4, 8}) {
        while (!cancel && Clock::now() < nextRequest) QThread::msleep(20);
        if (cancel) return {};

        const std::unique_ptr<QNetworkReply> reply(manager.post(request, form));
        QEventLoop loop;
        bool timedOut = false;
        QTimer timeout;
        timeout.setSingleShot(true);
        QObject::connect(&timeout, &QTimer::timeout, reply.get(), [&] {
            timedOut = true;
            reply->abort();
        });
        QTimer cancellation;
        QObject::connect(&cancellation, &QTimer::timeout, reply.get(), [&] {
            if (cancel) reply->abort();
        });
        QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
        if (!reply->isFinished()) {
            timeout.start(20000);
            cancellation.start(25);
            loop.exec();
        }
        nextRequest = Clock::now() + 350ms;
        if (cancel) return {};

        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        const auto json = QJsonDocument::fromJson(body).object();
        const auto error = json.value("error").toObject();
        const int code = error.value("code").toInt();
        const QString message = error.value("message").toString();
        if (status == 503 || status == 429 || code == 14 ||
            message.contains(QStringLiteral("rate limit"), Qt::CaseInsensitive)) {
            const QByteArray header = reply->rawHeader("Retry-After");
            bool valid = false;
            const int seconds = header.toInt(&valid);
            const auto date = QDateTime::fromString(QString::fromLatin1(header), Qt::RFC2822Date);
            const qint64 retryAfter = valid ? seconds : QDateTime::currentDateTimeUtc().secsTo(date);
            nextRequest = Clock::now() + std::chrono::seconds(qMax<qint64>(backoff, retryAfter));
            continue;
        }
        if (code == 21 || code == 6 || error.value("name").toString() == "user_key_required")
            return {{}, QObject::tr("AcoustID needs a valid user key."), true};
        if (timedOut) return {{}, QObject::tr("AcoustID did not respond in time.")};
        if (!message.isEmpty()) return {{}, QObject::tr("AcoustID returned an error: %1").arg(message)};
        if (status == 0) return {{}, QObject::tr("Could not reach AcoustID.")};
        if (status != 200) return {{}, QObject::tr("AcoustID returned HTTP %1.").arg(status)};
        if (json.value("status").toString() != "ok" || !json.value("results").isArray())
            return {{}, QObject::tr("AcoustID returned an unreadable response.")};
        return {body, {}};
    }
    return {{}, QObject::tr("AcoustID is busy. Try again later.")};
}

QJsonObject bestRecording(const QByteArray& response, int duration) {
    QJsonObject best;
    double bestScore = 0;
    qint64 bestDifference = std::numeric_limits<qint64>::max();
    const auto results = QJsonDocument::fromJson(response).object().value("results").toArray();
    for (const auto& result : results) {
        const auto match = result.toObject();
        const double score = match.value("score").toDouble();
        const auto recordings = match.value("recordings").toArray();
        for (const auto& value : recordings) {
            const auto recording = value.toObject();
            if (recording.value("title").toString().isEmpty() && QUuid(recording.value("id").toString()).isNull())
                continue;
            const qint64 difference = qAbs(qint64(recording.value("duration").toInt(duration)) - duration);
            if (score > bestScore || (score == bestScore && difference < bestDifference)) {
                best = recording;
                bestScore = score;
                bestDifference = difference;
            }
        }
    }
    return best;
}

QJsonObject preferredGroup(const QJsonArray& groups) {
    for (const auto& item : groups) {
        const auto group = item.toObject();
        if (group.value("type").toString() == "Album" && !group.value("title").toString().isEmpty())
            return group;
    }
    return groups.isEmpty() ? QJsonObject{} : groups.first().toObject();
}

QJsonObject preferredRelease(const QJsonArray& releases, const QJsonObject& group) {
    QJsonObject best;
    int bestRank = -1;
    QString bestDate;
    const QString groupId = group.value("id").toString();
    for (const auto& item : releases) {
        const auto release = item.toObject();
        const auto releaseGroup = release.value("release-group").toObject();
        const QString date = release.value("date").toString();
        const bool sameGroup = !groupId.isEmpty() && groupId == releaseGroup.value("id").toString();
        const int rank = 4 * sameGroup + 2 * (release.value("status").toString() == "Official")
            + (releaseGroup.value("primary-type").toString() == "Album" &&
               releaseGroup.value("secondary-types").toArray().isEmpty());
        if (rank > bestRank || (rank == bestRank && !date.isEmpty() && (bestDate.isEmpty() || date < bestDate))) {
            best = release;
            bestRank = rank;
            bestDate = date;
        }
    }
    return best;
}

int trackPosition(const QJsonObject& release, const QString& recordingId) {
    const auto media = release.value("media").toArray();
    for (const auto& item : media) {
        const auto tracks = item.toObject().value("tracks").toArray();
        for (const auto& value : tracks) {
            const auto track = value.toObject();
            if (track.value("recording").toObject().value("id").toString() == recordingId)
                return track.value("position").toInt();
        }
    }
    return 0;
}

QJsonObject suggest(const QJsonObject& acoustId, const QString& musicBrainz, QNetworkAccessManager& manager,
                    QNetworkDiskCache& cache, const std::atomic<bool>& cancel) {
    if (acoustId.isEmpty()) return {};

    auto fetch = [&](const QString& entity, const QString& id, const QString& includes) {
        if (QUuid(id).isNull()) return QJsonObject{};
        QUrl url = musicbrainz::serviceUrl(musicBrainz, QStringLiteral("/ws/2/") + entity + u'/' + id);
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("inc"), includes);
        query.addQueryItem(QStringLiteral("fmt"), QStringLiteral("json"));
        url.setQuery(query);
        const auto response = musicbrainz::search(manager, cache, url, cancel);
        return QJsonDocument::fromJson(response.body).object();
    };

    const auto id = acoustId.value("id").toString();
    const auto group = preferredGroup(acoustId.value("releasegroups").toArray());
    const auto recording = fetch(QStringLiteral("recording"), id,
                                 QStringLiteral("artist-credits+releases+release-groups"));
    const auto release = preferredRelease(recording.value("releases").toArray(), group);
    int position = trackPosition(release, id);
    if (position == 0 && !cancel) {
        const auto detail = fetch(QStringLiteral("release"), release.value("id").toString(), QStringLiteral("recordings"));
        position = trackPosition(detail, id);
    }

    QString artist = musicbrainz::artistCredit(recording);
    if (artist.isEmpty()) {
        QStringList names;
        const auto artists = acoustId.value("artists").toArray();
        for (const auto& item : artists) {
            const auto name = item.toObject().value("name").toString();
            if (!name.isEmpty()) names.append(name);
        }
        artist = names.join(QStringLiteral(", "));
    }
    const auto releaseGroup = release.value("release-group").toObject();
    const int firstYear = releaseGroup.value("first-release-date").toString().left(4).toInt();
    const int releaseYear = release.value("date").toString().left(4).toInt();
    return {
        {"title", acoustId.value("title").toString(recording.value("title").toString())},
        {"artist", artist},
        {"album", release.value("title").toString(group.value("title").toString())},
        {"trackNumber", position},
        {"year", firstYear > 0 ? firstYear : releaseYear > 0 ? releaseYear : group.value("year").toInt()},
    };
}

} // namespace

TrackEdit SoundSuggestion::editFor(const Track& track) const {
    TrackEdit edit;
    edit.trackIds = {track.id};
    // TagReader uses the filename when a file has no title tag.
    if (!title.isEmpty() && (title != track.title || title == QFileInfo(track.localPath).completeBaseName()))
        edit.fields.insert(TrackField::Title, title);
    if (!artist.isEmpty() && artist != track.artist) edit.fields.insert(TrackField::Artist, artist);
    if (!album.isEmpty() && album != track.album) edit.fields.insert(TrackField::Album, album);
    if (trackNumber > 0 && trackNumber != track.trackNumber) edit.fields.insert(TrackField::TrackNumber, trackNumber);
    if (year > 0 && year != track.year) edit.fields.insert(TrackField::Year, year);
    return edit;
}

AcoustIdLookup::AcoustIdLookup(const QString& clientKey, const QString& userKey, FingerprintReader fingerprint)
    : m_clientKey(clientKey), m_userKey(userKey), m_fingerprint(std::move(fingerprint)) {}

QString AcoustIdLookup::configuredClientKey() {
    return QStringLiteral(MAMPOD_ACOUSTID_KEY);
}

void AcoustIdLookup::setServiceUrls(const QString& acoustId, const QString& musicBrainz) {
    m_acoustId = acoustId;
    m_musicBrainz = musicBrainz;
}

AcoustIdLookup::Outcome AcoustIdLookup::lookUp(LibraryDatabase& db, const QList<Track>& tracks,
                                               const std::atomic<bool>& cancel, const Found& found,
                                               int processingThreads) const {
    QNetworkAccessManager manager;
    QNetworkAccessManager musicBrainzManager;
    auto& musicBrainzCache = musicbrainz::installCache(musicBrainzManager);
    const QUrl url = musicbrainz::serviceUrl(m_acoustId, QStringLiteral("/v2/lookup"));
    struct Song {
        QString path;
        qint64 size = 0;
        qint64 modifiedMs = 0;
        LibraryDatabase::SoundLookup cached;
        std::future<AudioFingerprint> future;
        QString error;
    };
    std::atomic<bool> stop{false};
    QThreadPool pool;
    const int threads = CpuInfo::effectiveProcessingThreads(processingThreads);
    pool.setMaxThreadCount(threads);
    const auto stopWorkers = qScopeGuard([&] {
        stop = true;
        pool.clear();
    });

    // Keep the decoders a few songs ahead of the serial requests without
    // accumulating fingerprints for the whole selection.
    const qsizetype lookAhead = 2 * qsizetype(threads);
    std::deque<Song> pending;
    qsizetype submitted = 0;
    auto fillQueue = [&] {
        while (!cancel && submitted < tracks.size() && qsizetype(pending.size()) < lookAhead) {
            const auto& track = tracks.at(submitted++);
            const QFileInfo file(track.localPath);
            auto& song = pending.emplace_back();
            song.path = track.localPath;
            if (!file.isFile()) {
                song.error = QObject::tr("The song file is missing.");
                continue;
            }
            song.size = file.size();
            song.modifiedMs = file.lastModified().toMSecsSinceEpoch();
            song.cached = db.soundLookup(song.path, song.size, song.modifiedMs);
            if (!song.cached.response.isEmpty()) continue;
            const qint64 lengthMs = track.sizeBytes == song.size && track.sourceModifiedMs == song.modifiedMs
                ? track.lengthMs : 0;
            std::packaged_task<AudioFingerprint()> task([this, path = song.path, lengthMs, &stop] {
                return m_fingerprint(path, lengthMs, stop);
            });
            song.future = task.get_future();
            pool.start(std::move(task));
        }
    };
    fillQueue();
    for (int index = 0; !pending.empty() && !cancel; ++index) {
        const bool fingerprinted = pending.front().future.valid();
        if (fingerprinted) {
            while (!cancel && pending.front().future.wait_for(25ms) != std::future_status::ready) {}
            if (cancel) break;
        }
        auto song = std::move(pending.front());
        pending.pop_front();
        fillQueue();
        auto& cached = song.cached;
        SoundSuggestion result;
        result.error = song.error;
        result.size = song.size;
        result.modifiedMs = song.modifiedMs;
        int duration = tracks.at(index).lengthMs / 1000;
        if (fingerprinted) {
            const auto fingerprint = song.future.get();
            result.error = fingerprint.error;
            duration = fingerprint.duration;
            const QFileInfo file(song.path);
            if (!file.isFile() || file.size() != song.size || file.lastModified().toMSecsSinceEpoch() != song.modifiedMs)
                result.error = QObject::tr("The song file changed during identification.");
            if (result.error.isEmpty() && !fingerprint.encoded.isEmpty()) {
                const QByteArray hash = QCryptographicHash::hash(fingerprint.encoded, QCryptographicHash::Sha256);
                cached = db.soundLookup(hash);
                if (cached.response.isEmpty()) {
                    const auto response = requestLookup(manager, url, m_clientKey, m_userKey, fingerprint, cancel);
                    if (cancel) break;
                    if (response.needsUserKey) return Outcome::UserKeyNeeded;
                    result.error = response.error;
                    if (!response.body.isEmpty()) {
                        cached = {hash, response.body, {}};
                        if (!db.saveSoundLookup(cached))
                            result.error = QObject::tr("Could not save the identification result.");
                    }
                }
            }
        }
        if (!cached.response.isEmpty() && result.error.isEmpty()) {
            if (cached.suggestion.isEmpty()) {
                const auto metadata = suggest(bestRecording(cached.response, duration), m_musicBrainz,
                                              musicBrainzManager, musicBrainzCache, cancel);
                if (cancel) break;
                cached.suggestion = QJsonDocument(metadata).toJson(QJsonDocument::Compact);
                if (!db.saveSoundLookup(cached))
                    result.error = QObject::tr("Could not save the song suggestion.");
            }
            if (fingerprinted && result.error.isEmpty() &&
                !db.linkSoundLookup(song.path, song.size, song.modifiedMs, cached.fingerprint))
                result.error = QObject::tr("Could not cache the song file.");
            const auto metadata = QJsonDocument::fromJson(cached.suggestion).object();
            result.title = metadata.value("title").toString();
            result.artist = metadata.value("artist").toString();
            result.album = metadata.value("album").toString();
            result.trackNumber = metadata.value("trackNumber").toInt();
            result.year = metadata.value("year").toInt();
        }
        found(index, result);
    }
    return Outcome::Finished;
}

} // namespace mampod
