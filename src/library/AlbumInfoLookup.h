#pragma once

#include "device/ChangeSet.h"
#include "library/Track.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QVariant>

#include <atomic>
#include <memory>

namespace mampod {

// Album tag lookup from MusicBrainz ("phase B"). The dialog groups library
// songs into albums (AlbumGroups.h), asks AlbumInfoLookup for matching
// releases, lets the person pick one, and shows proposeChanges() before
// anything is written.

// One album to look up. `songs` are the library's songs of this album, as
// they are now.
struct AlbumInfoQuery {
    QString artist;            // album artist, or the songs' artist; may be "A;B"
    QString album;
    int year = 0;              // 0 = unknown
    QList<Track> songs;
};

struct ReleaseTrack {
    int disc = 1;              // 1-based medium position
    int number = 0;            // 1-based position on that disc
    QString title;
    QString artist;            // track artist credit, joined as MusicBrainz shows it
    qint64 lengthMs = 0;       // 0 = unknown
};

// One MusicBrainz release with its full track list.
struct ReleaseInfo {
    QString id;                // release MBID
    QString releaseGroupId;
    QString title;
    QString artist;            // release artist credit, joined ("Artist A & Artist B")
    int year = 0;              // the release group's first release year (the original album year)
    QString date;              // this release's own date, "2013-09-09" or shorter; may be empty
    QString country;           // "GB", "XW"; may be empty
    QString format;            // "CD", "Digital Media", "2×CD", "CD + DVD"; may be empty
    QString disambiguation;    // MusicBrainz comment, e.g. "deluxe edition"; may be empty
    int discCount = 0;         // audio media only (no DVD/video media)
    QList<ReleaseTrack> tracks;  // ordered by disc, then number; audio media only
    bool compilation = false;  // release group secondary type "Compilation", or artist "Various Artists"
    QString genre;             // most-voted genre (release, else release group), Title Case; may be empty
    int score = 0;             // how well it fits the query, higher is better (for sorting)

    QString detailUrl() const { return QStringLiteral("https://musicbrainz.org/release/") + id; }
    // "2013 · CD · GB · 12 tracks", for the release picker.
    QString summary() const;
};

// Which release track each local song is. Every song appears once, in the
// order of `songs`; trackIndex is -1 when no track fits well enough. No two
// songs get the same track.
struct SongMatch {
    quint64 songId = 0;
    int trackIndex = -1;       // index into ReleaseInfo::tracks
};
QList<SongMatch> matchSongs(const QList<Track>& songs, const ReleaseInfo& release);

// How many of the songs matched a track.
int matchedCount(const QList<SongMatch>& matches);

enum class FillMode {
    MissingOnly,               // only fields that are empty / 0 now
    Everything,                // also correct fields that differ
};

struct FieldChange {
    TrackField field;
    QVariant oldValue;
    QVariant newValue;
};

struct SongChanges {
    quint64 songId = 0;
    QList<FieldChange> changes;  // never empty in proposeChanges() results
};

// Tag changes for the matched songs. Fields: Title, Artist, AlbumArtist,
// Album, Year, TrackNumber, TrackCount (tracks on that disc), DiscNumber,
// DiscCount, Genre (only when the song has none, in both modes) and
// Compilation (only ever set to true). Unmatched songs get album-level
// fields only (Album, AlbumArtist, Year, DiscCount, Genre). Text that only
// differs in typographic quotes, dashes or spacing, or differs only in case,
// is not a change. Songs with nothing to change are left out.
QList<SongChanges> proposeChanges(const QList<Track>& songs, const ReleaseInfo& release,
                                  const QList<SongMatch>& matches, FillMode mode);

// Turns the changes into edits for LibrarySession / applyTo (one TrackEdit
// per song).
QList<TrackEdit> toEdits(const QList<SongChanges>& changes);

// Finds MusicBrainz releases for albums. Lives on a worker thread like
// ArtworkLookup and shares its request pacing (at most one MusicBrainz
// request per second across both), User-Agent and disk cache.
class AlbumInfoLookup : public QObject {
    Q_OBJECT
public:
    explicit AlbumInfoLookup(QObject* parent = nullptr);
    ~AlbumInfoLookup() override;

    void setServiceUrl(const QString& musicBrainz);

    // Looks up each album in order. Emits albumFound once per album (index
    // into `albums`) with up to 5 releases, best first; progress as it goes;
    // then finished.
    void lookUp(const QList<AlbumInfoQuery>& albums);

    // Safe from any thread: stops after the current request.
    void cancel() { m_cancel = true; }

Q_SIGNALS:
    void albumFound(int index, const QList<mampod::ReleaseInfo>& releases, const QString& error);
    void progress(int done, int total);
    void finished();

private:
    struct Private;
    std::unique_ptr<Private> d;
    std::atomic<bool> m_cancel{false};
};

}  // namespace mampod

Q_DECLARE_METATYPE(mampod::ReleaseInfo)
