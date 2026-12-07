#pragma once

#include <QImage>
#include <QList>
#include <QObject>
#include <QSize>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <atomic>
#include <memory>

class QNetworkAccessManager;

namespace mampod {

// Album artwork that's sharp on a computer screen and on an iPod, without
// bloating every song file: the longest side is scaled down to kArtworkMaxSide.
// Images smaller than kArtworkMinSide are offered but marked as low resolution.
constexpr int kArtworkMaxSide = 1000;
constexpr int kArtworkMinSide = 500;

// One album to find artwork for. Built from the library's songs.
struct AlbumQuery {
    QString artist;            // album artist, or the songs' artist
    QString album;
    int year = 0;              // 0 = unknown
    int trackCount = 0;        // songs of this album in the library
    QStringList folders;       // folders its songs are in (for cover.jpg etc.)
    bool single = false;       // look up the song title as a Single or EP
};

struct ArtworkCandidate {
    enum class Source { Folder, Online };
    Source source = Source::Folder;
    QString description;       // "cover.jpg" or "Aquemini — OutKast (1998)"
    QString detailUrl;         // MusicBrainz page for an online result, else empty
    QImage image;              // ready to embed: prepareArtwork() already applied
    QSize originalSize;        // before scaling down
    bool lowResolution() const {
        return std::max(originalSize.width(), originalSize.height()) < kArtworkMinSide;
    }
};

// Scales `source` so its longest side is at most kArtworkMaxSide (smooth
// scaling; smaller images are kept as they are) and drops any alpha channel.
QImage prepareArtwork(const QImage& source);
// Saves as a JPEG (quality 90) for embedding in song files.
bool saveArtworkJpeg(const QImage& image, const QString& path, QString* error = nullptr);

// Image files in `folder` that are likely the album cover: cover, folder,
// front, album, albumart* (jpg/jpeg/png, any case). Best guess first.
QStringList folderArtworkFiles(const QString& folder, int minimumSide = 50);

// Finds artwork for albums: images in the album's folders first, then
// online (MusicBrainz release groups and their Cover Art Archive front
// covers) when `online` is true.
//
// Lives on a worker thread; call lookUp() through a queued invocation.
// MusicBrainz is asked at most once per second, with a User-Agent naming
// mamPod and its project page. Responses are cached on disk under the data
// folder (MAMPOD_DATA_DIR, as LibrarySession uses), so asking again is fast.
class ArtworkLookup : public QObject {
    Q_OBJECT
public:
    explicit ArtworkLookup(QObject* parent = nullptr);
    ~ArtworkLookup() override;

    // Base URLs, replaceable for tests (a local server).
    void setServiceUrls(const QString& musicBrainz, const QString& coverArtArchive);

    // Looks up each album in order. Emits albumFound once per album (index
    // into `albums`), progress as it goes, then finished. Up to 4 candidates
    // per album: folder images, then the best-matching online covers.
    void lookUp(const QList<AlbumQuery>& albums, bool online);

    // Safe from any thread: stops after the current request.
    void cancel() { m_cancel = true; }

Q_SIGNALS:
    void albumFound(int index, const QList<mampod::ArtworkCandidate>& candidates, const QString& error);
    void progress(int done, int total);
    void finished();

private:
    struct Private;
    std::unique_ptr<Private> d;
    std::atomic<bool> m_cancel{false};
};

}  // namespace mampod

Q_DECLARE_METATYPE(mampod::ArtworkCandidate)
