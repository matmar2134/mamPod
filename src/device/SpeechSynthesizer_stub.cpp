#include "device/SpeechSynthesizer.h"

namespace mampod {

struct SpeechSynthesizer::Impl {};

SpeechSynthesizer::SpeechSynthesizer() = default;
SpeechSynthesizer::~SpeechSynthesizer() = default;

bool SpeechSynthesizer::isAvailable() const {
    return false;
}

bool SpeechSynthesizer::speakToFile(const QString&, const QString&, QString* error) {
    if (error) *error = QStringLiteral("Text to speech is not available on this system.");
    return false;
}

}  // namespace mampod
