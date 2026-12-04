#include "device/BackupManager.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

#include <filesystem>
#include <memory>
#include <vector>
#include <system_error>

namespace mampod {
namespace {

const char* const kFolders[] = {"iPod_Control/iTunes", "iPod_Control/Artwork", "iPod_Control/Device"};
constexpr auto kManifest = "manifest.json";
constexpr auto kBaseline = "_baseline";

QString sanitize(QString s) {
    static const QRegularExpression bad(QStringLiteral(R"([<>:"/\\|?*\x00-\x1f])"));
    s.replace(bad, QStringLiteral("_"));
    s = s.trimmed();
    return s.isEmpty() || s == u"." || s == u".." ? QStringLiteral("iPod") : s;
}

std::filesystem::path toPath(const QString& s) {
    return std::filesystem::path(s.toStdU16String());
}

QString deviceDirectory(const QString& deviceKey) {
    return QDir(BackupManager::rootDirectory()).filePath(sanitize(deviceKey));
}

QString deviceKeyPath(quint64 databaseId) {
    return QDir(BackupManager::rootDirectory()).filePath(QStringLiteral("_database-keys/%1").arg(databaseId, 0, 16));
}

QJsonObject readManifest(const QString& dir) {
    QFile f(QDir(dir).filePath(QLatin1String(kManifest)));
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

BackupInfo infoFromManifest(const QString& dir, const QJsonObject& m) {
    BackupInfo info;
    info.path = dir;
    info.created = QDateTime::fromString(m.value(QStringLiteral("created")).toString(), Qt::ISODate);
    info.label = m.value(QStringLiteral("label")).toString();
    info.deviceName = m.value(QStringLiteral("deviceName")).toString();
    info.deviceKey = m.value(QStringLiteral("deviceKey")).toString();
    info.trackCount = m.value(QStringLiteral("trackCount")).toInt();
    info.bytes = m.value(QStringLiteral("bytes")).toInteger();
    return info;
}

// Copies the iPod's database folders into `dir`. A file whose size and
// modification time match its copy in one of `references` is hard-linked to
// that copy instead of being read from the iPod again.
bool snapshotInto(const QString& dir, const QString& mountPoint, const QStringList& references, QJsonArray* files,
                  qint64* bytes, QString* error) {
    const QDir source(mountPoint);
    for (const char* folder : kFolders) {
        const QString from = source.filePath(QLatin1String(folder));
        if (!QFileInfo(from).isDir()) continue;
        QDirIterator it(from, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QFileInfo file(it.next());
            const QString relative = source.relativeFilePath(file.absoluteFilePath());
            const QString target = QDir(dir).filePath(relative);
            QDir().mkpath(QFileInfo(target).absolutePath());

            bool linked = false;
            for (const QString& reference : references) {
                if (reference.isEmpty()) continue;
                const QFileInfo old(QDir(reference).filePath(relative));
                if (old.exists() && old.size() == file.size() && old.lastModified() == file.lastModified()) {
                    std::error_code ec;
                    std::filesystem::create_hard_link(toPath(old.absoluteFilePath()), toPath(target), ec);
                    if (!ec) {
                        linked = true;
                        break;
                    }
                }
            }
            if (!linked) {
                if (!QFile::copy(file.absoluteFilePath(), target)) {
                    if (error) *error = QStringLiteral("Could not copy %1").arg(relative);
                    return false;
                }
                QFile copied(target);
                if (copied.open(QIODevice::ReadWrite)) {
                    copied.setFileTime(file.lastModified(), QFileDevice::FileModificationTime);
                }
            }
            if (files) files->append(QJsonObject{{QStringLiteral("path"), relative}, {QStringLiteral("size"), file.size()}});
            if (bytes) *bytes += file.size();
        }
    }
    return true;
}

}  // namespace

QString BackupManager::rootDirectory() {
    // MAMPOD_DATA_DIR lets tests keep their backups out of the user's profile.
    const QString overridden = qEnvironmentVariable("MAMPOD_DATA_DIR");
    const QString base = !overridden.isEmpty()
                             ? overridden
                             : QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
                                   .filePath(QStringLiteral("mamPod"));
    return QDir(base).filePath(QStringLiteral("backups"));
}

QString BackupManager::deviceKey(quint64 databaseId, const QString& fallback) {
    QFile file(deviceKeyPath(databaseId));
    if (!file.open(QIODevice::ReadOnly)) return fallback;
    return QString::fromUtf8(file.readAll());
}

bool BackupManager::rememberDeviceKey(quint64 databaseId, const QString& key) {
    const QString path = deviceKeyPath(databaseId);
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QSaveFile file(path);
    const QByteArray data = key.toUtf8();
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

BackupInfo BackupManager::create(const QString& mountPoint, const QString& deviceKey, const QString& deviceName,
                                 int trackCount, const QString& label, QString* error) {
    const QString deviceDir = deviceDirectory(deviceKey);
    const QList<BackupInfo> existing = list(deviceKey);
    const QString previous = existing.isEmpty() ? QString() : existing.first().path;
    const QString baseline = QDir(deviceDir).filePath(QLatin1String(kBaseline));

    const QDateTime now = QDateTime::currentDateTime();
    const QString stamp = now.toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss"));
    QString dir = QDir(deviceDir).filePath(stamp);
    for (int n = 2; QFileInfo::exists(dir); ++n) dir = QDir(deviceDir).filePath(stamp + QStringLiteral("_%1").arg(n));
    if (!QDir().mkpath(dir)) {
        if (error) *error = QStringLiteral("Could not create %1").arg(dir);
        return {};
    }

    QJsonArray files;
    qint64 bytes = 0;
    if (!snapshotInto(dir, mountPoint, {baseline, previous}, &files, &bytes, error)) {
        QDir(dir).removeRecursively();
        return {};
    }

    const QJsonObject manifest{
        {QStringLiteral("created"), now.toString(Qt::ISODate)},
        {QStringLiteral("label"), label},
        {QStringLiteral("deviceName"), deviceName},
        {QStringLiteral("deviceKey"), deviceKey},
        {QStringLiteral("trackCount"), trackCount},
        {QStringLiteral("bytes"), bytes},
        {QStringLiteral("files"), files},
    };
    QSaveFile out(QDir(dir).filePath(QLatin1String(kManifest)));
    if (!out.open(QIODevice::WriteOnly) || out.write(QJsonDocument(manifest).toJson()) < 0 || !out.commit()) {
        if (error) *error = QStringLiteral("Could not write the backup manifest");
        QDir(dir).removeRecursively();
        return {};
    }

    // Prune old backups (hard links keep shared files alive for newer ones).
    QList<BackupInfo> all = list(deviceKey);
    while (all.size() > kMaxBackups) remove(all.takeLast());

    return infoFromManifest(dir, manifest);
}

void BackupManager::refreshBaseline(const QString& mountPoint, const QString& deviceKey) {
    const QDir deviceDir(deviceDirectory(deviceKey));
    const QString baseline = deviceDir.filePath(QLatin1String(kBaseline));
    const QString next = baseline + QStringLiteral(".new");
    QDir(next).removeRecursively();
    if (!QDir().mkpath(next)) return;

    const QList<BackupInfo> existing = list(deviceKey);
    const QString previous = existing.isEmpty() ? QString() : existing.first().path;
    QString error;
    if (!snapshotInto(next, mountPoint, {baseline, previous}, nullptr, nullptr, &error)) {
        QDir(next).removeRecursively();
        return;
    }
    QDir(baseline).removeRecursively();
    QDir().rename(next, baseline);
}

QList<BackupInfo> BackupManager::list(const QString& deviceKey) {
    QList<BackupInfo> result;
    const QDir deviceDir(deviceDirectory(deviceKey));
    const auto entries = deviceDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
    for (const QString& name : entries) {
        if (name.startsWith(u'_')) continue;  // the baseline is not a backup
        const QString dir = deviceDir.filePath(name);
        const QJsonObject m = readManifest(dir);
        if (!m.isEmpty()) result.append(infoFromManifest(dir, m));
    }
    return result;
}

bool BackupManager::restore(const BackupInfo& backup, const QString& mountPoint, QString* error) {
    const QJsonArray files = readManifest(backup.path).value(QStringLiteral("files")).toArray();
    if (files.isEmpty()) {
        if (error) *error = QStringLiteral("The backup is empty or damaged.");
        return false;
    }
    QStringList payload;
    const QDir source(backup.path);
    const QDir destination(mountPoint);
    auto failed = [error](const QString& relative) {
        if (error) *error = QStringLiteral("Could not restore %1").arg(relative);
        return false;
    };
    for (const QJsonValue& v : files) {
        const QString relative = v.toObject().value(QStringLiteral("path")).toString();
        QFile input(source.filePath(relative));
        if (!QFileInfo(input).isFile() || !input.open(QIODevice::ReadOnly)) return failed(relative);
        payload.append(relative);
    }

    // Stage every copy beside its target before replacing any live file.
    std::vector<std::unique_ptr<QSaveFile>> staged;
    QByteArray buffer(64 * 1024, Qt::Uninitialized);
    for (const QString& relative : payload) {
        QFile input(source.filePath(relative));
        const QString target = destination.filePath(relative);
        if (!input.open(QIODevice::ReadOnly) || !QDir().mkpath(QFileInfo(target).absolutePath()))
            return failed(relative);
        auto output = std::make_unique<QSaveFile>(target);
        if (!output->open(QIODevice::WriteOnly)) return failed(relative);
        qint64 bytesRead;
        while ((bytesRead = input.read(buffer.data(), buffer.size())) > 0) {
            if (output->write(buffer.constData(), bytesRead) != bytesRead) return failed(relative);
        }
        if (bytesRead < 0 || !output->flush()) return failed(relative);
        staged.push_back(std::move(output));
    }
    for (qsizetype i = 0; i < payload.size(); ++i) {
        if (!staged[i]->commit()) return failed(payload[i]);
    }
    // A "Play Counts.bak" left from a later write would otherwise sit next to
    // the restored "Play Counts"; it only records plays that were merged
    // into a database that no longer exists.
    const QString staleBackup = QDir(mountPoint).filePath(QStringLiteral("iPod_Control/iTunes/Play Counts.bak"));
    if (!payload.contains(QStringLiteral("iPod_Control/iTunes/Play Counts.bak"))) QFile::remove(staleBackup);
    return true;
}

bool BackupManager::remove(const BackupInfo& backup) {
    return !backup.path.isEmpty() && QDir(backup.path).removeRecursively();
}

}  // namespace mampod
