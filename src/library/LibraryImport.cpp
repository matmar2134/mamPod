#include "library/LibraryImport.h"
#include "device/SmartGpod.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QTextStream>
#include <QUrl>
#include <QXmlStreamReader>

#include <algorithm>
#include <limits>

namespace mampod {
namespace {

QString trImport(const char* message) {
    return QCoreApplication::translate("LibraryImport", message);
}

// Hold at most one track dictionary and one playlist dictionary at a time.
// Only read scalars that are used by the importer.
class PlistReader {
public:
    PlistReader(QIODevice* input, const std::atomic<bool>& cancel) : xml(input), m_cancel(cancel) {}

    bool next() { return !m_cancel && xml.readNextStartElement(); }
    void skip() {
        int depth = 1;
        while (depth && !m_cancel && !xml.atEnd()) {
            const auto token = xml.readNext();
            if (token == QXmlStreamReader::StartElement) ++depth;
            if (token == QXmlStreamReader::EndElement) --depth;
        }
    }

    template <typename Handler>
    void dict(Handler handler) {
        if (xml.name() != u"dict") {
            xml.raiseError(trImport("Expected a plist dictionary."));
            return;
        }
        while (next()) {
            if (xml.name() != u"key") {
                xml.raiseError(trImport("Expected a plist key."));
                return;
            }
            const QString key = xml.readElementText();
            if (!next()) {
                if (!m_cancel && !xml.hasError()) xml.raiseError(trImport("Missing plist value."));
                return;
            }
            handler(key);
        }
    }

    template <typename Handler>
    void array(Handler handler) {
        if (xml.name() != u"array") {
            xml.raiseError(trImport("Expected a plist array."));
            return;
        }
        while (next()) handler();
    }

    QString scalar(QStringView type) {
        if (xml.name() == type) return xml.readElementText();
        skip();
        return {};
    }
    bool flag() {
        const bool value = xml.name() == u"true";
        skip();
        return value;
    }
    int count() {
        return static_cast<int>(std::clamp(scalar(u"integer").toLongLong(), 0LL,
                                           static_cast<qint64>(std::numeric_limits<int>::max())));
    }
    qint64 date() {
        const auto value = QDateTime::fromString(scalar(u"date"), Qt::ISODate);
        return value.isValid() ? value.toMSecsSinceEpoch() : 0;
    }

