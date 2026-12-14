#pragma once

#include <QString>

#include <memory>

namespace mampod {

// Speaks text into WAV files with the computer's text-to-speech voice, for
// the iPod shuffle's VoiceOver (22.05 kHz, 16-bit mono PCM, like Apple's own
// prompts). Use it on one thread only.
class SpeechSynthesizer {
public:
    SpeechSynthesizer();
    ~SpeechSynthesizer();
    SpeechSynthesizer(const SpeechSynthesizer&) = delete;
    SpeechSynthesizer& operator=(const SpeechSynthesizer&) = delete;

    // False when this computer has no speech voice (or on platforms without
    // support).
    bool isAvailable() const;
    bool speakToFile(const QString& text, const QString& wavPath, QString* error);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace mampod
