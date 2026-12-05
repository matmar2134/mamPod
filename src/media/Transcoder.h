#pragma once

#include "device/ChangeSet.h"

#include <QString>

#include <atomic>

namespace mampod {

enum class AudioTarget { Copy, Alac, Aac };

struct AudioConversion {
    AudioTarget target = AudioTarget::Copy;
    int bitrateKbps = 0;  // AAC only
    int losslessAacBitrateKbps = 0;  // Per-iPod policy applied to this source
};

// Converts audio the iPod cannot play (FLAC, Ogg Vorbis, Opus, WMA, APE,
// WavPack, ...) to ALAC or AAC by running the bundled ffmpeg program.
class Transcoder {
public:
    // True if the iPod plays this file as-is (MP3, AAC/ALAC in M4A, WAV, AIFF).
    static bool isNativeFormat(const QString& path);
    // Formats mamPod knows how to read and convert.
    static bool isSupportedInput(const QString& path);
    static bool isLossless(const QString& path, const QString& audioType = {});
    static AudioConversion conversionFor(const QString& path, const QString& audioType,
                                         int sampleRate, const AddOptions& options);
    static QStringList inputFilters();  // for file dialogs

    // MAMPOD_FFMPEG, then ffmpeg next to mamPod.exe or on PATH. Empty if not found.
    static QString ffmpegPath();

    static std::optional<double> analyzeVolume(const QString& input, const std::atomic<bool>& cancel,
                                               QString* error);

    // Converts `input` into a new .m4a file in `outputDir`. Returns its path,
    // or an empty string with `error` set.
    static QString convert(const QString& input, const QString& outputDir, const AudioConversion& conversion,
                           int sampleRate, QString* error, const std::atomic<bool>* cancel = nullptr);
};

}  // namespace mampod
