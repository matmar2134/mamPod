#pragma once

#include <QString>
#include <taglib/tfilestream.h>

namespace mampod {

// Gives TagLib a format hint from the file header when the filename may be wrong.
// Keep the stream alive for as long as its FileRef.
class AudioFileStream final : public TagLib::FileStream {
public:
    explicit AudioFileStream(const QString& path, bool readOnly = true);
    TagLib::FileName name() const override;

private:
    const char* m_hint = nullptr;
};

}  // namespace mampod
