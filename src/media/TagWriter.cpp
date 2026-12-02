#include "media/TagWriter.h"

#include "media/TagReader.h"

#include <QBuffer>
#include <QFile>
#include <QImage>
#include <QImageReader>

#include <taglib/fileref.h>
#include <taglib/mpegfile.h>
#include <taglib/tpropertymap.h>
#include <taglib/tvariant.h>

namespace mampod {
namespace {

TagLib::String toTagLib(const QString& s) {
    return TagLib::String(s.toStdWString());
}

QString first(const TagLib::PropertyMap& map, const char* key) {
    const auto it = map.find(key);
    return it == map.end() || it->second.isEmpty() ? QString() : QString::fromStdWString(it->second.front().toWString());
}

void setText(TagLib::PropertyMap& map, const char* key, const QString& value) {
    const QString trimmed = value.trimmed();
    if (trimmed.isEmpty()) map.erase(key);
    else map.replace(key, TagLib::StringList(toTagLib(trimmed)));
}

// "3/12" style pair. The separate total keys (Vorbis comments) are removed so
// they can't contradict the new value.
void setPair(TagLib::PropertyMap& map, const char* key, const char* totalKey, const QVariant* number,
             const QVariant* total) {
    const QStringList old = first(map, key).split(u'/');
    int n = old.value(0).trimmed().toInt();
    int t = old.size() > 1 ? old[1].trimmed().toInt() : first(map, totalKey).toInt();
    if (number) n = std::max(0, number->toInt());
    if (total) t = std::max(0, total->toInt());
    map.erase(totalKey);
    if (n <= 0 && t <= 0) map.erase(key);
    else map.replace(key, TagLib::StringList(toTagLib(t > 0 ? QStringLiteral("%1/%2").arg(n).arg(t) : QString::number(n))));
}

// JPEG and PNG are stored as they are; anything else is converted to JPEG.
bool loadPicture(const QString& file, QByteArray* data, QString* mime, QString* error) {
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("could not read %1").arg(file);
        return false;
    }
    *data = f.readAll();
    QBuffer buffer(data);
    const QByteArray format = QImageReader(&buffer).format().toLower();
    if (format == "jpeg" || format == "jpg") {
        *mime = QStringLiteral("image/jpeg");
        return true;
    }
    if (format == "png") {
        *mime = QStringLiteral("image/png");
        return true;
    }
    QImage image;
    if (!image.loadFromData(*data)) {
        if (error) *error = QStringLiteral("%1 is not an image").arg(file);
        return false;
    }
    data->clear();
    QBuffer out(data);
    out.open(QIODevice::WriteOnly);
    image.convertToFormat(QImage::Format_RGB888).save(&out, "JPEG", 92);
    *mime = QStringLiteral("image/jpeg");
    return true;
}

}  // namespace

bool TagWriter::write(const QString& path, const QHash<TrackField, QVariant>& fields, const QString& artworkFile,
                      bool removeArtwork, QString* error) {
    QByteArray picture;
    QString mime;
    if (!artworkFile.isEmpty() && !loadPicture(artworkFile, &picture, &mime, error)) return false;

#ifdef _WIN32
    const QString safePath = longPathSafe(path);
    TagLib::FileRef file(reinterpret_cast<const wchar_t*>(safePath.utf16()), false);
#else
    TagLib::FileRef file(QFile::encodeName(path).constData(), false);
#endif
    if (file.isNull()) {
        if (error) *error = QStringLiteral("unsupported or unreadable file");
        return false;
    }

    bool changed = false;
    TagLib::PropertyMap map = file.properties();
    auto field = [&](TrackField f) -> const QVariant* {
        const auto it = fields.constFind(f);
        return it == fields.constEnd() ? nullptr : &it.value();
    };
    const std::pair<TrackField, const char*> textFields[] = {
        {TrackField::Title, "TITLE"},       {TrackField::Artist, "ARTIST"},
        {TrackField::AlbumArtist, "ALBUMARTIST"}, {TrackField::Album, "ALBUM"},
        {TrackField::Genre, "GENRE"},       {TrackField::Composer, "COMPOSER"},
        {TrackField::Comment, "COMMENT"},
    };
    for (const auto& [f, key] : textFields) {
        if (const QVariant* v = field(f)) {
            setText(map, key, v->toString());
            changed = true;
        }
    }
    if (const QVariant* v = field(TrackField::Year)) {
        setText(map, "DATE", v->toInt() > 0 ? QString::number(v->toInt()) : QString());
        changed = true;
    }
    if (field(TrackField::TrackNumber) || field(TrackField::TrackCount)) {
        setPair(map, "TRACKNUMBER", "TRACKTOTAL", field(TrackField::TrackNumber), field(TrackField::TrackCount));
        changed = true;
    }
    if (field(TrackField::DiscNumber) || field(TrackField::DiscCount)) {
        setPair(map, "DISCNUMBER", "DISCTOTAL", field(TrackField::DiscNumber), field(TrackField::DiscCount));
        changed = true;
    }
    if (const QVariant* v = field(TrackField::Compilation)) {
        setText(map, "COMPILATION", v->toBool() ? QStringLiteral("1") : QString());
        changed = true;
    }
    if (changed) file.setProperties(map);

    if (removeArtwork) {
        file.setComplexProperties("PICTURE", {});
        changed = true;
    }
    if (!picture.isEmpty()) {
        TagLib::VariantMap cover;
        cover["data"] = TagLib::ByteVector(picture.constData(), static_cast<unsigned int>(picture.size()));
        cover["mimeType"] = toTagLib(mime);
        cover["pictureType"] = TagLib::String("Front Cover");
        cover["description"] = TagLib::String();
        file.setComplexProperties("PICTURE", {cover});
        changed = true;
    }
    if (!changed) return true;

    bool saved;
    if (auto* mpeg = dynamic_cast<TagLib::MPEG::File*>(file.file())) {
        // ID3v2.3: still the version every player and Windows reads.
        int tags = TagLib::MPEG::File::ID3v2;
        if (mpeg->hasID3v1Tag()) tags |= TagLib::MPEG::File::ID3v1;
        if (mpeg->hasAPETag()) tags |= TagLib::MPEG::File::APE;
        saved = mpeg->save(tags, TagLib::File::StripNone, TagLib::ID3v2::v3, TagLib::File::DoNotDuplicate);
    } else {
        saved = file.save();
    }
    if (!saved && error) *error = QStringLiteral("could not save the file (is it read-only or in use?)");
    return saved;
}

}  // namespace mampod
