#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

namespace mampod {

struct BackupInfo {
    QString path;
    QDateTime created;
    QString label;            // why it was made ("Before deleting 3 songs", "Manual backup")
    QString deviceName;
    QString deviceKey;        // serial number, or name when unknown
    int trackCount = 0;
    qint64 bytes = 0;
};

// Copies the iPod's database files (iTunes/, Artwork/ and Device/ under
// iPod_Control, but not the music) to the computer, and restores them.
//
// Backups are incremental: files unchanged since the previous backup are
// hard-linked instead of copied, so repeated backups cost almost no space or
// time. The newest kMaxBackups per device are kept.
class BackupManager {
public:
    static constexpr int kMaxBackups = 15;

    static QString rootDirectory();
    static QString deviceKey(quint64 databaseId, const QString& fallback);
    static bool rememberDeviceKey(quint64 databaseId, const QString& key);

    // Returns the new backup, or an empty path and `error` set.
    static BackupInfo create(const QString& mountPoint, const QString& deviceKey, const QString& deviceName,
                             int trackCount, const QString& label, QString* error);

    static QList<BackupInfo> list(const QString& deviceKey);  // newest first

    // Refreshes a hidden local copy of the database files right after a
    // write, while Windows still has them cached. The next backup can then
    // hard-link unchanged files instead of reading them over USB again.
    static void refreshBaseline(const QString& mountPoint, const QString& deviceKey);

    // Copies a backup's files back onto the iPod.
    static bool restore(const BackupInfo& backup, const QString& mountPoint, QString* error);

    static bool remove(const BackupInfo& backup);
};

}  // namespace mampod
