#include "media/Transcoder.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUuid>

namespace mampod {
namespace {

QString suffixOf(const QString& path) {
    return QFileInfo(path).suffix().toLower();
}

const QStringList& nativeSuffixes() {
    static const QStringList list{QStringLiteral("mp3"), QStringLiteral("m4a"), QStringLiteral("m4b"),
                                  QStringLiteral("aac"), QStringLiteral("wav"), QStringLiteral("aif"),
                                  QStringLiteral("aiff")};
    return list;
}

const QStringList& convertSuffixes() {
    static const QStringList list{QStringLiteral("flac"), QStringLiteral("ogg"), QStringLiteral("oga"),
                                  QStringLiteral("opus"), QStringLiteral("wma"), QStringLiteral("ape"),
                                  QStringLiteral("wv"),   QStringLiteral("alac"), QStringLiteral("dsf"),
                                  QStringLiteral("mka"),  QStringLiteral("tta"), QStringLiteral("webm")};
    return list;
}

// The library stores the type found on scan. Fall back to the filename for
// older snapshots and formats that have no separate type label.
QString sourceSuffix(const QString& path, const QString& audioType) {
    const QString suffix = suffixOf(path);
    if (audioType == u"MPEG audio file") return QStringLiteral("mp3");
    if (audioType == u"Apple Lossless audio file" || audioType == u"MP4 audio file" ||
        audioType == u"AAC audio file")
        return QStringLiteral("m4a");
    if (audioType == u"FLAC audio file") return QStringLiteral("flac");
    if (audioType == u"Ogg Vorbis audio file") return QStringLiteral("ogg");
    if (audioType == u"Opus audio file") return QStringLiteral("opus");
    if (audioType == u"Windows Media audio file") return QStringLiteral("wma");
    if (audioType == u"WAV audio file") return QStringLiteral("wav");
    if (audioType == u"AIFF audio file") return QStringLiteral("aiff");
    if (audioType == u"WEBM audio file") return QStringLiteral("webm");
    if (audioType == u"MKA audio file") return QStringLiteral("mka");
    if (audioType == u"APE audio file") return QStringLiteral("ape");
    if (audioType == u"WV audio file") return QStringLiteral("wv");
    if (audioType == u"DSF audio file") return QStringLiteral("dsf");
    if (audioType == u"TTA audio file") return QStringLiteral("tta");
    return suffix;
}

}  // namespace

bool Transcoder::isNativeFormat(const QString& path) {
    return nativeSuffixes().contains(suffixOf(path));
}

bool Transcoder::isSupportedInput(const QString& path) {
    const QString s = suffixOf(path);
    return nativeSuffixes().contains(s) || convertSuffixes().contains(s);
}

bool Transcoder::isLossless(const QString& path, const QString& audioType) {
    static const QStringList lossless{QStringLiteral("flac"), QStringLiteral("ape"), QStringLiteral("wv"),
                                      QStringLiteral("alac"), QStringLiteral("wav"), QStringLiteral("aif"),
                                      QStringLiteral("aiff"), QStringLiteral("tta"), QStringLiteral("dsf")};
    return audioType == u"Apple Lossless audio file" || lossless.contains(sourceSuffix(path, audioType));
}

AudioConversion Transcoder::conversionFor(const QString& path, const QString& audioType,
                                         int sampleRate, const AddOptions& options) {
    const QString suffix = sourceSuffix(path, audioType);
    if (!nativeSuffixes().contains(suffix) && !convertSuffixes().contains(suffix)) return {};
    const bool lossless = isLossless(path, audioType);
    if (lossless && options.losslessAacBitrateKbps > 0)
        return {AudioTarget::Aac, options.losslessAacBitrateKbps, options.losslessAacBitrateKbps};
    bool native = nativeSuffixes().contains(suffix) && sampleRate <= 48000;
    if ((suffix == u"aif" || suffix == u"aiff") && !options.aiffSupported) native = false;
    if (audioType == u"Apple Lossless audio file" && !options.alacSupported) native = false;
    if (native) return {};
    if (lossless && options.losslessTarget == LosslessTarget::Alac && options.alacSupported) return {AudioTarget::Alac};
    return {AudioTarget::Aac, options.aacBitrateKbps};
}

QStringList Transcoder::inputFilters() {
    QStringList patterns;
    for (const QString& s : nativeSuffixes() + convertSuffixes()) patterns << QStringLiteral("*.") + s;
    return {QCoreApplication::translate("Transcoder", "Audio files (%1)").arg(patterns.join(u' ')),
            QCoreApplication::translate("Transcoder", "All files (*)")};
}

QString Transcoder::ffmpegPath() {
    const QString configuredPath = qEnvironmentVariable("MAMPOD_FFMPEG");
    if (!configuredPath.isEmpty()) return configuredPath;

    // The Windows package shares the slim codec libraries with Qt Multimedia.
    const QDir appDir(QCoreApplication::applicationDirPath());
    for (const QString& name : {QStringLiteral("ffmpeg.exe"), QStringLiteral("ffmpeg")}) {
        const QString candidate = appDir.filePath(name);
        if (const QFileInfo info(candidate); info.isFile() && info.isExecutable()) return candidate;
    }
    return QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
}

std::optional<double> Transcoder::analyzeVolume(const QString& input, const std::atomic<bool>& cancel,
                                                QString* error) {
    if (cancel) return {};
    const QString ffmpeg = ffmpegPath();
    if (ffmpeg.isEmpty()) {
        *error = QStringLiteral("ffmpeg was not found");
        return {};
    }
    const QStringList args = {QStringLiteral("-nostdin"), QStringLiteral("-hide_banner"), QStringLiteral("-nostats"),
                              QStringLiteral("-xerror"), QStringLiteral("-v"), QStringLiteral("info"),
                              QStringLiteral("-filter_threads"), QStringLiteral("1"),
                              QStringLiteral("-threads"), QStringLiteral("1"),
                              QStringLiteral("-protocol_whitelist"), QStringLiteral("file"),
                              QStringLiteral("-i"), input,
                              QStringLiteral("-map"), QStringLiteral("0:a:0"),
                              QStringLiteral("-af"), QStringLiteral("ebur128=framelog=verbose"),
                              QStringLiteral("-c:a"), QStringLiteral("pcm_s16le"),
                              QStringLiteral("-f"), QStringLiteral("null"), QStringLiteral("-")};
    QProcess process;
    process.setStandardOutputFile(QProcess::nullDevice());
    process.start(ffmpeg, args);
    if (!process.waitForStarted(10000)) {
        *error = QStringLiteral("could not start ffmpeg");
        return {};
    }
    while (process.state() != QProcess::NotRunning) {
        if (cancel) {
            process.kill();
            process.waitForFinished();
            return {};
        }
        process.waitForFinished(100);
    }

    const QString log = QString::fromLocal8Bit(process.readAllStandardError());
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        *error = QStringLiteral("analysis failed: %1").arg(log.trimmed().section(u'\n', -1));
        return {};
    }
    static const QRegularExpression integrated(QStringLiteral(R"(Integrated loudness:\s+I:\s+(-?\d+(?:\.\d+)?) LUFS)"));
    const auto match = integrated.match(log);
    if (!match.hasMatch() || match.captured(1).toDouble() <= -70.0) {
        *error = QStringLiteral("could not measure loudness");
        return {};
    }
    return -18.0 - match.captured(1).toDouble();
}

