#include "media/ConversionCache.h"

#include "media/Transcoder.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>

#include <algorithm>

namespace mampod {
namespace {

// Raise when the conversion itself changes, so old results are not reused.
constexpr int kFormatVersion = 1;

QString keyFor(const QString& source, const AudioConversion& conversion) {
    const QFileInfo info(source);
    const bool alac = conversion.target == AudioTarget::Alac;
    QString path = QDir::cleanPath(info.absoluteFilePath());
#ifdef Q_OS_WIN
    path = path.toCaseFolded();  // the same file, however it was spelled
#endif
    const QString identity = QStringLiteral("v%1|%2|%3|%4|%5")
                                 .arg(kFormatVersion)
                                 .arg(path)
                                 .arg(info.size())
                                 .arg(info.lastModified().toMSecsSinceEpoch())
                                 .arg(alac ? QStringLiteral("alac") : QStringLiteral("aac%1").arg(conversion.bitrateKbps));
    return QString::fromLatin1(QCryptographicHash::hash(identity.toUtf8(), QCryptographicHash::Sha1).toHex());
}

bool isCacheEntry(const QFileInfo& file) {
    static const QRegularExpression name(QStringLiteral("^[0-9a-f]{40}\\.m4a$"));
    return name.match(file.fileName()).hasMatch();
}

}  // namespace

QString ConversionCache::directory() {
    const QString overridden = qEnvironmentVariable("MAMPOD_DATA_DIR");
    const QString base = !overridden.isEmpty()
                             ? overridden
                             : QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
                                   .filePath(QStringLiteral("mamPod"));
    return QDir(base).filePath(QStringLiteral("conversions"));
}

QString ConversionCache::convert(const QString& source, const AudioConversion& conversion, int sampleRate,
                                 qint64 limitBytes, const QString& workDir,
                                 bool* temporary, bool* fromCache, QString* error, const std::atomic<bool>* cancel) {
    *temporary = true;
    *fromCache = false;
    if (cancel && *cancel) return {};
    const QString dir = directory();
    if (limitBytes <= 0 || !QDir().mkpath(dir)) {
        return Transcoder::convert(source, workDir, conversion, sampleRate, error, cancel);
    }

    const QString cached = QDir(dir).filePath(keyFor(source, conversion) + QStringLiteral(".m4a"));
    if (QFileInfo(cached).size() > 0) {
        // Mark it as recently used.
        QFile file(cached);
        if (file.open(QIODevice::ReadWrite)) {
            file.setFileTime(QDateTime::currentDateTimeUtc(), QFileDevice::FileModificationTime);
        }
        *temporary = false;
        *fromCache = true;
        return cached;
    }

    // Convert next to its final name, then rename: an interrupted conversion
    // never leaves a half-written file under a cache name.
    const QString converted = Transcoder::convert(source, dir, conversion, sampleRate, error, cancel);
    if (converted.isEmpty()) return {};
    if (QFileInfo(converted).size() > limitBytes || !QFile::rename(converted, cached)) {
        return converted;  // not kept
    }
    *temporary = false;
    trim(limitBytes, cached);
    return cached;
}

qint64 ConversionCache::sizeBytes() {
    qint64 total = 0;
    const QFileInfoList files = QDir(directory()).entryInfoList(QDir::Files);
    for (const QFileInfo& f : files) total += f.size();
    return total;
}

void ConversionCache::clear() {
    const QFileInfoList files = QDir(directory()).entryInfoList(QDir::Files);
    for (const QFileInfo& f : files) QFile::remove(f.filePath());
}

void ConversionCache::trim(qint64 limitBytes, const QString& keep) {
    QFileInfoList files = QDir(directory()).entryInfoList(QDir::Files);
    const QDateTime staleBefore = QDateTime::currentDateTimeUtc().addDays(-1);
    qint64 total = 0;
    QFileInfoList entries;
    for (const QFileInfo& f : std::as_const(files)) {
        if (!isCacheEntry(f)) {
            // Left over from an interrupted conversion.
            if (f.lastModified() < staleBefore) QFile::remove(f.filePath());
            continue;
        }
        entries << f;
        total += f.size();
    }
    std::sort(entries.begin(), entries.end(),
              [](const QFileInfo& a, const QFileInfo& b) { return a.lastModified() < b.lastModified(); });
    const QString keepPath = QFileInfo(keep).absoluteFilePath();
    for (const QFileInfo& f : std::as_const(entries)) {
        if (total <= limitBytes) break;
        if (!keep.isEmpty() && f.absoluteFilePath() == keepPath) continue;
        if (QFile::remove(f.filePath())) total -= f.size();
    }
}

}  // namespace mampod
