#pragma once

#include "device/ChangeSet.h"

#include <QString>

namespace mampod {

// Converts audio the iPod cannot play (FLAC, Ogg Vorbis, Opus, WMA, APE,
// WavPack, ...) to ALAC or AAC by running the bundled ffmpeg program.
class Transcoder {
public:
    // True if the iPod plays this file as-is (MP3, AAC/ALAC in M4A, WAV, AIFF).
    static bool isNativeFormat(const QString& path);
    // Formats mamPod knows how to read and convert.
    static bool isSupportedInput(const QString& path);
    static bool isLossless(const QString& path);
    static QStringList inputFilters();  // for file dialogs

    // ffmpeg next to mamPod.exe, else on PATH. Empty if not found.
    static QString ffmpegPath();

    // Converts `input` into a new .m4a file in `outputDir`. Returns its path,
    // or an empty string with `error` set.
    static QString convert(const QString& input, const QString& outputDir, const AddOptions& options,
                           QString* error);
};

}  // namespace mampod