    QXmlStreamReader xml;

private:
    const std::atomic<bool>& m_cancel;
};

ITunesTrack readTrack(PlistReader& reader, qint64 id) {
    ITunesTrack track;
    track.id = id;
    bool computedRating = false;
    reader.dict([&](const QString& key) {
        if (key == u"Track ID") track.id = reader.scalar(u"integer").toLongLong();
        else if (key == u"Name") track.name = reader.scalar(u"string");
        else if (key == u"Location") track.location = reader.scalar(u"string");
        else if (key == u"Artist") track.artist = reader.scalar(u"string");
        else if (key == u"Album") track.album = reader.scalar(u"string");
        else if (key == u"Total Time") track.lengthMs = reader.scalar(u"integer").toLongLong();
        else if (key == u"Rating") track.rating = std::min(reader.count(), 100);
        // iTunes fills in Rating from the album rating; that isn't the song's own rating.
        else if (key == u"Rating Computed") computedRating = reader.flag();
        else if (key == u"Play Count") track.plays = reader.count();
        else if (key == u"Skip Count") track.skips = reader.count();
        else if (key == u"Play Date UTC") track.playedMs = reader.date();
        else if (key == u"Skip Date") track.skippedMs = reader.date();
        else if (key == u"Date Added") track.addedMs = reader.date();
        else if (key == u"Track Type") {
            const QString type = reader.scalar(u"string");
            if (type.compare(u"URL", Qt::CaseInsensitive) == 0 || type.compare(u"Remote", Qt::CaseInsensitive) == 0)
                track.nonMusic = true;
        } else if (key == u"Podcast" || key == u"Has Video" || key == u"Video" || key == u"Music Video" ||
                   key == u"Movie" || key == u"TV Show") {
            if (reader.flag()) track.nonMusic = true;
        } else {
            reader.skip();
        }
    });
    if (computedRating) track.rating = 0;
    return track;
}

ITunesPlaylist readITunesPlaylist(PlistReader& reader) {
    ITunesPlaylist playlist;
    bool smart = false;
    QByteArray smartInfo;
    QByteArray smartCriteria;
    bool folder = false;
    bool builtIn = false;
    reader.dict([&](const QString& key) {
        if (key == u"Name") playlist.name = reader.scalar(u"string");
        else if (key == u"Playlist Persistent ID") playlist.persistentId = reader.scalar(u"string");
        else if (key == u"Folder") folder = reader.flag();
        else if (key == u"Master" || key == u"Library" || key == u"Music") {
            if (reader.flag()) builtIn = true;
        } else if (key == u"Distinguished Kind") {
            builtIn = true;
            reader.skip();
        } else if (key == u"Smart Info" || key == u"Smart Criteria") {
            smart = true;
            auto& blob = key == u"Smart Info" ? smartInfo : smartCriteria;
            blob = QByteArray::fromBase64(reader.scalar(u"data").toLatin1());
        } else if (key == u"Playlist Items" && !smart && !folder && !builtIn) {
            reader.array([&] {
                reader.dict([&](const QString& itemKey) {
                    if (itemKey == u"Track ID") playlist.tracks << reader.scalar(u"integer").toLongLong();
                    else reader.skip();
                });
            });
        } else {
            reader.skip();
        }
    });
    if (builtIn) playlist.skipReason = trImport("Built-in playlist");
    else if (folder) playlist.skipReason = trImport("Playlist folder");
    else if (playlist.name.trimmed().isEmpty()) playlist.skipReason = trImport("Unnamed playlist");
    else if (smart) {
        int unsupportedRule = 0;
        playlist.rules = parseITunesSmartRules(smartInfo, smartCriteria, unsupportedRule);
        if (!playlist.rules)
            playlist.skipReason = unsupportedRule
                ? trImport("Smart playlist %1: rule %2 not supported").arg(playlist.name).arg(unsupportedRule)
                : trImport("Smart playlist %1: settings or data not supported").arg(playlist.name);
        playlist.tracks.clear();
    }
    if (!playlist.skipReason.isEmpty()) {
        if (!smart || builtIn || folder || playlist.name.trimmed().isEmpty())
            playlist.skipReason = QStringLiteral("%1: %2").arg(playlist.skipReason, playlist.name);
        playlist.tracks.clear();
    }
    return playlist;
}

}  // namespace

bool readITunesLibrary(const QString& path, const std::atomic<bool>& cancel,
                       const std::function<bool(const ITunesTrack&)>& track,
                       const std::function<void(ITunesPlaylist&&)>& playlist,
                       const std::function<void(int, int)>& progress, QString& libraryId, QString& error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = file.errorString();
        return false;
    }
    PlistReader reader(&file, cancel);
    const int total = static_cast<int>(file.size() / 1024);
    int lastProgress = -1;
    bool hasLibrary = false;
    bool ok = true;
    if (reader.next() && reader.xml.name() == u"plist" && reader.next()) {
        reader.dict([&](const QString& key) {
            if (!ok) return;
            if (key == u"Tracks") {
                hasLibrary = true;
                reader.dict([&](const QString& id) {
                    const auto item = readTrack(reader, id.toLongLong());
                    if (!cancel && !reader.xml.hasError() && !track(item)) {
                        ok = false;
                        reader.xml.raiseError(trImport("Could not save the imported track."));
                    }
                    const int done = static_cast<int>(file.pos() / 1024);
                    if (done != lastProgress) {
                        progress(done, total);
                        lastProgress = done;
                    }
                });
            } else if (key == u"Playlists") {
                hasLibrary = true;
                reader.array([&] { playlist(readITunesPlaylist(reader)); });
            } else if (key == u"Library Persistent ID") {
                libraryId = reader.scalar(u"string");
            } else {
                reader.skip();
            }
        });
    }
    while (!cancel && !reader.xml.atEnd()) reader.xml.readNext();
    if (cancel || !ok) return false;
    if (reader.xml.hasError() || !hasLibrary) {
        error = reader.xml.hasError()
            ? trImport("XML error on line %1: %2").arg(reader.xml.lineNumber()).arg(reader.xml.errorString())
            : trImport("The file does not contain an iTunes library.");
        return false;
    }
    return true;
}

