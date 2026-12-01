#include "library/Exporter.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTextStream>

#include <algorithm>

namespace mampod {
namespace {

// Safe on Windows, macOS and Linux (and FAT32 drives).
QString cleanName(QString s, const QString& fallback) {
    static const QRegularExpression bad(QStringLiteral(R"([<>:"/\\|?*\x00-\x1f])"));
    s.replace(bad, QStringLiteral("_"));
    s = s.simplified();
    while (s.endsWith(u'.') || s.endsWith(u' ')) s.chop(1);
    if (s.size() > 80) s = s.left(80).trimmed();
    return s.isEmpty() ? fallback : s;
}

QString escapeTsv(QString s) {
    s.replace(u'\t', u' ');
    s.replace(u'\n', u' ');
    return s;
}

}  // namespace

QString Exporter::relativePathFor(const Track& t) {
    const QString artist =
        cleanName(t.compilation ? QStringLiteral("Compilations") : (t.albumArtist.isEmpty() ? t.artist : t.albumArtist),
                  QStringLiteral("Unknown Artist"));
    const QString album = cleanName(t.album, QStringLiteral("Unknown Album"));
    QString file;
    if (t.discCount > 1 && t.discNumber > 0) file += QStringLiteral("%1-").arg(t.discNumber);
    if (t.trackNumber > 0) file += QStringLiteral("%1 ").arg(t.trackNumber, 2, 10, QLatin1Char('0'));
    file += cleanName(t.title, QStringLiteral("Track"));
    const QString suffix = QFileInfo(QString(t.ipodPath).replace(u':', u'/')).suffix().toLower();
    if (!suffix.isEmpty()) file += u'.' + suffix;
    return artist + u'/' + album + u'/' + file;
}

Exporter::Result Exporter::exportTracks(const QVector<Track>& tracks, const QString& mountPoint, const QString& folder,
                                        const Progress& progress, const std::atomic<bool>& cancel) {
    Result result;
    const QDir root(folder);
    for (int i = 0; i < tracks.size(); ++i) {
        if (cancel) break;
        const Track& t = tracks[i];
        const QString relative = relativePathFor(t);
        if (progress) progress(i, static_cast<int>(tracks.size()), relative);

        const QString source = t.filePath(mountPoint);
        const QString target = root.filePath(relative);
        if (QFileInfo::exists(target)) {
            ++result.skipped;
            continue;
        }
        if (!QFileInfo::exists(source)) {
            result.errors << QStringLiteral("%1 — %2: file missing on the iPod").arg(t.artist, t.title);
            continue;
        }
        QDir().mkpath(QFileInfo(target).absolutePath());
        if (!QFile::copy(source, target)) {
            result.errors << QStringLiteral("%1 — %2: copy failed").arg(t.artist, t.title);
            continue;
        }
        // Files on the iPod are often marked read-only.
        QFile::setPermissions(target, QFile::permissions(target) | QFile::WriteOwner);
        ++result.copied;
    }
    if (progress) progress(static_cast<int>(tracks.size()), static_cast<int>(tracks.size()), {});
    return result;
}

bool Exporter::writeM3u(const QString& playlistName, const QVector<Track>& tracks, const QString& folder,
                        QString* error) {
    QSaveFile file(QDir(folder).filePath(cleanName(playlistName, QStringLiteral("Playlist")) + QStringLiteral(".m3u8")));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error) *error = file.errorString();
        return false;
    }
    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    out << "#EXTM3U\n";
    for (const Track& t : tracks) {
        out << "#EXTINF:" << t.lengthMs / 1000 << ',' << t.artist << " - " << t.title << '\n';
        out << QDir::toNativeSeparators(relativePathFor(t)) << '\n';
    }
    if (!file.commit()) {
        if (error) *error = file.errorString();
        return false;
    }
    return true;
}

int Exporter::writeScrobblerLog(const QVector<Track>& tracks, const QString& path, QString* error) {
    struct Play {
        const Track* track;
        qint64 timestamp;
    };
    QVector<Play> plays;
    for (const Track& t : tracks) {
        if (t.recentPlayCount <= 0 || !t.lastPlayed.isValid()) continue;
        // Only the last play time is recorded; space earlier plays back from it
        // by the song length so each play gets a distinct, plausible time.
        const qint64 last = t.lastPlayed.toSecsSinceEpoch();
        const qint64 step = std::max<qint64>(t.lengthMs / 1000, 30);
        for (int n = 0; n < t.recentPlayCount; ++n) plays.append({&t, last - n * step});
    }
    std::sort(plays.begin(), plays.end(), [](const Play& a, const Play& b) { return a.timestamp < b.timestamp; });

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error) *error = file.errorString();
        return -1;
    }
    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    out << "#AUDIOSCROBBLER/1.1\n#TZ/UTC\n#CLIENT/mamPod " MAMPOD_VERSION "\n";
    for (const Play& p : plays) {
        const Track& t = *p.track;
        out << escapeTsv(t.artist) << '\t' << escapeTsv(t.album) << '\t' << escapeTsv(t.title) << '\t'
            << (t.trackNumber > 0 ? QString::number(t.trackNumber) : QString()) << '\t' << t.lengthMs / 1000
            << "\tL\t" << p.timestamp << "\t\n";
    }
    if (!file.commit()) {
        if (error) *error = file.errorString();
        return -1;
    }
    return static_cast<int>(plays.size());
}

}  // namespace mampod
