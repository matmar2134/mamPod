// Command-line front end to DeviceSession, for testing reads and writes
// against fake iPods and copies of real databases.
//
//   mampod_cli <ipod> info
//   mampod_cli <ipod> list [count]
//   mampod_cli <ipod> playlists
//   mampod_cli <ipod> add <file-or-folder>...
//   mampod_cli <ipod> delete <track-id>...
//   mampod_cli <ipod> edit <track-id> field=value...   (title, artist, album, genre, year, rating, ...)
//   mampod_cli <ipod> playlist-create <name> [track-id...]
//   mampod_cli <ipod> playlist-delete <playlist-id>
//   mampod_cli <ipod> voiceover on|off                 (iPod shuffle 3rd/4th gen)
//   mampod_cli <ipod> backup
//   mampod_cli <ipod> artwork <track-id> <out.png>
//
//   mampod_cli --library <library.sqlite> add-folder <folder>
//   mampod_cli --library <library.sqlite> remove-folder <folder>
//   mampod_cli --library <library.sqlite> rescan
//   mampod_cli --library <library.sqlite> list [count]
//
// Writes are real: run them only on test folders or devices you have backed up.

#include "device/BackupManager.h"
#include "device/DeviceSession.h"
#include "library/LibrarySession.h"
#include "media/Transcoder.h"

#include <QCoreApplication>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QGuiApplication>
#include <QTextStream>

using namespace mampod;

namespace {

QTextStream out(stdout);

const QHash<QString, TrackField>& fieldNames() {
    static const QHash<QString, TrackField> map{
        {QStringLiteral("title"), TrackField::Title},       {QStringLiteral("artist"), TrackField::Artist},
        {QStringLiteral("albumartist"), TrackField::AlbumArtist}, {QStringLiteral("album"), TrackField::Album},
        {QStringLiteral("genre"), TrackField::Genre},       {QStringLiteral("composer"), TrackField::Composer},
        {QStringLiteral("comment"), TrackField::Comment},   {QStringLiteral("year"), TrackField::Year},
        {QStringLiteral("track"), TrackField::TrackNumber}, {QStringLiteral("tracks"), TrackField::TrackCount},
        {QStringLiteral("disc"), TrackField::DiscNumber},   {QStringLiteral("discs"), TrackField::DiscCount},
        {QStringLiteral("rating"), TrackField::Rating},     {QStringLiteral("compilation"), TrackField::Compilation},
    };
    return map;
}

void printTrack(const Track& t) {
    out << t.id << '\t' << t.artist << " — " << t.title << " [" << t.album << "] " << t.fileType << ' '
        << t.lengthMs / 1000 << "s" << (t.hasArtwork ? " art" : "") << " " << t.ipodPath << '\n';
}

int runLibrary(const QStringList& args) {
    LibrarySession session;
    SnapshotPtr snapshot;
    QString error;
    QObject::connect(&session, &LibrarySession::opened, [&](const SnapshotPtr& s, const QStringList& folders) {
        snapshot = s;
        out << "Folders: " << folders.join(QStringLiteral(", ")) << '\n';
    });
    QObject::connect(&session, &LibrarySession::openFailed, [&](const QString& e) { error = e; });
    QObject::connect(&session, &LibrarySession::progress, [&](const QString& message, int, int) {
        out << message << '\n';
        out.flush();
    });
    QObject::connect(&session, &LibrarySession::scanFinished,
                     [&](const LibraryScanResult& r, const SnapshotPtr& s, const QStringList&) {
                         snapshot = s;
                         out << (r.ok ? "" : "error: ") << r.message << '\n';
                         for (const QString& w : r.warnings) out << "  " << w << '\n';
                         if (!r.ok) error = r.message;
                     });
    QElapsedTimer timer;
    timer.start();
    session.open(args[0]);
    if (!error.isEmpty()) {
        out << "error: " << error << '\n';
        return 1;
    }
    const QString command = args[1];
    if (command == u"add-folder" && args.size() > 2) session.addFolder(args[2]);
    else if (command == u"remove-folder" && args.size() > 2) session.removeFolder(args[2]);
    else if (command == u"rescan") session.rescan();
    else if (command == u"list") {
        const int count = args.size() > 2 ? args[2].toInt() : 20;
        for (int i = 0; i < snapshot->tracks.size() && i < count; ++i) {
            const Track& t = snapshot->tracks[i];
            out << t.id << '	' << t.artist << " — " << t.title << " [" << t.album << "] " << t.fileType
                << (t.missing ? " MISSING " : " ") << t.localPath << '\n';
        }
    } else {
        out << "unknown library command\n";
        return 2;
    }
    out << snapshot->tracks.size() << " songs, " << timer.elapsed() << " ms\n";
    return error.isEmpty() ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);  // gdk-pixbuf/QImage need a GUI-capable app object
    QCoreApplication::setApplicationName(QStringLiteral("mamPod"));
    QCoreApplication::setOrganizationName(QStringLiteral("mamPod"));
    const QStringList args = app.arguments();
    if (args.value(1) == u"--library" && args.size() >= 4) return runLibrary(args.mid(2));
    if (args.size() < 3) {
        out << "usage: mampod_cli <ipod> <command> [args...]\n";
        return 2;
    }
    const QString mountPoint = QDir::fromNativeSeparators(args[1]);
    const QString command = args[2];
    const QStringList rest = args.mid(3);