QString Transcoder::convert(const QString& input, const QString& outputDir, const AudioConversion& conversion,
                            int sampleRate, QString* error, const std::atomic<bool>* cancel) {
    if (cancel && *cancel) return {};
    const QString ffmpeg = ffmpegPath();
    if (ffmpeg.isEmpty()) {
        if (error) *error = QStringLiteral("ffmpeg was not found, so this format cannot be converted");
        return {};
    }

    QStringList args{QStringLiteral("-nostdin"), QStringLiteral("-hide_banner"), QStringLiteral("-v"),
                     QStringLiteral("error"),    QStringLiteral("-y"),           QStringLiteral("-i"),
                     input,                      QStringLiteral("-map"),         QStringLiteral("0:a:0"),
                     QStringLiteral("-vn"),      QStringLiteral("-map_metadata"), QStringLiteral("0")};
    // The iPod classic plays up to 48 kHz; resample anything higher.
    if (sampleRate > 48000) args << QStringLiteral("-ar") << QStringLiteral("44100");
    if (conversion.target == AudioTarget::Alac) {
        // iPod ALAC: 16-bit.
        args << QStringLiteral("-c:a") << QStringLiteral("alac") << QStringLiteral("-sample_fmt")
             << QStringLiteral("s16p");
    } else {
        args << QStringLiteral("-c:a") << QStringLiteral("aac") << QStringLiteral("-b:a")
             << QStringLiteral("%1k").arg(conversion.bitrateKbps);
    }
    // At most two channels.
    args << QStringLiteral("-ac") << QStringLiteral("2");
    const QString output =
        QDir(outputDir).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral(".m4a"));
    args << QStringLiteral("-movflags") << QStringLiteral("+faststart") << output;

    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(ffmpeg, args);
    if (!process.waitForStarted(10000)) {
        if (error) *error = QStringLiteral("could not start ffmpeg");
        return {};
    }
    while (process.state() != QProcess::NotRunning) {
        if (cancel && *cancel) {
            process.kill();
            process.waitForFinished();
            QFile::remove(output);
            return {};
        }
        process.waitForFinished(100);
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0 || !QFileInfo::exists(output)) {
        if (error) {
            *error = QStringLiteral("conversion failed: %1")
                         .arg(QString::fromLocal8Bit(process.readAll()).trimmed().section(u'\n', -1));
        }
        QFile::remove(output);
        return {};
    }
    return output;
}

}  // namespace mampod
