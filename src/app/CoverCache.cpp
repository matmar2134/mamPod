#include "app/CoverCache.h"

#include "library/ArtworkLookup.h"
#include "media/ConversionCache.h"
#include "media/TagReader.h"

#include <QBuffer>
#include <QCache>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QMutex>
#include <QPointer>
#include <QPromise>
#include <QSaveFile>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>
#include <QWindow>

#include <atomic>
#include <cmath>
#include <limits>

namespace mampod {
namespace {

constexpr qint64 diskLimit = 200 * 1024 * 1024;
constexpr qsizetype memoryLimit = 150 * 1024 * 1024;
const QColor defaultTint(48, 48, 48);

struct CoverKey {
    bool library;
    quint64 id;
    QString path;
    qint64 modifiedMs;
    bool operator==(const CoverKey&) const = default;
};

size_t qHash(const CoverKey& key, size_t seed = 0) {
    return qHashMulti(seed, key.library, key.id, key.path, key.modifiedMs);
}

CoverKey keyFor(const CoverRequest& request) {
    if (!request.library) return {false, request.trackId, {}, 0};
    return {true, request.trackId, request.path, request.modifiedMs};
}

struct ThumbnailKey {
    CoverKey cover;
    int pixels;
    bool operator==(const ThumbnailKey&) const = default;
};

size_t qHash(const ThumbnailKey& key, size_t seed = 0) {
    return qHashMulti(seed, key.cover, key.pixels);
}

QThreadPool& coverWorkers() {
    static QThreadPool pool;
    static const bool configured = [] {
        pool.setMaxThreadCount(3);
        return true;
    }();
    Q_UNUSED(configured);
    return pool;
}

QImage fitCover(const QImage& source, int pixels) {
    return source.scaled(pixels, pixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

double linearChannel(int value) {
    const double channel = value / 255.0;
    return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
}

double luminance(const QColor& color) {
    return 0.2126 * linearChannel(color.red()) + 0.7152 * linearChannel(color.green())
           + 0.0722 * linearChannel(color.blue());
}

QColor coverTint(const QImage& image) {
    const QImage sample = image.scaled(16, 16, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                              .convertToFormat(QImage::Format_RGB32);
    int red = 0;
    int green = 0;
    int blue = 0;
    for (int y = 0; y < sample.height(); ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(sample.constScanLine(y));
        for (int x = 0; x < sample.width(); ++x) {
            red += qRed(row[x]);
            green += qGreen(row[x]);
            blue += qBlue(row[x]);
        }
    }
    const int count = sample.width() * sample.height();
    if (!count) return defaultTint;
    QColor tint(red / count, green / count, blue / count);
    while (1.05 / (luminance(tint) + 0.05) < 4.5) tint = tint.darker(110);
    return tint;
}

struct DiskPath {
    std::atomic<quint64> generation{0};
    quint64 purged = 0; // protected by DiskCache::io
};

struct DiskCache {
    QMutex pathsMutex;
    QHash<QString, std::weak_ptr<DiskPath>> paths;
    QMutex io;
    QHash<QString, qint64> totals;

    std::shared_ptr<DiskPath> pathState(const QString& prefix) {
        QMutexLocker lock(&pathsMutex);
        auto& entry = paths[prefix];
        if (auto existing = entry.lock()) return existing;
        auto state = std::make_shared<DiskPath>();
        entry = state;
        return state;
    }

    void remove(const QFileInfo& file, const QString& directory) {
        if (QFile::remove(file.absoluteFilePath()) && totals.contains(directory))
            totals[directory] -= file.size();
    }

    void purge(const QString& directory, const QString& prefix, DiskPath& state) {
        const auto generation = state.generation.load();
        if (state.purged == generation) return;
        const QDir dir(directory);
        for (const auto& file : dir.entryInfoList({prefix + QStringLiteral("*.jpg")}, QDir::Files))
            remove(file, directory);
        state.purged = generation;
    }

    void trim(const QString& directory, qint64 growth) {
        const QDir dir(directory);
        const QStringList filter{QStringLiteral("*.jpg")};
        auto total = totals.find(directory);
        if (total == totals.end()) {
            qint64 bytes = 0;
            for (const auto& file : dir.entryInfoList(filter, QDir::Files)) bytes += file.size();
            total = totals.insert(directory, bytes);
        } else {
            *total += growth;
        }
        if (*total <= diskLimit) return;
        // Reads touch mtime; remove the oldest thumbnails first.
        for (const auto& file : dir.entryInfoList(filter, QDir::Files, QDir::Time | QDir::Reversed)) {
            remove(file, directory);
            if (*total <= diskLimit) break;
        }
    }
};

std::shared_ptr<DiskCache> diskCache() {
    static const auto cache = std::make_shared<DiskCache>();
    return cache;
}

QString diskDirectory() {
    return QDir(QFileInfo(ConversionCache::directory()).absolutePath()).filePath(QStringLiteral("covers"));
}

QString pathPrefix(const QString& path) {
    return QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256).toHex())
           + u'-';
}

struct LibraryJob {
    ThumbnailKey key;
    QString directory;
    QString prefix;
    std::shared_ptr<DiskCache> disk;
    std::shared_ptr<DiskPath> path;
    quint64 generation;
    std::atomic_bool canceled{false};

    bool obsolete() const { return canceled || path->generation != generation; }

    QImage load() const {
        const QString versionAndSize = QStringLiteral("1/%1/%2").arg(key.cover.modifiedMs).arg(key.pixels);
        const auto suffix = QCryptographicHash::hash(versionAndSize.toUtf8(), QCryptographicHash::Sha256).toHex();
        const QString filename = QDir(directory).filePath(prefix + QString::fromLatin1(suffix) + QStringLiteral(".jpg"));
        {
            QMutexLocker lock(&disk->io);
            if (obsolete()) return {};
            disk->purge(directory, prefix, *path);
            const QImage cached(filename);
            if (!cached.isNull()) {
                QFile file(filename);
                if (file.open(QIODevice::ReadWrite))
                    file.setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime);
                disk->trim(directory, 0);
                return cached;
            }
        }

        if (obsolete()) return {};
        QImage image = QImage::fromData(TagReader::readArtwork(key.cover.path));
        if (image.isNull()) {
            const auto candidates = folderArtworkFiles(QFileInfo(key.cover.path).absolutePath(), 1);
            for (const auto& candidate : candidates) {
                if (image.load(candidate)) break;
            }
        }
        if (image.isNull() || obsolete()) return {};
        image = fitCover(image, key.pixels);

        // Encode before taking the disk lock so other workers can read thumbnails.
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        if (buffer.open(QIODevice::WriteOnly) && image.save(&buffer, "JPEG", 88)) {
            QMutexLocker lock(&disk->io);
            if (obsolete()) return {};
            if (QDir().mkpath(directory)) {
                const qint64 previous = QFileInfo(filename).size();
                QSaveFile file(filename);
                if (file.open(QIODevice::WriteOnly) && file.write(jpeg) == jpeg.size() && file.commit())
                    disk->trim(directory, jpeg.size() - previous);
            }
        }
        return image;
    }
};

}  // namespace

struct CoverCache::State {
    explicit State(CoverCache* owner) : owner(owner) {
        batchTimer.setSingleShot(true);
        batchTimer.setInterval(30);
        QObject::connect(&batchTimer, &QTimer::timeout, owner, [this] { sendDeviceBatches(); });
    }

