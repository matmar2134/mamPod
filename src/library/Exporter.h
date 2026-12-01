#pragma once

#include "library/Track.h"

#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>

namespace mampod {

// Copies songs off the iPod and writes playlist/play-log files. Only reads
// from the iPod; safe to run on a worker thread (uses snapshot data only).
class Exporter {
public:
    using Progress = std::function<void(int done, int total, const QString& current)>;

    struct Result {
        int copied = 0;
        int skipped = 0;          // already present at the destination
        QStringList errors;
    };

    // Relative destination path for a track: "Artist/Album/01 Title.ext".
    static QString relativePathFor(const Track& track);

    // Copies `tracks` into `folder` using relativePathFor().
    static Result exportTracks(const QVector<Track>& tracks, const QString& mountPoint, const QString& folder,
                               const Progress& progress, const std::atomic<bool>& cancel);

    // Writes an extended M3U playlist with paths relative to `folder`, matching
    // the layout used by exportTracks().
    static bool writeM3u(const QString& playlistName, const QVector<Track>& tracks, const QString& folder,
                         QString* error);

    // Writes plays recorded on the iPod since the last sync in the
    // .scrobbler.log format (AudioScrobbler 1.1), which Last.fm and
    // ListenBrainz import tools accept. Returns the number of plays written.
    static int writeScrobblerLog(const QVector<Track>& tracks, const QString& path, QString* error);
};

}  // namespace mampod