    DeviceSession session;
    SnapshotPtr snapshot;
    QString failure;
    ChangeResult result;
    QObject::connect(&session, &DeviceSession::opened, [&](const SnapshotPtr& s) { snapshot = s; });
    QObject::connect(&session, &DeviceSession::openFailed, [&](const QString&, const QString& e) { failure = e; });
    QObject::connect(&session, &DeviceSession::changesApplied, [&](const ChangeResult& r, const SnapshotPtr& s) {
        result = r;
        snapshot = s;
    });
    QObject::connect(&session, &DeviceSession::progress, [](const QString& m, int d, int t) {
        out << "  [" << d << '/' << t << "] " << m << '\n';
        out.flush();
    });

    session.open(mountPoint);

    // rebuild-check: what Device → Rebuild Database would do (read-only).
    // rebuild: does it. Both work when the database can't be read.
    if (command == u"rebuild-check" || command == u"rebuild") {
        if (!snapshot) out << "database unreadable: " << failure << '\n';
        RebuildPlan plan;
        QObject::connect(&session, &DeviceSession::rebuildScanned, [&](const RebuildPlan& p) { plan = p; });
        session.scanForRebuild(mountPoint);
        out << "from scratch: " << (plan.fromScratch ? "yes" : "no") << "\ntracks in database: " << plan.tracksInDatabase
            << "\nmusic files on iPod: " << plan.filesOnIpod << "\nfiles to add: " << plan.filesToAdd.size()
            << "\nentries without a file: " << plan.missingFiles << '\n';
        for (const QString& f : std::as_const(plan.filesToAdd)) out << "  + " << f << '\n';
        out << "leftover copies: " << plan.copies.size() << " (" << plan.copiesBytes / (1024 * 1024) << " MB)\n";
        for (const QString& f : std::as_const(plan.copies)) out << "  = " << f << '\n';
        if (!plan.blocker.isEmpty()) {
            out << "blocked: " << plan.blocker << '\n';
            return 1;
        }
        if (command == u"rebuild-check" || !plan.hasWork()) return 0;
        plan.deleteCopies = rest.contains(QStringLiteral("--delete-copies"));
        session.rebuildDatabase(plan);
        out << (result.ok ? "OK: " : "FAILED: ") << result.message << '\n';
        for (const QString& w : result.warnings) out << "  warning: " << w << '\n';
        if (!result.backupPath.isEmpty()) out << "  backup: " << result.backupPath << '\n';
        return result.ok ? 0 : 1;
    }

    if (!snapshot) {
        out << "open failed: " << failure << '\n';
        return 1;
    }

    auto apply = [&](const ChangeSet& set, const QString& description) {
        session.applyChanges(set, description);
        out << (result.ok ? "OK: " : "FAILED: ") << result.message << '\n';
        for (const QString& w : result.warnings) out << "  warning: " << w << '\n';
        if (!result.backupPath.isEmpty()) out << "  backup: " << result.backupPath << '\n';
        if (!result.timing.isEmpty()) out << "  timing: " << result.timing << '\n';
        return result.ok ? 0 : 1;
    };

