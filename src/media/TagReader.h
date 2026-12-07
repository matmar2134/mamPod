#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

namespace mampod {

struct AudioTags {
    std::optional<double> volumeGainDb;
    QString title;
    QString artist;
    QString albumArtist;
    QString album;
    QString genre;
    QString composer;
    QString comment;
    int year = 0;
    int trackNumber = 0;
    int trackCount = 0;
    int discNumber = 0;
    int discCount = 0;
    bool compilation = false;
    qint64 lengthMs = 0;
    int bitrateKbps = 0;
    int sampleRate = 0;
    int bitsPerSample = 0;
    QString mp4AudioType; // codec of an MP4-family file, when available
    QString detectedSuffix; // audio format read from the file, independent of its name
    QByteArray artwork;   // embedded front cover (JPEG/PNG), if any
};

// The path to hand to TagLib: on Windows, paths longer than the old 260
// character limit get the \?\ prefix so they can still be opened.
QString longPathSafe(const QString& path);

// Converts track gain to the iPod database value. Zero means no gain data.
quint32 soundCheckValue(std::optional<double> gainDb);

// Reads tags and audio properties with TagLib.
class TagReader {
public:
    static QString mp4AudioType(const QString& path);
    static QString readLyrics(const QString& path);
    static QByteArray readArtwork(const QString& path);
    static bool read(const QString& path, AudioTags* tags, QString* error = nullptr);
};

}  // namespace mampod
