#pragma once

#include <QByteArray>
#include <QString>

#include <atomic>

namespace mampod {

struct AudioFingerprint {
    QByteArray encoded;
    int duration = 0;  // full recording, in seconds
    QString error;
};

// Decodes up to 120 seconds locally. Run on a worker thread.
AudioFingerprint fingerprintAudio(const QString& path, qint64 lengthMs, const std::atomic<bool>& cancel);

} // namespace mampod
