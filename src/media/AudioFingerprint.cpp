#include "media/AudioFingerprint.h"

#include "media/TagReader.h"
#include "media/Transcoder.h"

#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QtEndian>

#include <chromaprint.h>

#include <memory>
#include <vector>

namespace mampod {

AudioFingerprint fingerprintAudio(const QString& path, qint64 lengthMs, const std::atomic<bool>& cancel) {
    if (cancel) return {};
    const QString ffmpeg = Transcoder::ffmpegPath();
    if (ffmpeg.isEmpty())
        return {{}, 0, QObject::tr("FFmpeg could not be found.")};

    constexpr int sampleRate = 11025;
    constexpr int seconds = 120;
    // MSYS2's Chromaprint expects audio in its native rate and channel count.
    // FFmpeg handles downmixing and resampling for all builds.
    QProcess decoder;
    decoder.start(ffmpeg, {QStringLiteral("-nostdin"), QStringLiteral("-v"), QStringLiteral("error"),
                           QStringLiteral("-threads"), QStringLiteral("1"),
                           QStringLiteral("-protocol_whitelist"), QStringLiteral("file"),
                           QStringLiteral("-i"), path, QStringLiteral("-map"), QStringLiteral("0:a:0"),
                           QStringLiteral("-t"), QString::number(seconds),
                           QStringLiteral("-ar"), QString::number(sampleRate),
                           QStringLiteral("-ac"), QStringLiteral("1"), QStringLiteral("-c:a"),
                           QStringLiteral("pcm_s16le"), QStringLiteral("-f"), QStringLiteral("s16le"),
                           QStringLiteral("pipe:1")});
    QElapsedTimer timeout;
    timeout.start();
    while (decoder.state() != QProcess::NotRunning) {
        if (cancel || timeout.hasExpired(60000)) {
            decoder.kill();
            decoder.waitForFinished();
            if (cancel) return {};
            return {{}, 0, QObject::tr("Audio decoding timed out.")};
        }
        decoder.waitForFinished(50);
    }
    if (cancel) return {};
    if (decoder.error() == QProcess::FailedToStart)
        return {{}, 0, QObject::tr("FFmpeg could not be started.")};
    if (decoder.exitStatus() != QProcess::NormalExit || decoder.exitCode() != 0)
        return {{}, 0, QObject::tr("The audio could not be decoded.")};

    const QByteArray pcm = decoder.readAllStandardOutput();
    const int count = int(pcm.size() / sizeof(qint16));
    std::vector<qint16> samples(count);
    qFromLittleEndian<qint16>(pcm.constData(), count, samples.data());
    const std::unique_ptr<ChromaprintContext, decltype(&chromaprint_free)> context(
        chromaprint_new(CHROMAPRINT_ALGORITHM_DEFAULT), chromaprint_free);
    char* encoded = nullptr;
    if (!context || !chromaprint_start(context.get(), sampleRate, 1) ||
        !chromaprint_feed(context.get(), samples.data(), count) || !chromaprint_finish(context.get()) ||
        !chromaprint_get_fingerprint(context.get(), &encoded))
        return {{}, 0, QObject::tr("Could not fingerprint this audio.")};
    const std::unique_ptr<char, decltype(&chromaprint_dealloc)> fingerprint(encoded, chromaprint_dealloc);
    int features = 0;
    if (!chromaprint_get_raw_fingerprint_size(context.get(), &features) || features == 0)
        return {{}, 0, QObject::tr("The audio is too short to identify.")};
    if (lengthMs <= 0) {
        AudioTags tags;
        if (TagReader::read(path, &tags)) lengthMs = tags.lengthMs;
    }
    if (lengthMs <= 0 && count < sampleRate * seconds)
        lengthMs = qint64(count) * 1000 / sampleRate;
    if (lengthMs <= 0)
        return {{}, 0, QObject::tr("The song’s full duration could not be read.")};
    return {QByteArray(fingerprint.get()), int(qMax<qint64>(1, (lengthMs + 500) / 1000)), {}};
}

} // namespace mampod
