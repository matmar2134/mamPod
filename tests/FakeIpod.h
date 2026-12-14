#pragma once

#include <QByteArray>
#include <QColor>
#include <QString>
#include <QStringList>

namespace mampod::test {

// Creates an iPod video (5.5G, model MA444) folder with `count` songs that
// have database entries but no audio files. No checksum is needed.
bool createVideoIpod(const QString& dir, int count, QString* error);

// Creates an iPod shuffle (4th gen, model MC584) folder the same way, with an
// iTunesSD next to the iTunesDB.
bool createShuffleIpod(const QString& dir, int count, QString* error);

// SysInfoExtended for a fictional iPod classic 6G: serial ending in "YMV"
// (MB147), a made-up FireWire GUID and the classic's album-art formats.
QByteArray classicSysInfoXml();

// Creates an iPod classic 6G folder (hash58-signed database) whose songs have
// album art, with an empty SysInfo and *no* SysInfoExtended file, like many
// real iPods. Its device information is only available from
// classicSysInfoXml(), as if read from the device over USB.
bool createClassicIpodWithArtwork(const QString& dir, int count, QString* error);

// PNG image data filled with `color`.
QByteArray pngData(const QColor& color, int size = 300);

// The ffmpeg used by the tests (bundled or on PATH), or empty.
QString ffmpeg();

// Generates an audio file with ffmpeg. `args` go between the generated sine
// input and the output path. Returns false (with `error`) on failure.
bool makeAudio(const QString& path, const QStringList& args, QString* error);

}  // namespace mampod::test
