#include "library/LibraryOrganizer.h"

#include "library/LibraryDatabase.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#ifdef _WIN32
#include <qt_windows.h>
#include <system_error>
#endif

namespace mampod::LibraryOrganizer {
namespace {

constexpr int componentLimit = 72;

QString trimEnd(QString name) {
    while (name.endsWith(u'.') || (!name.isEmpty() && name.back().isSpace())) name.chop(1);
    return name;
}

QString shorten(QString name, int limit) {
    name.truncate(limit);
    if (!name.isEmpty() && name.back().isHighSurrogate()) name.chop(1);
    return trimEnd(name);
}

QString component(const QString& text, const QString& fallback) {
    QString name = text.trimmed();
    for (QChar& ch : name) {
        if (ch.category() == QChar::Other_Control || QStringView(u"\\/:*?\"<>|").contains(ch)) ch = u'_';
    }
    name = trimEnd(name);
    if (name.isEmpty()) return fallback;
    static const QRegularExpression reserved(
        QStringLiteral("^(CON|PRN|AUX|NUL|COM[1-9¹²³]|LPT[1-9¹²³])$"),
        QRegularExpression::CaseInsensitiveOption);
    if (reserved.match(trimEnd(name.section(u'.', 0, 0))).hasMatch()) name.prepend(u'_');
    return shorten(name, componentLimit);
}

bool inside(const QString& root, const QString& path) {
    const QString rootKey = LibraryDatabase::pathKey(root);
    const QString key = LibraryDatabase::pathKey(path);
    const QString prefix = rootKey.endsWith(u'/') ? rootKey : rootKey + u'/';
    return key != rootKey && key.startsWith(prefix);
}

}  // namespace

QString relativePath(const Track& track) {
    const QString artist = track.compilation ? QStringLiteral("Various Artists")
        : component(track.albumArtist, component(track.artist, QStringLiteral("Unknown Artist")));
    const QString album = component(track.album, QStringLiteral("Unknown Album"));
    QString prefix;
    if (track.trackNumber > 0) {
        if (track.discCount > 1 && track.discNumber > 0) prefix = QString::number(track.discNumber) + u'-';
        prefix += QStringLiteral("%1 ").arg(track.trackNumber, 2, 10, u'0');
    }
    const QString suffix = QFileInfo(track.localPath).suffix().toLower();
    const QString extension = suffix.isEmpty() ? QString() : u'.' + suffix;
    const QString title = component(track.title, QStringLiteral("Unknown Title"));
    return artist + u'/' + album + u'/' + shorten(prefix + title, qMax(1, componentLimit - int(extension.size()))) +
           extension;
}

LibraryMove planMove(const Track& track, const QStringList& folders, QSet<QString>& occupied) {
    if (track.missing || track.localPath.isEmpty()) return {};
    const QString source = LibraryDatabase::normalizePath(track.localPath);
    QString root;
    for (const QString& folder : folders) {
        if (folder.size() > root.size() && inside(folder, source)) root = folder;
    }
    if (root.isEmpty()) return {};

    const QString sourceKey = LibraryDatabase::pathKey(source);
    const QFileInfo desired(QDir(root).filePath(relativePath(track)));
    const QString suffix = QFileInfo(source).suffix().toLower();
    const QString extension = suffix.isEmpty() ? QString() : u'.' + suffix;
    const QString stem = desired.fileName().chopped(extension.size());
    QString target = desired.absoluteFilePath();
    for (int number = 2; ; ++number) {
        const QString key = LibraryDatabase::pathKey(target);
        if (key == sourceKey) {
            // Windows directories are shared by other tracks. Keep their existing
            // spelling when only the filename needs a case change.
            target = QDir(QFileInfo(source).absolutePath()).filePath(QFileInfo(target).fileName());
            if (target == source) return {};
            break;
        }
        const QFileInfo existing(target);
        if (!occupied.contains(key) && !existing.exists() && !existing.isSymLink()) break;
        const QString collisionSuffix = QStringLiteral(" (%1)").arg(number);
        const int limit = qMax(1, componentLimit - int(collisionSuffix.size() + extension.size()));
        target = desired.dir().filePath(shorten(stem, limit) + collisionSuffix + extension);
    }
    occupied.insert(LibraryDatabase::pathKey(target));
    return {track.id, root, source, target};
}

bool isSafePath(const QString& root, const QString& path) {
    if (!inside(root, path) || !QFileInfo(root).isDir()) return false;
    for (QString current = path; inside(root, current); current = QFileInfo(current).absolutePath()) {
        const QFileInfo info(current);
        if (info.isSymLink() || info.isJunction()) return false;
    }
    return true;
}

bool renameFile(const QString& source, const QString& target, QString& error) {
#ifdef _WIN32
    // MoveFileEx supports case-only renames on Windows and rejects existing
    // destinations without MOVEFILE_REPLACE_EXISTING. Keep this a rename.
    const auto nativePath = [](const QString& path) {
        const QString native = QDir::toNativeSeparators(path);
        if (native.size() < MAX_PATH || native.startsWith(QStringLiteral("\\\\?\\"))) return native;
        if (native.startsWith(QStringLiteral("\\\\"))) return QStringLiteral("\\\\?\\UNC\\") + native.mid(2);
        return QStringLiteral("\\\\?\\") + native;
    };
    const QString from = nativePath(source);
    const QString to = nativePath(target);
    if (MoveFileExW(reinterpret_cast<LPCWSTR>(from.utf16()), reinterpret_cast<LPCWSTR>(to.utf16()), 0)) return true;
    error = QString::fromLocal8Bit(std::system_category().message(GetLastError()).c_str());
#else
    QFile file(source);
    if (file.rename(target)) return true;
    error = file.errorString();
#endif
    return false;
}

void removeEmptyParents(const QString& root, const QString& path) {
    QString parent = QFileInfo(path).absolutePath();
    while (inside(root, parent) && isSafePath(root, parent) && QDir().rmdir(parent))
        parent = QFileInfo(parent).absolutePath();
}

}  // namespace mampod::LibraryOrganizer