    CoverCache* owner;
    const QString directory = diskDirectory();
    QCache<ThumbnailKey, QPixmap> pixmaps{memoryLimit};
    QHash<CoverKey, QColor> colors;
    QSet<CoverKey> missing;
    QMultiHash<quint64, QString> pathsByTrack;
    QHash<ThumbnailKey, std::shared_ptr<LibraryJob>> libraryJobs;
    int priority = 0;

    QTimer batchTimer;
    std::function<void(const QList<quint64>&, int)> deviceLoader;
    QHash<int, QSet<quint64>> deviceQueued;
    QHash<int, QSet<quint64>> deviceInFlight;

    void remember(const ThumbnailKey& key, const QImage& image) {
        if (image.isNull()) {
            if (!colors.contains(key.cover)) missing.insert(key.cover);
            return;
        }
        missing.remove(key.cover);
        if (!colors.contains(key.cover)) colors.insert(key.cover, coverTint(image));
        auto pixmap = QPixmap::fromImage(image);
        pixmaps.insert(key, new QPixmap(pixmap),
                       qsizetype(pixmap.width()) * pixmap.height() * ((pixmap.depth() + 7) / 8));
    }

    void loadLibrary(const ThumbnailKey& key) {
        if (libraryJobs.contains(key)) return;
        if (!pathsByTrack.contains(key.cover.id, key.cover.path))
            pathsByTrack.insert(key.cover.id, key.cover.path);

        auto job = std::make_shared<LibraryJob>();
        job->key = key;
        job->directory = directory;
        job->prefix = pathPrefix(key.cover.path);
        job->disk = diskCache();
        job->path = job->disk->pathState(directory + u'/' + job->prefix);
        job->generation = job->path->generation;
        libraryJobs.insert(key, job);

        auto promise = std::make_shared<QPromise<QImage>>();
        promise->start();
        auto* watcher = new QFutureWatcher<QImage>(owner);
        QObject::connect(watcher, &QFutureWatcher<QImage>::finished, owner, [this, watcher, job] {
            watcher->deleteLater();
            const auto& key = job->key;
            if (libraryJobs.value(key) != job) return;
            libraryJobs.remove(key);
            if (job->obsolete()) return;
            remember(key, watcher->result());
            Q_EMIT owner->coverReady(true, key.cover.id);
        });
        watcher->setFuture(promise->future());
        coverWorkers().start([job, promise] {
            promise->addResult(job->load());
            promise->finish();
        }, ++priority);
    }

