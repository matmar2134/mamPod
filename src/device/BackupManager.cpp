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
#include <system_error>

namespace mampod {
namespace {

const char* const kFolders[] = {"iPod_Control/iTunes", "iPod_Control/Artwork", "iPod_Control/Device"};
constexpr auto kManifest = "manifest.json";

QString sanitize(QString s) {
    static const QRegularExpression bad(QStringLiteral(R"([<>:"/\\|?*\x00-\x1f])"));
    s.replace(bad, QStringLiteral("_"));
    s = s.trimmed();
    return s.isEmpty() ? QStringLiteral("iPod") : s;
}

std::filesystem::path toPath(const QString& s) {
    return std::filesystem::path(s.toStdU16String());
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

BackupInfo BackupManager::create(const QString& mountPoint, const QString& deviceKey, const QString& deviceName,
                                 int trackCount, const QString& label, QString* error) {
    const QString deviceDir = QDir(rootDirectory()).filePath(sanitize(deviceKey));
    const QList<BackupInfo> existing = list(deviceKey);
    const QString previous = existing.isEmpty() ? QString() : existing.first().path;

    const QDateTime now = QDateTime::currentDateTime();
    QString dir = QDir(deviceDir).filePath(now.toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss")));
    for (int n = 2; QFileInfo::exists(dir); ++n) dir = QDir(deviceDir).filePath(now.toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss")) + QStringLiteral("_%1").arg(n));
    if (!QDir().mkpath(dir)) {
        if (error) *error = QStringLiteral("Could not create %1").arg(dir);
        return {};
    }

    QJsonArray files;
    qint64 bytes = 0;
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

            // Unchanged since the previous backup: hard-link instead of copying.
            bool linked = false;
            if (!previous.isEmpty()) {
                const QFileInfo old(QDir(previous).filePath(relative));
                if (old.exists() && old.size() == file.size() &&
                    old.lastModified() == file.lastModified()) {
                    std::error_code ec;
                    std::filesystem::create_hard_link(toPath(old.absoluteFilePath()), toPath(target), ec);
                    linked = !ec;
                }
            }
            if (!linked) {
                if (!QFile::copy(file.absoluteFilePath(), target)) {
                    if (error) *error = QStringLiteral("Could not copy %1").arg(relative);
                    QDir(dir).removeRecursively();
                    return {};
                }
                QFile copied(target);
                if (copied.open(QIODevice::ReadWrite)) {
                    copied.setFileTime(file.lastModified(), QFileDevice::FileModificationTime);
                }
            }
            files.append(QJsonObject{{QStringLiteral("path"), relative}, {QStringLiteral("size"), file.size()}});
            bytes += file.size();
        }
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

QList<BackupInfo> BackupManager::list(const QString& deviceKey) {
    QList<BackupInfo> result;
    const QDir deviceDir(QDir(rootDirectory()).filePath(sanitize(deviceKey)));
    const auto entries = deviceDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
    for (const QString& name : entries) {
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
    for (const QJsonValue& v : files) {
        const QString relative = v.toObject().value(QStringLiteral("path")).toString();
        const QString from = QDir(backup.path).filePath(relative);
        const QString to = QDir(mountPoint).filePath(relative);
        QDir().mkpath(QFileInfo(to).absolutePath());
        if (QFileInfo::exists(to)) {
            QFile::setPermissions(to, QFile::ReadOwner | QFile::WriteOwner);
            QFile::remove(to);
        }
        if (!QFile::copy(from, to)) {
            if (error) *error = QStringLiteral("Could not restore %1").arg(relative);
            return false;
        }
    }
    return true;
}

bool BackupManager::remove(const BackupInfo& backup) {
    return !backup.path.isEmpty() && QDir(backup.path).removeRecursively();
}

}  // namespace mampod
