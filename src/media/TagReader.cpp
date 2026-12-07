#include "media/TagReader.h"
#include "media/AudioFileStream.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

#include <taglib/apetag.h>
#include <taglib/aifffile.h>
#include <taglib/apefile.h>
#include <taglib/asffile.h>
#include <taglib/audioproperties.h>
#include <taglib/dsffile.h>
#include <taglib/fileref.h>
#include <taglib/flacfile.h>
#include <taglib/matroskafile.h>
#include <taglib/oggflacfile.h>
#include <taglib/opusfile.h>
#include <taglib/mp4file.h>
#include <taglib/mp4properties.h>
#include <taglib/mp4tag.h>
#include <taglib/mpegfile.h>
#include <taglib/tag.h>
#include <taglib/tpropertymap.h>
#include <taglib/tvariant.h>
#include <taglib/trueaudiofile.h>
#include <taglib/vorbisfile.h>
#include <taglib/wavfile.h>
#include <taglib/wavpackfile.h>

namespace mampod {

AudioFileStream::AudioFileStream(const QString& path, bool readOnly)
#ifdef _WIN32
    : TagLib::FileStream(reinterpret_cast<const wchar_t*>(longPathSafe(path).utf16()), readOnly) {
#else
    : TagLib::FileStream(QFile::encodeName(path).constData(), readOnly) {
#endif
    if (!isOpen()) return;
    const auto header = readBlock(12);
    seek(0);
    // Some TagLib parsers accept a file with the wrong extension without
    // finding any audio. Give FileRef a container hint before it tries them.
    if (header.mid(4, 4) == "ftyp") m_hint = "audio.m4a";
    else if (header.startsWith(TagLib::ByteVector("\x1a\x45\xdf\xa3", 4))) m_hint = "audio.webm";
    else if (header.startsWith("OggS")) m_hint = "audio";  // let TagLib find the Ogg codec
    else if (header.startsWith("fLaC")) m_hint = "audio.flac";
    else if (header.startsWith("RIFF") && header.mid(8, 4) == "WAVE") m_hint = "audio.wav";
    else if (header.startsWith("FORM")) m_hint = "audio.aiff";
}

TagLib::FileName AudioFileStream::name() const {
    return m_hint ? TagLib::FileName(m_hint) : TagLib::FileStream::name();
}

namespace {

QString detectedSuffix(const TagLib::File* file, const QString& suffix, int sampleRate) {
    if (dynamic_cast<const TagLib::MPEG::File*>(file))
        return suffix == u"aac" && !sampleRate ? suffix : QStringLiteral("mp3");
    if (dynamic_cast<const TagLib::MP4::File*>(file)) return suffix == u"m4b" ? suffix : QStringLiteral("m4a");
    if (dynamic_cast<const TagLib::FLAC::File*>(file) || dynamic_cast<const TagLib::Ogg::FLAC::File*>(file))
        return QStringLiteral("flac");
    if (dynamic_cast<const TagLib::Ogg::Opus::File*>(file)) return QStringLiteral("opus");
    if (dynamic_cast<const TagLib::Ogg::Vorbis::File*>(file)) return QStringLiteral("ogg");
    if (dynamic_cast<const TagLib::Matroska::File*>(file))
        return suffix == u"mka" ? suffix : QStringLiteral("webm");
    if (dynamic_cast<const TagLib::RIFF::WAV::File*>(file)) return QStringLiteral("wav");
    if (dynamic_cast<const TagLib::RIFF::AIFF::File*>(file))
        return suffix == u"aif" ? suffix : QStringLiteral("aiff");
    if (dynamic_cast<const TagLib::ASF::File*>(file)) return QStringLiteral("wma");
    if (dynamic_cast<const TagLib::APE::File*>(file)) return QStringLiteral("ape");
    if (dynamic_cast<const TagLib::WavPack::File*>(file)) return QStringLiteral("wv");
    if (dynamic_cast<const TagLib::DSF::File*>(file)) return QStringLiteral("dsf");
    if (dynamic_cast<const TagLib::TrueAudio::File*>(file)) return QStringLiteral("tta");
    return {};
}

QString toQString(const TagLib::String& s) {
    return QString::fromStdWString(s.toWString()).trimmed();
}

QString property(const TagLib::PropertyMap& map, const char* key) {
    const auto it = map.find(key);
    return it == map.end() || it->second.isEmpty() ? QString() : toQString(it->second.front());
}

std::optional<double> replayGain(QString text) {
    if (text.endsWith(QLatin1String("dB"), Qt::CaseInsensitive)) text.chop(2);
    static const QRegularExpression decimal(QStringLiteral(R"(^[+-]?(?:\d+(?:\.\d*)?|\.\d+)$)"));
    text = text.trimmed();
    if (!decimal.match(text).hasMatch()) return {};
    bool ok = false;
    const double gain = text.toDouble(&ok);
    return ok && std::isfinite(gain) ? std::optional<double>(gain) : std::nullopt;
}

std::optional<double> iTunesGain(const QString& text) {
    static const QRegularExpression whitespace(QStringLiteral(R"(\s+)"));
    const auto words = text.split(whitespace, Qt::SkipEmptyParts);
    if (words.size() != 10) return {};
    static const QRegularExpression hexWord(QStringLiteral("^[0-9a-fA-F]{8}$"));
    for (const auto& word : words) {
        if (!hexWord.match(word).hasMatch()) return {};
    }
    // The first pair holds Sound Check's adjustment for the two channels.
    const uint value = std::max(words[0].toUInt(nullptr, 16), words[1].toUInt(nullptr, 16));
    if (value == 0) return {};
    return -10.0 * std::log10(value / 1000.0);
}

QString mp4Freeform(const TagLib::MP4::Tag& tag, const char* key) {
    const auto values = tag.item(key).toStringList();
    return values.isEmpty() ? QString() : toQString(values.front());
}

std::optional<double> readGain(const TagLib::FileRef& file, const TagLib::PropertyMap& props) {
    if (auto gain = replayGain(property(props, "REPLAYGAIN_TRACK_GAIN"))) return gain;
    if (auto* mpeg = dynamic_cast<TagLib::MPEG::File*>(file.file()); mpeg && mpeg->hasAPETag()) {
        const auto ape = mpeg->APETag()->properties();
        if (auto gain = replayGain(property(ape, "REPLAYGAIN_TRACK_GAIN"))) return gain;
    }
    if (const auto* mp4 = dynamic_cast<const TagLib::MP4::File*>(file.file())) {
        if (const auto* tag = mp4->tag()) {
            if (auto gain = replayGain(mp4Freeform(*tag, "----:com.apple.iTunes:replaygain_track_gain"))) return gain;
            if (auto gain = iTunesGain(mp4Freeform(*tag, "----:com.apple.iTunes:iTunNORM"))) return gain;
        }
    }
    if (auto gain = iTunesGain(property(props, "COMMENT:ITUNNORM"))) return gain;
    return iTunesGain(property(props, "ITUNNORM"));
}

// Parses "3" or "3/12".
void parsePair(const QString& value, int* number, int* total) {
    const QStringList parts = value.split(u'/');
    if (!parts.isEmpty()) *number = parts[0].trimmed().toInt();
    if (parts.size() > 1 && total) *total = parts[1].trimmed().toInt();
}

QString readMp4AudioType(const TagLib::AudioProperties* audio) {
    const auto* mp4 = dynamic_cast<const TagLib::MP4::Properties*>(audio);
    if (!mp4) return {};
    switch (mp4->codec()) {
        case TagLib::MP4::Properties::ALAC: return QStringLiteral("Apple Lossless audio file");
        case TagLib::MP4::Properties::AAC: return QStringLiteral("AAC audio file");
        default: return QStringLiteral("MP4 audio file");
    }
}

QByteArray embeddedArtwork(const TagLib::FileRef& file) {
    // Embedded artwork, format-independent (TagLib 2 "complex properties").
    const auto pictures = file.complexProperties("PICTURE");
    TagLib::ByteVector best;
    for (const auto& picture : pictures) {
        const auto data = picture.find("data");
        if (data == picture.end()) continue;
        const TagLib::ByteVector bytes = data->second.toByteVector();
        const auto type = picture.find("pictureType");
        const bool front = type != picture.end() && type->second.toString() == "Front Cover";
        if (best.isEmpty() || front) best = bytes;
        if (front) break;
    }
    return QByteArray(best.data(), static_cast<qsizetype>(best.size()));
}

}  // namespace

quint32 soundCheckValue(std::optional<double> gainDb) {
    if (!gainDb || !std::isfinite(*gainDb)) return 0;
    // Cap the adjustment at +/-30 dB and reserve zero for missing data.
    return static_cast<quint32>(std::lround(1000.0 * std::pow(10.0, -std::clamp(*gainDb, -30.0, 30.0) / 10.0)));
}

QString longPathSafe(const QString& path) {
#ifdef _WIN32
    QString native = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    if (native.size() < 240 || native.startsWith(QLatin1String(R"(\\?\)"))) return native;
    if (native.startsWith(QLatin1String(R"(\\)"))) return QStringLiteral(R"(\\?\UNC\)") + native.mid(2);
    return QStringLiteral(R"(\\?\)") + native;
#else
    return path;
#endif
}

QString TagReader::mp4AudioType(const QString& path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix != u"m4a" && suffix != u"mp4" && suffix != u"m4b") return {};
#ifdef _WIN32
    const QString safePath = longPathSafe(path);
    TagLib::MP4::File file(reinterpret_cast<const wchar_t*>(safePath.utf16()));
#else
    TagLib::MP4::File file(QFile::encodeName(path).constData());
#endif
    return readMp4AudioType(file.audioProperties());
}

QByteArray TagReader::readArtwork(const QString& path) {
    AudioFileStream stream(path);
    const TagLib::FileRef file(&stream, false);
    return file.isNull() ? QByteArray() : embeddedArtwork(file);
}

QString TagReader::readLyrics(const QString& path) {
    AudioFileStream stream(path);
    const TagLib::FileRef file(&stream, false);
    if (file.isNull()) return {};
    const auto lyrics = [](const TagLib::PropertyMap& properties) {
        for (const auto* key : {"LYRICS", "UNSYNCEDLYRICS"}) {
            const auto value = property(properties, key);
            if (!value.isEmpty()) return value;
        }
        for (const auto& [key, values] : properties) {
            if (key.startsWith("LYRICS:") && !values.isEmpty()) {
                const auto value = toQString(values.front());
                if (!value.isEmpty()) return value;
            }
        }
        return QString();
    };
    if (const auto* mp4 = dynamic_cast<const TagLib::MP4::File*>(file.file())) {
        if (const auto* tag = mp4->tag()) {
            const TagLib::String key("\xc2\xa9" "lyr", TagLib::String::UTF8);
            const auto values = tag->item(key).toStringList();
            if (!values.isEmpty()) return toQString(values.front());
        }
    }
    if (const auto value = lyrics(file.properties()); !value.isEmpty()) return value;
    if (auto* mpeg = dynamic_cast<TagLib::MPEG::File*>(file.file()); mpeg && mpeg->hasAPETag())
        return lyrics(mpeg->APETag()->properties());
    return {};
}

bool TagReader::read(const QString& path, AudioTags* tags, QString* error) {
    AudioFileStream stream(path);
    const TagLib::FileRef file(&stream);
    const QString suffix = QFileInfo(path).suffix().toLower();
    const auto* audio = file.isNull() ? nullptr : file.audioProperties();
    if (!audio || (!audio->sampleRate() && suffix != u"aac")) {
        if (error) {
            *error = !stream.isOpen() ? QStringLiteral("could not open the audio file")
                     : suffix.isEmpty() ? QStringLiteral("not a supported audio file")
                     : QStringLiteral("not a supported audio file (its contents may not match the .%1 extension)")
                           .arg(suffix);
        }
        return false;
    }
    tags->detectedSuffix = detectedSuffix(file.file(), suffix, audio->sampleRate());

    if (const TagLib::Tag* tag = file.tag()) {
        tags->title = toQString(tag->title());
        tags->artist = toQString(tag->artist());
        tags->album = toQString(tag->album());
        tags->genre = toQString(tag->genre());
        tags->comment = toQString(tag->comment());
        tags->year = static_cast<int>(tag->year());
        tags->trackNumber = static_cast<int>(tag->track());
    }

    const TagLib::PropertyMap props = file.properties();
    tags->volumeGainDb = readGain(file, props);
    tags->albumArtist = property(props, "ALBUMARTIST");
    tags->composer = property(props, "COMPOSER");
    tags->compilation = property(props, "COMPILATION") == QLatin1String("1");
    parsePair(property(props, "TRACKNUMBER"), &tags->trackNumber, &tags->trackCount);
    if (const QString total = property(props, "TRACKTOTAL"); !total.isEmpty()) tags->trackCount = total.toInt();
    parsePair(property(props, "DISCNUMBER"), &tags->discNumber, &tags->discCount);
    if (const QString total = property(props, "DISCTOTAL"); !total.isEmpty()) tags->discCount = total.toInt();

    if (tags->title.isEmpty()) tags->title = QFileInfo(path).completeBaseName();

    tags->lengthMs = audio->lengthInMilliseconds();
    tags->bitrateKbps = audio->bitrate();
    tags->sampleRate = audio->sampleRate();
    tags->mp4AudioType = readMp4AudioType(audio);

    if (const auto artwork = embeddedArtwork(file); !artwork.isEmpty()) tags->artwork = artwork;
    return true;
}

}  // namespace mampod