    const DeviceInfo& d = snapshot->device;
    if (command == u"info") {
        out << "name: " << d.name << "\nmodel: " << d.generation << " / " << d.model << " / " << d.modelNumber
            << "\nfirmware: " << d.firmware << "\nserial: " << d.serial << "\nfirewire: " << d.firewireGuid
            << "\ntracks: " << snapshot->tracks.size() << "\nplaylists: " << snapshot->playlists.size()
            << "\ncanWrite: " << (d.canWrite ? "yes" : "no ") << d.writeBlocker << "\nartwork: "
            << (d.supportsArtwork ? "yes" : "no") << "\nffmpeg: " << Transcoder::ffmpegPath() << '\n';
        return 0;
    }
    if (command == u"list") {
        const int n = rest.isEmpty() ? 20 : rest[0].toInt();
        for (int i = 0; i < std::min<qsizetype>(n, snapshot->tracks.size()); ++i) printTrack(snapshot->tracks[i]);
        return 0;
    }
    if (command == u"find") {
        for (const Track& t : snapshot->tracks) {
            if (t.title.contains(rest.value(0), Qt::CaseInsensitive)) printTrack(t);
        }
        return 0;
    }
    if (command == u"playlists") {
        for (const Playlist& p : snapshot->playlists) {
            out << p.id << '\t' << p.name << " (" << p.trackIndexes.size() << ")\n";
        }
        return 0;
    }
    if (command == u"add") {
        ChangeSet set;
        for (const QString& p : rest) {
            if (QFileInfo(p).isDir()) {
                QDirIterator it(p, QDir::Files, QDirIterator::Subdirectories);
                while (it.hasNext()) set.addFiles << it.next();
            } else {
                set.addFiles << p;
            }
        }
        return apply(set, QStringLiteral("CLI add"));
    }
    if (command == u"delete") {
        ChangeSet set;
        for (const QString& id : rest) set.deleteTracks << id.toULongLong();
        return apply(set, QStringLiteral("CLI delete"));
    }
    if (command == u"edit") {
        TrackEdit edit;
        edit.trackIds << rest.value(0).toULongLong();
        for (const QString& kv : rest.mid(1)) {
            const QString key = kv.section(u'=', 0, 0).toLower();
            const QString value = kv.section(u'=', 1);
            if (key == u"art") {
                edit.artworkFile = value;
            } else if (fieldNames().contains(key)) {
                edit.fields.insert(fieldNames().value(key), value);
            }
        }
        ChangeSet set;
        set.edits << edit;
        return apply(set, QStringLiteral("CLI edit"));
    }
    if (command == u"playlist-create") {
        PlaylistChange c;
        c.kind = PlaylistChange::Kind::Create;
        c.name = rest.value(0);
        for (const QString& id : rest.mid(1)) c.trackIds << id.toULongLong();
        ChangeSet set;
        set.playlists << c;
        return apply(set, QStringLiteral("CLI playlist-create"));
    }
    if (command == u"playlist-delete") {
        PlaylistChange c;
        c.kind = PlaylistChange::Kind::Delete;
        c.playlistId = rest.value(0).toULongLong();
        ChangeSet set;
        set.playlists << c;
        return apply(set, QStringLiteral("CLI playlist-delete"));
    }
    if (command == u"voiceover" && (rest.value(0) == u"on" || rest.value(0) == u"off")) {
        ChangeSet set;
        set.voiceOver = rest.value(0) == u"on";
        return apply(set, QStringLiteral("CLI voiceover"));
    }
    if (command == u"backup") {
        bool ok = false;
        QString message;
        QObject::connect(&session, &DeviceSession::backupFinished, [&](bool o, const QString& m) {
            ok = o;
            message = m;
        });
        session.createBackup(QStringLiteral("CLI backup"));
        out << (ok ? "OK: " : "FAILED: ") << message << '\n';
        return ok ? 0 : 1;
    }
    if (command == u"artwork") {
        QImage image;
        QObject::connect(&session, &DeviceSession::artworkReady, [&](quint64, const QImage& i) { image = i; });
        session.requestArtwork(rest.value(0).toULongLong(), 300);
        if (image.isNull()) {
            out << "no artwork\n";
            return 1;
        }
        out << "artwork " << image.width() << 'x' << image.height() << (image.save(rest.value(1)) ? " saved\n" : " NOT saved\n");
        return 0;
    }
    out << "unknown command\n";
    return 2;
}