    void queueDevice(const ThumbnailKey& key) {
        const auto active = deviceInFlight.constFind(key.pixels);
        if (active != deviceInFlight.cend() && active->contains(key.cover.id)) return;
        deviceQueued[key.pixels].insert(key.cover.id);
        if (deviceLoader && !batchTimer.isActive()) batchTimer.start();
    }

    void sendDeviceBatches() {
        if (!deviceLoader) return;
        const auto sizes = deviceQueued.keys();
        QPointer<CoverCache> alive(owner);
        for (int pixels : sizes) {
            const auto loader = deviceLoader;
            if (!loader) return;
            if (deviceInFlight.contains(pixels)) continue;
            auto ids = deviceQueued.take(pixels);
            if (ids.isEmpty()) continue;
            const auto requested = ids.values();
            deviceInFlight.insert(pixels, std::move(ids));
            loader(requested, pixels);
            if (!alive) return;
        }
    }
};

CoverCache::CoverCache(QObject* parent) : QObject(parent), m_state(std::make_unique<State>(this)) {}

CoverCache::~CoverCache() {
    for (const auto& job : std::as_const(m_state->libraryJobs)) job->canceled = true;
}

QPixmap CoverCache::cover(const CoverRequest& request, int size) {
    if (size <= 0 || (request.library ? request.path.isEmpty() : !request.trackId)) return {};
    const auto* widget = qobject_cast<const QWidget*>(parent());
    const auto* window = qobject_cast<const QWindow*>(parent());
    const qreal dpr = widget ? widget->devicePixelRatioF()
                             : window ? window->devicePixelRatio() : qGuiApp->devicePixelRatio();
    const qreal pixels = size * dpr;
    if (pixels < 1 || pixels >= std::numeric_limits<int>::max()) return {};
    const ThumbnailKey key{keyFor(request), qRound(pixels)};
    if (const auto* cached = m_state->pixmaps.object(key)) {
        QPixmap pixmap = *cached;
        pixmap.setDevicePixelRatio(dpr);
        return pixmap;
    }
    if (m_state->missing.contains(key.cover)) return {};
    if (request.library) m_state->loadLibrary(key);
    else m_state->queueDevice(key);
    return {};
}

bool CoverCache::isMissing(const CoverRequest& request) const {
    return m_state->missing.contains(keyFor(request));
}

QColor CoverCache::tint(const CoverRequest& request, bool* lightText) const {
    if (lightText) *lightText = true;
    return m_state->colors.value(keyFor(request), defaultTint);
}

void CoverCache::invalidate(bool library, const QList<quint64>& trackIds) {
    const QSet<quint64> ids(trackIds.begin(), trackIds.end());
    const auto matches = [&, library](const CoverKey& key) {
        return library == key.library && ids.contains(key.id);
    };

    QSet<QString> paths;
    if (library) {
        for (const auto id : ids) {
            const auto known = m_state->pathsByTrack.values(id);
            paths.unite(QSet<QString>(known.begin(), known.end()));
        }
    }
    const auto affected = [&](const CoverKey& key) {
        return matches(key) || (key.library && paths.contains(key.path));
    };
    for (const auto& key : m_state->pixmaps.keys()) {
        if (affected(key.cover)) m_state->pixmaps.remove(key);
    }
    m_state->colors.removeIf([&](auto it) { return affected(it.key()); });
    m_state->missing.removeIf(affected);

    if (library) {
        m_state->libraryJobs.removeIf([&](auto it) {
            if (!affected(it.key().cover)) return false;
            it.value()->canceled = true;
            return true;
        });
        const QString directory = m_state->directory;
        const auto disk = diskCache();
        for (const auto& path : paths) {
            const QString prefix = pathPrefix(path);
            const auto state = disk->pathState(directory + u'/' + prefix);
            ++state->generation;
            coverWorkers().start([disk, directory, prefix, state] {
                QMutexLocker lock(&disk->io);
                disk->purge(directory, prefix, *state);
            }, ++m_state->priority);
        }
    } else {
        for (auto& queued : m_state->deviceQueued) queued.subtract(ids);
        // Keep the slots for outstanding replies so they cannot satisfy new requests.
        for (auto& active : m_state->deviceInFlight) active.subtract(ids);
    }
}

void CoverCache::clearDevice() {
    for (const auto& key : m_state->pixmaps.keys()) {
        if (!key.cover.library) m_state->pixmaps.remove(key);
    }
    m_state->colors.removeIf([](auto it) { return !it.key().library; });
    m_state->missing.removeIf([](const CoverKey& key) { return !key.library; });
    m_state->batchTimer.stop();
    m_state->deviceQueued.clear();
    // A reply identifies its batch by size only. Drain it before sending new IDs at that size.
    for (auto& active : m_state->deviceInFlight) active.clear();
}

void CoverCache::setDeviceLoader(std::function<void(const QList<quint64>&, int)> loader) {
    m_state->deviceLoader = std::move(loader);
    if (m_state->deviceLoader && !m_state->deviceQueued.isEmpty() && !m_state->batchTimer.isActive())
        m_state->batchTimer.start();
}

void CoverCache::deviceCoversLoaded(const QHash<quint64, QImage>& covers, int pixelSize) {
    const auto active = m_state->deviceInFlight.take(pixelSize);
    QList<quint64> changed;
    for (const auto id : active) {
        const auto it = covers.constFind(id);
        if (it == covers.cend()) continue;
        m_state->remember({{false, id, {}, 0}, pixelSize}, *it);
        changed.append(id);
    }
    if (!m_state->deviceQueued.value(pixelSize).isEmpty() && !m_state->batchTimer.isActive())
        m_state->batchTimer.start();
    QPointer<CoverCache> alive(this);
    for (const auto id : changed) {
        Q_EMIT coverReady(false, id);
        if (!alive) return;
    }
}

}  // namespace mampod