QString localFileUrl(const QString& location) {
    QUrl url = QUrl::fromEncoded(location.toUtf8());
    if (!url.isValid() || !url.isLocalFile()) return {};
    if (url.host().compare(u"localhost", Qt::CaseInsensitive) == 0) url.setHost(QString());
    const QString path = url.toLocalFile();
    return QDir::isAbsolutePath(path) ? path : QString();
}

QStringList resolvePlaylistEntry(const QString& location, const QString& directory, const QStringList& libraryFolders) {
    if (location.startsWith(u"file:", Qt::CaseInsensitive)) {
        const QString localPath = localFileUrl(location);
        if (localPath.isEmpty()) return {};
        QString normalized = localPath;
        normalized.replace(u'\\', u'/');
        if (normalized == localPath) return {localPath};
        return {localPath, normalized};
    }
    QString path = location;
    path.replace(u'\\', u'/');
    if (QDir::isAbsolutePath(path)) return {path};
    static const QRegularExpression scheme(QStringLiteral("^[a-zA-Z][a-zA-Z0-9+.-]*:"));
    if (scheme.match(path).hasMatch()) return {};
    QStringList paths{QDir(directory).absoluteFilePath(path)};
    for (const QString& folder : libraryFolders) {
        const QString candidate = QDir(folder).absoluteFilePath(path);
        if (candidate != paths.front()) paths << candidate;
    }
    return paths;
}

QStringList playlistPathVariants(const QString& path) {
    const auto fileNameStart = path.lastIndexOf(u'/') + 1;
    const QString name = path.mid(fileNameStart);
    static const QRegularExpression discTrack(QStringLiteral("^\\d+-\\d+\\s*-\\s*"));
    const auto prefixLength = discTrack.match(name).capturedLength();
    const QString directory = path.left(fileNameStart);
    QStringList variants;
    if (prefixLength > 0) variants << directory + name.mid(prefixLength);
    if (name.endsWith(u".flac", Qt::CaseInsensitive)) {
        const QString converted = name.chopped(5) + QStringLiteral(".m4a");
        variants << directory + converted;
        if (prefixLength > 0) variants << directory + converted.mid(prefixLength);
    }
    return variants;
}

bool readPlaylist(const QString& path, const std::atomic<bool>& cancel, QList<PlaylistEntry>& entries, QString& error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = file.errorString();
        return false;
    }
    const QString extension = QFileInfo(path).suffix().toLower();
    QTextStream stream(&file);
#ifdef Q_OS_WIN
    stream.setEncoding(extension == u"m3u" ? QStringConverter::System : QStringConverter::Utf8);
#else
    stream.setEncoding(extension == u"m3u" ? QStringConverter::Latin1 : QStringConverter::Utf8);
#endif
    // QTextStream detects UTF BOMs regardless of the default encoding.
    static const QRegularExpression field(QStringLiteral("^(File|Title)([0-9]+)\\s*=(.*)$"),
                                          QRegularExpression::CaseInsensitiveOption);
    QMap<int, PlaylistEntry> pls;
    QString title;
    while (!cancel && !stream.atEnd()) {
        const QString line = stream.readLine().trimmed();
        if (extension == u"pls") {
            const auto match = field.match(line);
            bool validIndex = false;
            const int index = match.capturedView(2).toInt(&validIndex);
            if (!validIndex || index < 1) continue;
            auto& entry = pls[index];
            if (match.capturedView(1).compare(u"File", Qt::CaseInsensitive) == 0)
                entry.location = match.captured(3).trimmed();
            else
                entry.title = match.captured(3).trimmed();
        } else if (line.startsWith(u"#EXTINF:", Qt::CaseInsensitive)) {
            const auto comma = line.indexOf(u',');
            title = comma < 0 ? QString() : line.mid(comma + 1).trimmed();
        } else if (!line.isEmpty() && !line.startsWith(u'#')) {
            entries.append({line, title});
            title.clear();
        }
    }
    for (const auto& entry : std::as_const(pls)) {
        if (!entry.location.isEmpty()) entries << entry;
    }
    if (file.error() != QFileDevice::NoError) error = file.errorString();
    return !cancel && error.isEmpty();
}

}  // namespace mampod
