#pragma once

#include "media/Transcoder.h"

#include <QString>

namespace mampod {

// Keeps converted files, so a song that is added again (to another iPod, or
// after being deleted) is not converted again. Files are stored in
// %LOCALAPPDATA%\mamPod\conversions (or MAMPOD_DATA_DIR/conversions), named
// after the source file, its size and modification time, and the conversion
// settings; editing or replacing the source file therefore converts it anew.
// The least recently used files are removed when the cache grows past
// AddOptions::conversionCacheBytes.
class ConversionCache {
public:
    static QString directory();

    // Converts `source` (or reuses an earlier conversion). Returns the
    // converted file, or an empty string with `error` set. If `temporary` is
    // set, the file was not kept (the cache is off or full) and the caller
    // must delete it; otherwise it belongs to the cache and must not be
    // deleted. `fromCache` tells whether an earlier conversion was reused.
    static QString convert(const QString& source, const AudioConversion& conversion, int sampleRate,
                           qint64 limitBytes, const QString& workDir,
                           bool* temporary, bool* fromCache, QString* error, const std::atomic<bool>* cancel = nullptr);

    static qint64 sizeBytes();
    static void clear();
    // Removes the least recently used files until the cache fits `limitBytes`.
    static void trim(qint64 limitBytes, const QString& keep = {});
};

}  // namespace mampod
