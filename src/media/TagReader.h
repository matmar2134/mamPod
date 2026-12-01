#pragma once

#include <QByteArray>
#include <QString>

namespace mampod {

struct AudioTags {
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
    QByteArray artwork;   // embedded front cover (JPEG/PNG), if any
};

// Reads tags and audio properties with TagLib.
class TagReader {
public:
    static bool read(const QString& path, AudioTags* tags, QString* error = nullptr);
};

}  // namespace mampod
