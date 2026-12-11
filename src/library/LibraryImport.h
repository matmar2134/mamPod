#pragma once

#include "library/SmartRules.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>

namespace mampod {

struct ITunesTrack {
    qint64 id = 0;
    QString location;
    QString name;
    QString artist;
    QString album;
    qint64 lengthMs = 0;
    bool nonMusic = false;
    int rating = 0;
    int plays = 0;
    int skips = 0;
    qint64 playedMs = 0;
    qint64 skippedMs = 0;
    qint64 addedMs = 0;
};

struct ITunesPlaylist {
    QString name;
    QString persistentId;
    QString skipReason;
    std::optional<SmartRules> rules;
    QList<qint64> tracks;
};

bool readITunesLibrary(const QString& path, const std::atomic<bool>& cancel,
                       const std::function<bool(const ITunesTrack&)>& track,
                       const std::function<void(ITunesPlaylist&&)>& playlist,
                       const std::function<void(int, int)>& progress, QString& libraryId, QString& error);

struct PlaylistEntry {
    QString location;
    QString title;
};

bool readPlaylist(const QString& path, const std::atomic<bool>& cancel, QList<PlaylistEntry>& entries, QString& error);
QString localFileUrl(const QString& location);
QStringList resolvePlaylistEntry(const QString& location, const QString& directory, const QStringList& libraryFolders);
QStringList playlistPathVariants(const QString& path);

}  // namespace mampod
