#include "media/TagReader.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <taglib/audioproperties.h>
#include <taglib/fileref.h>
#include <taglib/mp4file.h>
#include <taglib/mp4properties.h>
#include <taglib/tag.h>
#include <taglib/tpropertymap.h>
#include <taglib/tvariant.h>

namespace mampod {
namespace {

QString toQString(const TagLib::String& s) {
    return QString::fromStdWString(s.toWString()).trimmed();
}

QString property(const TagLib::PropertyMap& map, const char* key) {
    const auto it = map.find(key);
    return it == map.end() || it->second.isEmpty() ? QString() : toQString(it->second.front());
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

}  // namespace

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

bool TagReader::read(const QString& path, AudioTags* tags, QString* error) {
#ifdef _WIN32
    const QString safePath = longPathSafe(path);
    TagLib::FileRef file(reinterpret_cast<const wchar_t*>(safePath.utf16()), true, TagLib::AudioProperties::Average);
#else
    TagLib::FileRef file(QFile::encodeName(path).constData(), true, TagLib::AudioProperties::Average);
#endif
    if (file.isNull()) {
        if (error) *error = QStringLiteral("unsupported or unreadable file");
        return false;
    }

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
    tags->albumArtist = property(props, "ALBUMARTIST");
    tags->composer = property(props, "COMPOSER");
    tags->compilation = property(props, "COMPILATION") == QLatin1String("1");
    parsePair(property(props, "TRACKNUMBER"), &tags->trackNumber, &tags->trackCount);
    if (const QString total = property(props, "TRACKTOTAL"); !total.isEmpty()) tags->trackCount = total.toInt();
    parsePair(property(props, "DISCNUMBER"), &tags->discNumber, &tags->discCount);
    if (const QString total = property(props, "DISCTOTAL"); !total.isEmpty()) tags->discCount = total.toInt();

    if (tags->title.isEmpty()) tags->title = QFileInfo(path).completeBaseName();

    if (const TagLib::AudioProperties* audio = file.audioProperties()) {
        tags->lengthMs = audio->lengthInMilliseconds();
        tags->bitrateKbps = audio->bitrate();
        tags->sampleRate = audio->sampleRate();
        tags->mp4AudioType = readMp4AudioType(audio);
    }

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
    if (!best.isEmpty()) tags->artwork = QByteArray(best.data(), static_cast<qsizetype>(best.size()));
    return true;
}

}  // namespace mampod
