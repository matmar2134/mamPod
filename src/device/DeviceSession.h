#pragma once

#include "device/ChangeSet.h"
#include "library/Track.h"

#include <QHash>
#include <QImage>
#include <QObject>
#include <QString>

#include <atomic>

struct _Itdb_iTunesDB;
struct _Itdb_Track;

namespace mampod {

// Owns one open iPod database. Lives on its own worker thread: libgpod is not
// thread-safe, so every call into it happens here, one at a time. The UI talks
// to it only through queued signals and slots.
class DeviceSession : public QObject {
    Q_OBJECT
public:
    explicit DeviceSession(QObject* parent = nullptr);
    ~DeviceSession() override;

    // Thread-safe: asks a running applyChanges() to stop after the current file.
    void requestCancel() { m_cancel = true; }

public Q_SLOTS:
    void open(const QString& mountPoint);
    void close();
    void requestArtwork(quint64 trackId, int size);
    void applyChanges(const mampod::ChangeSet& changes, const QString& description);
    void createBackup(const QString& label);
    void restoreBackup(const QString& backupPath, const QString& description);
    // Closes the database and ejects the drive.
    void eject();

Q_SIGNALS:
    void restoreFinished(bool ok, const QString& message);
    void ejectFinished(const QString& mountPoint, bool ok, const QString& message);
    void opened(const mampod::SnapshotPtr& snapshot);
    void openFailed(const QString& mountPoint, const QString& error);
    void artworkReady(quint64 trackId, const QImage& image);
    void progress(const QString& message, int done, int total);
    void changesApplied(const mampod::ChangeResult& result, const mampod::SnapshotPtr& snapshot);
    void backupFinished(bool ok, const QString& message);

private:
    void publish();
    SnapshotPtr buildSnapshot();
    _Itdb_Track* trackById(quint64 id) const;
    bool backupBeforeWrite(const QString& label, ChangeResult* result);

    int deleteTracks(const QList<quint64>& ids, ChangeResult* result);
    int editTracks(const QList<TrackEdit>& edits, ChangeResult* result);
    QList<quint64> addFiles(const QStringList& files, const AddOptions& options, ChangeResult* result);
    void changePlaylists(const QList<PlaylistChange>& changes, ChangeResult* result);

    _Itdb_iTunesDB* m_db = nullptr;
    QString m_mountPoint;
    QHash<QString, QString> m_extended;
    QHash<quint64, _Itdb_Track*> m_tracks;
    SnapshotPtr m_snapshot;
    std::atomic<bool> m_cancel{false};
};

}  // namespace mampod
