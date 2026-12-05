#include "media/Transcoder.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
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
                                  QStringLiteral("mka"),  QStringLiteral("tta")};
    return list;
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
    return audioType == u"Apple Lossless audio file" || lossless.contains(suffixOf(path));
}

AudioConversion Transcoder::conversionFor(const QString& path, const QString& audioType,
                                         int sampleRate, const AddOptions& options) {
    if (!isSupportedInput(path)) return {};
    const bool lossless = isLossless(path, audioType);
    if (lossless && options.losslessAacBitrateKbps > 0)
        return {AudioTarget::Aac, options.losslessAacBitrateKbps, options.losslessAacBitrateKbps};
    if (isNativeFormat(path) && sampleRate <= 48000) return {};
    if (lossless && options.losslessTarget == LosslessTarget::Alac) return {AudioTarget::Alac};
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
        if (QFileInfo(candidate).isExecutable()) return candidate;
    }
    return QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
}

QString Transcoder::convert(const QString& input, const QString& outputDir, const AudioConversion& conversion,
                            int sampleRate, QString* error) {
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
    process.waitForFinished(-1);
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
