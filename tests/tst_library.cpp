// Tests for the library on the computer: scanning folders, noticing changed
// and missing files, writing tag edits into files, playlists, and keeping the
// library across restarts. Everything happens in a temporary folder.

#include "FakeIpod.h"

#include "device/DeviceSession.h"
#include "device/SmartGpod.h"
#include "library/AlbumGroups.h"
#include "library/LibraryDatabase.h"
#include "library/LibraryImport.h"
#include "library/LibraryOrganizer.h"
#include "library/LibrarySession.h"
#include "library/PlaylistNames.h"
#include "library/SyncPlan.h"
#include "media/TagReader.h"
#include "media/Transcoder.h"

#include <itdb.h>
#include <taglib/commentsframe.h>
#include <taglib/fileref.h>
#include <taglib/id3v2tag.h>
#include <taglib/mp4file.h>
#include <taglib/mp4tag.h>
#include <taglib/mpegfile.h>
#include <taglib/tpropertymap.h>

#include <algorithm>
#include <cmath>
#include <limits>

#include <memory>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonObject>
#include <QMutex>
#include <QSemaphore>
#include <QSet>
#include <QThread>
#include <QtEndian>
#include <QTemporaryDir>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QScopeGuard>
#include <QUrl>
#include <QtTest>

using namespace mampod;

namespace {

// Runs a LibrarySession on the calling thread and collects its results.
class Library {
public:
    explicit Library(const QString& path) {
        QObject::connect(&session, &LibrarySession::opened, [this](const SnapshotPtr& s, const QStringList& f) {
            snapshot = s;
            folders = f;
        });
        QObject::connect(&session, &LibrarySession::updated, [this](const SnapshotPtr& s) { snapshot = s; });
        QObject::connect(&session, &LibrarySession::openFailed, [this](const QString& e) { error = e; });
        QObject::connect(&session, &LibrarySession::scanFinished,
                         [this](const LibraryScanResult& r, const SnapshotPtr& s, const QStringList& f) {
                             scan = r;
                             snapshot = s;
                             folders = f;
                         });
        QObject::connect(&session, &LibrarySession::changesApplied,
                         [this](const ChangeResult& r, const SnapshotPtr& s) {
                             result = r;
                             snapshot = s;
                         });
        QObject::connect(&session, &LibrarySession::artworkReady,
                         [this](quint64, const QImage& i) { artwork = i; });
        QObject::connect(&session, &LibrarySession::importFinished,
                         [this](const LibraryImportResult& r, const SnapshotPtr& s) {
                             imported = r;
                             snapshot = s;
                         });
        session.open(path);
    }

    LibraryScanResult addFolder(const QString& folder) {
        scan = {};
        session.addFolder(folder);
        return scan;
    }
    LibraryScanResult rescan() {
        scan = {};
        session.rescan();
        return scan;
    }
    ChangeResult apply(const ChangeSet& set) {
        result = {};
        session.applyChanges(set, QStringLiteral("test"));
        return result;
    }

    const Track* find(const QString& title) const {
        for (const Track& t : snapshot->tracks) {
            if (t.title == title) return &t;
        }
        return nullptr;
    }
    const Playlist* playlist(const QString& name) const {
        for (const Playlist& p : snapshot->playlists) {
            if (p.name == name) return &p;
        }
        return nullptr;
    }
    QStringList titles(const Playlist& p) const {
        QStringList result;
        for (int i : p.trackIndexes) result << snapshot->tracks[i].title;
        return result;
    }

    LibrarySession session;
    SnapshotPtr snapshot;
    QStringList folders;
    QString error;
    LibraryScanResult scan;
    LibraryImportResult imported;
    ChangeResult result;
    QImage artwork;
};

bool dropRecentColumns(QSqlQuery& query) {
    return query.exec(QStringLiteral("DROP TABLE sound_lookup_files")) &&
           query.exec(QStringLiteral("DROP TABLE sound_lookup_results")) &&
           query.exec(QStringLiteral("ALTER TABLE tracks DROP COLUMN volume_gain_db")) &&
           query.exec(QStringLiteral("ALTER TABLE tracks DROP COLUMN volume_tags_checked")) &&
           query.exec(QStringLiteral("ALTER TABLE tracks DROP COLUMN artwork_checked")) &&
           query.exec(QStringLiteral("ALTER TABLE device_tracks DROP COLUMN artwork_changed")) &&
           query.exec(QStringLiteral("ALTER TABLE devices DROP COLUMN convert_lossless_to_aac")) &&
           query.exec(QStringLiteral("ALTER TABLE devices DROP COLUMN lossless_aac_bitrate")) &&
           query.exec(QStringLiteral("ALTER TABLE device_tracks DROP COLUMN lossless_aac_bitrate"));
}

bool makeSong(const QString& path, const QString& codec, const QString& title, QString* error) {
    return test::makeAudio(path,
                           {QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                            QStringLiteral("sine=frequency=440:duration=1"), QStringLiteral("-c:a"), codec,
                            QStringLiteral("-metadata"), QStringLiteral("title=") + title, QStringLiteral("-metadata"),
                            QStringLiteral("artist=Library Band"), QStringLiteral("-metadata"),
                            QStringLiteral("album=Shelf")},
                           error);
}

bool writeFixture(const QString& path, const QByteArray& contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

QString fileUrl(const QString& path) {
    return QString::fromLatin1(QUrl::fromLocalFile(path).toEncoded()).toHtmlEscaped();
}

}  // namespace

class LibraryTest : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase();
    void ffmpegPathSkipsFolders();
    void organizerBuildsPaths();
    void organizerPlansCollisions();
    void organizerMovesFilesAndKeepsHistory();
    void organizerRunsAfterEnabledTagEdits();
    void scansAndNoticesChanges();
    void groupsSongsIntoAlbums();
    void editsAreWrittenIntoFiles();
    void failedAlbumEditsLeaveLibraryTagsUnchanged();
    void artworkEdits();
    void migratesAndChecksArtworkFromV6();
    void playlistsAndRemoval();
    void removesSelectedPlaylistEntries();
    void keptAcrossRestarts();
    void syncPlans();
    void playlistAdoptionRequiresOverlap();
    void ranksTrackAdoptionCandidates();
    void selectedSyncFallsBackForLimitedSmartPlaylists();
    void syncsSmartDateRules();
    void syncSettingsAndLinksAreStored();
    void migratesSyncSettingsFromV2();
    void migratesPlaylistProvenanceFromV3();
    void detectsDuplicateGroups();
    void keepsDifferentAlbumEditions_data();
    void keepsDifferentAlbumEditions();
    void picksDuplicateKeeper();
    void recognizesLowBitrateAlac();
    void removesExtraCopies();
    void excludesRemovedSongsFromScans();
    void migratesExcludedPathsFromV4();
    void uniquePlaylistNames();
    void importsITunesLibrary();
    void importsPlaylistFiles();
    void playlistPathTransformations();
    void importsServerPlaylistPaths();
    void cancelsImport();
    void readsVolumeTags_data();
    void readsVolumeTags();
    void convertsSoundCheck();
    void addsTaggedSoundCheck();
    void migratesVolumeGain_data();
    void migratesVolumeGain();
    void analyzesVolumeWithProcessingLimit_data();
    void analyzesVolumeWithProcessingLimit();
    void syncsVolumeInPlace();
    void syncsToAnIpod();
    void syncsMisnamedAudio();
    void syncReplacesLosslessCopiesInManualMode();
    void evaluatesSmartRules();
    void limitsSmartPlaylists();
    void migratesSmartPlaylistsFromV5();
    void changesSmartPlaylists();
    void syncsSmartPlaylists();
    void importsAndSyncsDeviceStats();
    void adoptedSongsBringTheirPlaysToTheLibrary();
    void songsAddedByHandAreKeptUpToDate();

private:
    QString dbPath() const { return m_tmp.filePath(QStringLiteral("data/library.sqlite")); }
    QString music() const { return m_tmp.filePath(QStringLiteral("Mÿ Music")); }

    QTemporaryDir m_tmp;
};

void LibraryTest::ffmpegPathSkipsFolders() {
    // A build folder holds a "ffmpeg" folder next to the app; it isn't the program.
    const QDir appDir(QCoreApplication::applicationDirPath());
    const QString folder = appDir.filePath(QStringLiteral("ffmpeg"));
    const bool made = !QFileInfo::exists(folder) && appDir.mkdir(QStringLiteral("ffmpeg"));
    const QByteArray configured = qgetenv("MAMPOD_FFMPEG");
    qunsetenv("MAMPOD_FFMPEG");
    const QString found = Transcoder::ffmpegPath();
    qputenv("MAMPOD_FFMPEG", configured);
    if (configured.isEmpty()) qunsetenv("MAMPOD_FFMPEG");
    if (made) appDir.rmdir(QStringLiteral("ffmpeg"));
    QVERIFY(found.isEmpty() || QFileInfo(found).isFile());
}

void LibraryTest::organizerBuildsPaths() {
    Track track;
    track.localPath = QStringLiteral("original.FLAC");
    QCOMPARE(LibraryOrganizer::relativePath(track), QStringLiteral("Unknown Artist/Unknown Album/Unknown Title.flac"));
    track.artist = QStringLiteral("Fallback");
    track.album = QStringLiteral("AUX.txt. ");
    track.title = QStringLiteral("A/B:C*D?E\\F\"G<H>I|J\x01. ");
    track.trackNumber = 3;
    QCOMPARE(LibraryOrganizer::relativePath(track), QStringLiteral("Fallback/_AUX.txt/03 A_B_C_D_E_F_G_H_I_J_.flac"));
    track.albumArtist = QStringLiteral("Album Artist");
    track.discNumber = 1;
    track.discCount = 2;
    QVERIFY(LibraryOrganizer::relativePath(track).startsWith(QStringLiteral("Album Artist/_AUX.txt/1-03 ")));
    track.compilation = true;
    track.title = QString(150, u'a');
    const QString relative = LibraryOrganizer::relativePath(track);
    QVERIFY(relative.startsWith(QStringLiteral("Various Artists/_AUX.txt/1-03 ")));
    QCOMPARE(QFileInfo(relative).fileName().size(), 72);
    QVERIFY(relative.endsWith(QStringLiteral(".flac")));
}

void LibraryTest::organizerPlansCollisions() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.path();
    QVERIFY(QDir(root).mkpath(QStringLiteral("Artist/Album")));
    const QString base = tmp.filePath(QStringLiteral("Artist/Album/01 Song.mp3"));
    QVERIFY(writeFixture(base, "existing"));
    Track track;
    track.id = 1;
    track.localPath = tmp.filePath(QStringLiteral("first.mp3"));
    track.artist = QStringLiteral("Artist");
    track.album = QStringLiteral("Album");
    track.title = QStringLiteral("Song");
    track.trackNumber = 1;
    QSet<QString> occupied;
    QCOMPARE(LibraryOrganizer::planMove(track, {root}, occupied).target,
             tmp.filePath(QStringLiteral("Artist/Album/01 Song (2).mp3")));
    track.localPath = tmp.filePath(QStringLiteral("second.mp3"));
    QCOMPARE(LibraryOrganizer::planMove(track, {root}, occupied).target,
             tmp.filePath(QStringLiteral("Artist/Album/01 Song (3).mp3")));
    track.localPath = base;
    QCOMPARE(LibraryOrganizer::planMove(track, {root}, occupied).id, quint64(0));
    QCOMPARE(LibraryOrganizer::planMove(track, {tmp.filePath(QStringLiteral("elsewhere"))}, occupied).id, quint64(0));

    const QString nested = tmp.filePath(QStringLiteral("Artist"));
    QCOMPARE(LibraryOrganizer::planMove(track, {root, nested}, occupied).root, nested);
}

void LibraryTest::organizerMovesFilesAndKeepsHistory() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("music"));
    QVERIFY(QDir(root).mkpath(QStringLiteral("old/empty")));
    QVERIFY(QDir(root).mkpath(QStringLiteral("Artist/Album")));
    QVERIFY(QDir(root).mkpath(QStringLiteral("sidecars")));
    const QString first = root + QStringLiteral("/old/empty/source.mp3");
    const QString caseSource = root + QStringLiteral("/Artist/Album/case.mp3");
    const QString sidecarSource = root + QStringLiteral("/sidecars/source.mp3");
    const QString sidecar = root + QStringLiteral("/sidecars/cover.jpg");
    const QString blocked = root + QStringLiteral("/blocked.mp3");
    const QString outside = tmp.filePath(QStringLiteral("outside.mp3"));
    for (const auto& path : {first, caseSource, sidecarSource, sidecar, blocked, outside})
        QVERIFY(writeFixture(path, "original"));

    const QString dbPath = tmp.filePath(QStringLiteral("library.sqlite"));
    LibraryDatabase db;
    QString error;
    QVERIFY2(db.open(dbPath, &error), qPrintable(error));
    QVERIFY(db.addFolder(root, &error));
    AudioTags tags;
    tags.artist = QStringLiteral("Artist");
    tags.album = QStringLiteral("Album");
    auto insert = [&](const QString& path, const QString& title) {
        tags.title = title;
        return db.insertTrack(path, QFileInfo(path).size(), QFileInfo(path).lastModified().toMSecsSinceEpoch(), tags);
    };
    const quint64 id = insert(first, QStringLiteral("Song"));
    const quint64 caseId = insert(caseSource, QStringLiteral("Case"));
    const quint64 sidecarId = insert(sidecarSource, QStringLiteral("Sidecar"));
    const quint64 blockedId = insert(blocked, QStringLiteral("Blocked"));
    const quint64 outsideId = insert(outside, QStringLiteral("Outside"));
    QVERIFY(id && caseId && sidecarId && blockedId && outsideId);
    const quint64 playlist = db.createPlaylist(QStringLiteral("Saved"));
    QVERIFY(db.addToPlaylist(playlist, {id}));
    bool changed = false;
    QVERIFY(db.mergeImportedStats(id, 4, 12, 2, 500, 0, changed));
    QVERIFY(changed);
    const QString key = QStringLiteral("TEST-IPOD");
    const qint64 modified = QFileInfo(first).lastModified().toMSecsSinceEpoch();
    QVERIFY(db.setSyncLinks(key, {{42, id, QFileInfo(first).size(), modified}}));
    QVERIFY(db.setSyncLinks(QStringLiteral("STALE"), {{43, id, 1, 2}}));

    Library library(dbPath);
    QList<LibraryMove> moves;
    QObject::connect(&library.session, &LibrarySession::organizationPreviewed,
                     [&](const QList<LibraryMove>& plan) { moves = plan; });
    QObject::connect(&library.session, &LibrarySession::libraryOrganized,
                     [&](const ChangeResult& result, const SnapshotPtr& snapshot) {
                         library.result = result;
                         library.snapshot = snapshot;
                     });
    library.session.previewOrganization();
    QCOMPARE(moves.size(), 4);
    QVERIFY(QFile::exists(first));
    const QString target = root + QStringLiteral("/Artist/Album/Song.mp3");
    const QString blocker = root + QStringLiteral("/Artist/Album/Blocked.mp3");
    QVERIFY(!QFile::exists(target));
    QVERIFY(writeFixture(blocker, "new collision after preview"));

    library.session.organizeLibrary(moves);
    QCOMPARE(library.result.warnings.size(), 1);
    QVERIFY(QFile::exists(blocked));
    QFile existing(blocker);
    QVERIFY(existing.open(QIODevice::ReadOnly));
    QCOMPARE(existing.readAll(), QByteArray("new collision after preview"));
    existing.close();
    QVERIFY(QFile::exists(outside));
    QCOMPARE(db.trackPath(outsideId), outside);
    QCOMPARE(db.trackPath(blockedId), blocked);
    QVERIFY(QFile::exists(target));
    QVERIFY(!QFile::exists(first));
    QVERIFY(!QFileInfo::exists(root + QStringLiteral("/old")));
    QVERIFY(QFileInfo(root).isDir());
    QVERIFY(QFile::exists(sidecar));
    QCOMPARE(db.trackPath(sidecarId), root + QStringLiteral("/Artist/Album/Sidecar.mp3"));
    QCOMPARE(db.trackPath(caseId), root + QStringLiteral("/Artist/Album/Case.mp3"));
    QVERIFY(QDir(root + QStringLiteral("/Artist/Album")).entryList(QDir::Files).contains(QStringLiteral("Case.mp3")));
    const Track* song = library.find(QStringLiteral("Song"));
    QVERIFY(song);
    QCOMPARE(song->id, id);
    QCOMPARE(song->rating, 4);
    QCOMPARE(song->playCount, 12);
    QCOMPARE(song->skipCount, 2);
    QVERIFY(library.playlist(QStringLiteral("Saved")));
    QCOMPARE(library.titles(*library.playlist(QStringLiteral("Saved"))), QStringList{QStringLiteral("Song")});
    const auto links = db.syncLinks(key);
    QCOMPARE(links.size(), 1);
    QCOMPARE(links.front().libraryTrackId, id);
    QCOMPARE(links.front().sourceSize, song->sizeBytes);
    QCOMPARE(links.front().sourceModifiedMs, song->sourceModifiedMs);
    const auto stale = db.syncLinks(QStringLiteral("STALE"));
    QCOMPARE(stale.size(), 1);
    QCOMPARE(stale.front().sourceModifiedMs, qint64(2));

    QFile::remove(blocker);
    library.session.previewOrganization();
    QCOMPARE(moves.size(), 1);
    library.session.organizeLibrary(moves);
    QVERIFY(library.result.ok);
    library.session.previewOrganization();
    QVERIFY(moves.isEmpty());

    const QString emptyRoot = tmp.filePath(QStringLiteral("empty-library"));
    QVERIFY(QDir(emptyRoot).mkpath(QStringLiteral("old/subfolder")));
    LibraryOrganizer::removeEmptyParents(emptyRoot, emptyRoot + QStringLiteral("/old/subfolder/moved.mp3"));
    QVERIFY(QFileInfo(emptyRoot).isDir());
    QVERIFY(!QFileInfo::exists(emptyRoot + QStringLiteral("/old")));
}

void LibraryTest::organizerRunsAfterEnabledTagEdits() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QVERIFY(QDir(tmp.path()).mkpath(QStringLiteral("music")));
    const QString root = tmp.filePath(QStringLiteral("music"));
    const QString path = root + QStringLiteral("/original.mp3");
    QString error;
    QVERIFY2(makeSong(path, QStringLiteral("libmp3lame"), QStringLiteral("Original"), &error), qPrintable(error));
    Library library(tmp.filePath(QStringLiteral("library.sqlite")));
    QVERIFY(library.addFolder(root).ok);
    QVERIFY(library.find(QStringLiteral("Original")));
    const quint64 id = library.find(QStringLiteral("Original"))->id;

    ChangeSet changes;
    TrackEdit edit;
    edit.trackIds = {id};
    edit.fields.insert(TrackField::Title, QStringLiteral("Edited"));
    changes.edits << edit;
    QVERIFY(library.apply(changes).ok);
    QVERIFY(QFile::exists(path));
    QCOMPARE(QDir::fromNativeSeparators(library.find(QStringLiteral("Edited"))->localPath), path);
    changes.edits[0].fields[TrackField::Rating] = 3;
    changes.edits[0].fields.remove(TrackField::Title);
    library.session.applyChanges(changes, QStringLiteral("rating"), true);
    QVERIFY(library.result.ok);
    QVERIFY(QFile::exists(path));

    changes.edits[0].fields[TrackField::Title] = QStringLiteral("Organized");
    library.session.applyChanges(changes, QStringLiteral("edit and organize"), true);
    QVERIFY(library.result.ok);
    QVERIFY2(library.result.warnings.isEmpty(), qPrintable(library.result.warnings.join(u'\n')));
    QVERIFY(!QFile::exists(path));
    const QString target = root + QStringLiteral("/Library Band/Shelf/Organized.mp3");
    QVERIFY(QFile::exists(target));
    QVERIFY(library.find(QStringLiteral("Organized")));
    QCOMPARE(QDir::fromNativeSeparators(library.find(QStringLiteral("Organized"))->localPath), target);
    QCOMPARE(library.find(QStringLiteral("Organized"))->id, id);
    const auto scan = library.rescan();
    QVERIFY(scan.ok);
    QCOMPARE(scan.added, 0);
    QCOMPARE(scan.updated, 0);
}

void LibraryTest::initTestCase() {
    QVERIFY(m_tmp.isValid());
    if (test::ffmpeg().isEmpty()) {
        QVERIFY2(qEnvironmentVariableIsEmpty("MAMPOD_REQUIRE_FFMPEG"), "ffmpeg is required but was not found");
        QSKIP("ffmpeg is needed to make test songs");
    }
    QString error;
    const struct {
        const char* file;
        const char* codec;
        const char* title;
    } songs[] = {
        {"Ålbum/01 One.mp3", "libmp3lame", "One"},
        {"Ålbum/02 Two.flac", "flac", "Two"},
        {"Other/03 Three.m4a", "aac", "Three"},
        {"Other/Deeper/04 Four.ogg", "libvorbis", "Four"},
    };
    for (const auto& s : songs) {
        QVERIFY2(makeSong(music() + u'/' + QString::fromUtf8(s.file), QString::fromLatin1(s.codec),
                          QString::fromLatin1(s.title), &error),
                 qPrintable(error));
    }
    QFile notes(music() + QStringLiteral("/Ålbum/notes.txt"));
    QVERIFY(notes.open(QIODevice::WriteOnly));
}

void LibraryTest::scansAndNoticesChanges() {
    Library lib(dbPath());
    QVERIFY2(lib.error.isEmpty(), qPrintable(lib.error));
    QVERIFY(lib.snapshot && lib.snapshot->device.isLibrary);
    QCOMPARE(lib.snapshot->tracks.size(), 0);

    LibraryScanResult r = lib.addFolder(music());
    QVERIFY2(r.ok, qPrintable(r.message));
    QCOMPARE(r.added, 4);
    QVERIFY2(r.warnings.isEmpty(), qPrintable(r.warnings.join(u'\n')));
    QCOMPARE(lib.folders, QStringList{QDir::toNativeSeparators(music())});
    QCOMPARE(lib.snapshot->tracks.size(), 4);
    QCOMPARE(lib.snapshot->playlists.first().kind, Playlist::Kind::Master);
    QCOMPARE(lib.snapshot->playlists.first().trackIndexes.size(), 4);

    const Track* one = lib.find(QStringLiteral("One"));
    QVERIFY(one);
    QCOMPARE(one->artist, QStringLiteral("Library Band"));
    QCOMPARE(one->fileType, QStringLiteral("MPEG audio file"));
    QVERIFY(one->lengthMs > 500);
    QVERIFY(QFileInfo::exists(one->filePath(QString())));
    QCOMPARE(lib.find(QStringLiteral("Two"))->fileType, QStringLiteral("FLAC audio file"));

    // Nothing changed: nothing is read again.
    r = lib.rescan();
    QVERIFY(r.ok);
    QCOMPARE(r.added + r.updated + r.missing + r.found, 0);
    QCOMPARE(r.message, QStringLiteral("The library is up to date"));

    // A changed file is read again; a new one is added.
    const QString threePath = music() + QStringLiteral("/Other/03 Three.m4a");
    QFile three(threePath);
    QVERIFY(three.open(QIODevice::ReadWrite));
    QVERIFY(three.setFileTime(QDateTime::currentDateTime().addSecs(-3600), QFileDevice::FileModificationTime));
    three.close();
    QString error;
    QVERIFY2(makeSong(music() + QStringLiteral("/Other/05 Five.mp3"), QStringLiteral("libmp3lame"),
                      QStringLiteral("Five"), &error),
             qPrintable(error));
    r = lib.rescan();
    QCOMPARE(r.updated, 1);
    QCOMPARE(r.added, 1);
    QCOMPARE(lib.snapshot->tracks.size(), 5);

    // A missing file is kept and marked, and found again when it's back.
    const QString fourPath = music() + QStringLiteral("/Other/Deeper/04 Four.ogg");
    const QString aside = m_tmp.filePath(QStringLiteral("aside.ogg"));
    QVERIFY(QFile::rename(fourPath, aside));
    r = lib.rescan();
    QCOMPARE(r.missing, 1);
    QCOMPARE(lib.snapshot->tracks.size(), 5);
    QVERIFY(lib.find(QStringLiteral("Four"))->missing);
    QVERIFY(QFile::rename(aside, fourPath));
    r = lib.rescan();
    QCOMPARE(r.found, 1);
    QCOMPARE(r.missing, 0);
    QVERIFY(!lib.find(QStringLiteral("Four"))->missing);
}

void LibraryTest::editsAreWrittenIntoFiles() {
    Library lib(dbPath());
    QVERIFY(lib.snapshot);
    QList<quint64> ids;
    for (const char* title : {"One", "Two", "Three", "Four"}) {
        const Track* t = lib.find(QString::fromLatin1(title));
        QVERIFY(t);
        ids << t->id;
    }

    TrackEdit edit;
    edit.trackIds = ids;
    edit.fields = {
        {TrackField::Artist, QStringLiteral("Ëdited Artist")},
        {TrackField::Album, QStringLiteral("New Album")},
        {TrackField::Genre, QStringLiteral("Jazz")},
        {TrackField::Year, 1999},
        {TrackField::TrackNumber, 3},
        {TrackField::TrackCount, 12},
        {TrackField::DiscNumber, 1},
        {TrackField::DiscCount, 2},
        {TrackField::Compilation, true},
        {TrackField::Rating, 4},
    };
    ChangeSet set;
    set.edits << edit;
    const ChangeResult r = lib.apply(set);
    QVERIFY2(r.ok, qPrintable(r.message));
    QVERIFY2(r.warnings.isEmpty(), qPrintable(r.warnings.join(u'\n')));

    for (quint64 id : ids) {
        const Track& t = lib.snapshot->tracks[lib.snapshot->indexOf(id)];
        QCOMPARE(t.artist, QStringLiteral("Ëdited Artist"));
        QCOMPARE(t.rating, 4);
        AudioTags tags;
        QVERIFY(TagReader::read(t.filePath(QString()), &tags));
        const QString name = QFileInfo(t.localPath).fileName();
        QVERIFY2(tags.artist == QStringLiteral("Ëdited Artist"), qPrintable(name));
        QVERIFY2(tags.album == QStringLiteral("New Album"), qPrintable(name));
        QVERIFY2(tags.genre == QStringLiteral("Jazz"), qPrintable(name));
        QVERIFY2(tags.year == 1999, qPrintable(name));
        QVERIFY2(tags.trackNumber == 3 && tags.trackCount == 12, qPrintable(name));
        QVERIFY2(tags.discNumber == 1 && tags.discCount == 2, qPrintable(name));
        QVERIFY2(tags.compilation, qPrintable(name));
        QVERIFY2(tags.title == t.title, qPrintable(name));  // untouched
    }

    // Clearing a field removes it from the file.
    TrackEdit clear;
    clear.trackIds = {ids.first()};
    clear.fields = {{TrackField::Genre, QString()}, {TrackField::Compilation, false}};
    set = {};
    set.edits << clear;
    QVERIFY(lib.apply(set).ok);
    AudioTags tags;
    QVERIFY(TagReader::read(lib.snapshot->tracks[lib.snapshot->indexOf(ids.first())].localPath, &tags));
    QVERIFY(tags.genre.isEmpty());
    QVERIFY(!tags.compilation);

    // The library remembered the edited files: a scan doesn't read them again.
    const LibraryScanResult scan = lib.rescan();
    QCOMPARE(scan.updated, 0);
    QCOMPARE(lib.find(QStringLiteral("One"))->artist, QStringLiteral("Ëdited Artist"));
}

void LibraryTest::failedAlbumEditsLeaveLibraryTagsUnchanged() {
    Library lib(dbPath());
    const Track readOnly = *lib.find(QStringLiteral("One"));
    const Track missing = *lib.find(QStringLiteral("Two"));
    const auto permissions = QFile::permissions(readOnly.localPath);
    const auto writePermissions = QFile::WriteOwner | QFile::WriteUser | QFile::WriteGroup | QFile::WriteOther;
    QVERIFY(QFile::setPermissions(readOnly.localPath, permissions & ~writePermissions));
    const auto restorePermissions = qScopeGuard([&] { QFile::setPermissions(readOnly.localPath, permissions); });
    // Root (as in the Linux CI container) can write read-only files; test only the missing file then.
    const bool readOnlyHolds = !QFile(readOnly.localPath).open(QIODevice::WriteOnly | QIODevice::Append);
    QList<Track> failing{missing};
    if (readOnlyHolds) failing.prepend(readOnly);
    const QString moved = missing.localPath + QStringLiteral(".moved");
    QVERIFY(QFile::rename(missing.localPath, moved));
    const auto restoreFile = qScopeGuard([&] { QFile::rename(moved, missing.localPath); });

    const QString cover = m_tmp.filePath(QStringLiteral("failed-edits-cover.png"));
    QImage image(200, 200, QImage::Format_RGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(cover));

    TrackEdit edit;
    for (const Track& t : failing) edit.trackIds << t.id;
    edit.fields.insert(TrackField::Year, 1888);
    edit.artworkFile = cover;
    ChangeSet set;
    set.edits << edit;
    const auto result = lib.apply(set);
    QVERIFY(result.ok);
    QCOMPARE(result.warnings.size(), failing.size());
    QVERIFY(result.warnings.join(u'\n').contains(QStringLiteral("file is missing")));
    for (const Track& original : failing) {
        const Track& saved = lib.snapshot->tracks[lib.snapshot->indexOf(original.id)];
        QCOMPARE(saved.year, original.year);
        QCOMPARE(saved.hasArtwork, original.hasArtwork);
    }
}

void LibraryTest::artworkEdits() {
    Library lib(dbPath());
    const QString png = m_tmp.filePath(QStringLiteral("cover.png"));
    QFile f(png);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(test::pngData(Qt::red, 200));
    f.close();

    QList<quint64> ids{lib.find(QStringLiteral("One"))->id, lib.find(QStringLiteral("Two"))->id,
                       lib.find(QStringLiteral("Three"))->id};
    TrackEdit edit;
    edit.trackIds = ids;
    edit.artworkFile = png;
    ChangeSet set;
    set.edits << edit;
    ChangeResult r = lib.apply(set);
    QVERIFY2(r.ok && r.warnings.isEmpty(), qPrintable(r.message + u'\n' + r.warnings.join(u'\n')));
    for (quint64 id : ids) {
        QVERIFY(lib.snapshot->tracks[lib.snapshot->indexOf(id)].hasArtwork);
        lib.artwork = {};
        lib.session.requestArtwork(id, 100);
        QVERIFY(!lib.artwork.isNull());
        QCOMPARE(lib.artwork.width(), 100);
        QCOMPARE(lib.artwork.pixelColor(50, 50), QColor(Qt::red));
    }

    edit.artworkFile.clear();
    edit.removeArtwork = true;
    set = {};
    set.edits << edit;
    r = lib.apply(set);
    QVERIFY(r.ok);
    for (quint64 id : ids) {
        QVERIFY(!lib.snapshot->tracks[lib.snapshot->indexOf(id)].hasArtwork);
        AudioTags tags;
        QVERIFY(TagReader::read(lib.snapshot->tracks[lib.snapshot->indexOf(id)].localPath, &tags));
        QVERIFY(tags.artwork.isEmpty());
    }
}

void LibraryTest::migratesAndChecksArtworkFromV6() {
    const QString path = dbPath();
    const QString key = QStringLiteral("Artwork Test");
    quint64 id = 0;
    const QString cover = m_tmp.filePath(QStringLiteral("backfill-cover.png"));
    QFile image(cover);
    QVERIFY(image.open(QIODevice::WriteOnly));
    QVERIFY(image.write(test::pngData(Qt::blue, 200)) > 0);
    image.close();

    {
        Library lib(path);
        QVERIFY2(lib.snapshot, qPrintable(lib.error));
        const Track* track = lib.find(QStringLiteral("One"));
        QVERIFY(track);
        QVERIFY(track->artworkChecked);
        id = track->id;
        ChangeSet changes;
        changes.edits.append({{id}, {}, cover, false});
        QVERIFY(lib.apply(changes).ok);
    }

    const SyncLink oldLink{42, id, 100, 5};
    {
        LibraryDatabase db;
        QString error;
        QVERIFY2(db.open(path, &error), qPrintable(error));
        QVERIFY(db.setSyncLinks(key, {oldLink}));
    }
    const QString connection = QStringLiteral("v6-artwork-migration");
    const auto cleanup = qScopeGuard([&] { QSqlDatabase::removeDatabase(connection); });
    {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(path);
        QVERIFY(db.open());
        QSqlQuery q(db);
        QVERIFY(dropRecentColumns(q));
        QVERIFY(q.exec(QStringLiteral("UPDATE tracks SET has_artwork = 0")));
        QVERIFY(q.exec(QStringLiteral("PRAGMA user_version=6")));
    }

    {
        LibraryDatabase db;
        QString error;
        QVERIFY2(db.open(path, &error), qPrintable(error));
        QCOMPARE(db.syncLinks(key), QList<SyncLink>{oldLink});
        for (const Track& track : db.snapshot().tracks) {
            QVERIFY(!track.artworkChecked);
            QVERIFY(!track.hasArtwork);
        }
    }

    Library lib(path);
    QVERIFY2(lib.snapshot, qPrintable(lib.error));
    QSignalSpy checked(&lib.session, &LibrarySession::artworkChecked);
    lib.session.checkArtwork();
    QCOMPARE(checked.size(), 1);
    QCOMPARE(checked.front().at(0).toInt(), lib.snapshot->tracks.size());
    const auto snapshot = checked.front().at(1).value<SnapshotPtr>();
    QVERIFY(snapshot);
    for (const Track& track : snapshot->tracks) {
        QVERIFY(track.artworkChecked);
        QCOMPARE(track.hasArtwork, track.id == id);
    }

    lib.session.checkArtwork();
    QCOMPARE(checked.size(), 2);
    QCOMPARE(checked.back().at(0).toInt(), 0);
}

void LibraryTest::playlistsAndRemoval() {
    Library lib(dbPath());
    const quint64 one = lib.find(QStringLiteral("One"))->id;
    const quint64 two = lib.find(QStringLiteral("Two"))->id;
    const quint64 three = lib.find(QStringLiteral("Three"))->id;

    ChangeSet set;
    PlaylistChange create;
    create.kind = PlaylistChange::Kind::Create;
    create.name = QStringLiteral("Road Trip");
    create.trackIds = {two, one};
    set.playlists << create;
    QVERIFY(lib.apply(set).ok);
    const Playlist* trip = lib.playlist(QStringLiteral("Road Trip"));
    QVERIFY(trip && trip->isEditable());
    QCOMPARE(lib.titles(*trip), (QStringList{QStringLiteral("Two"), QStringLiteral("One")}));
    const quint64 tripId = trip->id;

    // Songs from outside the library folders, added straight to the playlist.
    const QString loose = m_tmp.filePath(QStringLiteral("Loose/Six.mp3"));
    QString error;
    QVERIFY2(makeSong(loose, QStringLiteral("libmp3lame"), QStringLiteral("Six"), &error), qPrintable(error));
    set = {};
    set.addFiles = {loose, music() + QStringLiteral("/Other/03 Three.m4a")};  // Three is already in
    set.addToPlaylist = tripId;
    ChangeResult r = lib.apply(set);
    QVERIFY2(r.ok, qPrintable(r.message));
    QCOMPARE(r.message, QStringLiteral("1 song added to the library"));
    QCOMPARE(lib.titles(*lib.playlist(QStringLiteral("Road Trip"))),
             (QStringList{QStringLiteral("Two"), QStringLiteral("One"), QStringLiteral("Six"),
                          QStringLiteral("Three")}));

    set = {};
    PlaylistChange remove;
    remove.kind = PlaylistChange::Kind::RemoveTracks;
    remove.playlistId = tripId;
    remove.trackIds = {one};
    PlaylistChange rename;
    rename.kind = PlaylistChange::Kind::Rename;
    rename.playlistId = tripId;
    rename.name = QStringLiteral("Long Trip");
    set.playlists << remove << rename;
    QVERIFY(lib.apply(set).ok);
    QVERIFY(!lib.playlist(QStringLiteral("Road Trip")));
    QCOMPARE(lib.titles(*lib.playlist(QStringLiteral("Long Trip"))).size(), 3);

    // Removing a song from the library keeps the file and leaves playlists.
    const QString threeFile = lib.find(QStringLiteral("Three"))->localPath;
    set = {};
    set.deleteTracks = {three};
    r = lib.apply(set);
    QCOMPARE(r.message, QStringLiteral("1 song removed from the library"));
    QVERIFY(!lib.find(QStringLiteral("Three")));
    QVERIFY(QFileInfo::exists(threeFile));
    QCOMPARE(lib.titles(*lib.playlist(QStringLiteral("Long Trip"))),
             (QStringList{QStringLiteral("Two"), QStringLiteral("Six")}));

    // The file remains in a watched folder, but scans respect the removal.
    QCOMPARE(lib.rescan().added, 0);
    QVERIFY(!lib.find(QStringLiteral("Three")));

    // The loose song is checked too when it goes missing.
    QVERIFY(QFile::remove(loose));
    QCOMPARE(lib.rescan().missing, 1);
    QVERIFY(lib.find(QStringLiteral("Six"))->missing);

    set = {};
    PlaylistChange del;
    del.kind = PlaylistChange::Kind::Delete;
    del.playlistId = tripId;
    set.playlists << del;
    QVERIFY(lib.apply(set).ok);
    QVERIFY(!lib.playlist(QStringLiteral("Long Trip")));
}

void LibraryTest::removesSelectedPlaylistEntries() {
    const QString path = m_tmp.filePath(QStringLiteral("playlist-entries/library.sqlite"));
    quint64 one, two, three;
    {
        LibraryDatabase db;
        QString error;
        QVERIFY2(db.open(path, &error), qPrintable(error));
        const auto insert = [&](const QString& title) {
            AudioTags tags;
            tags.title = title;
            return db.insertTrack(m_tmp.filePath(title + QStringLiteral(".mp3")), 0, 0, tags);
        };
        one = insert(QStringLiteral("One"));
        two = insert(QStringLiteral("Two"));
        three = insert(QStringLiteral("Three"));
        QVERIFY(one && two && three);
    }
    Library lib(path);
    const QString name = QStringLiteral("Repeated Songs");
    ChangeSet set;
    set.playlists = {{PlaylistChange::Kind::Create, 0, name, {one, two, one, three, one}}};
    QVERIFY(lib.apply(set).ok);
    const Playlist* playlist = lib.playlist(name);
    QVERIFY(playlist);

    PlaylistChange remove;
    remove.kind = PlaylistChange::Kind::RemoveTracks;
    remove.playlistId = playlist->id;
    remove.trackPositions = {2};
    set.playlists = {remove};
    QVERIFY(lib.apply(set).ok);
    QCOMPARE(lib.titles(*lib.playlist(name)), (QStringList{"One", "Two", "Three", "One"}));

    // Appending and removing multiple entries still works across the gap left by the first removal.
    set.playlists = {{PlaylistChange::Kind::AddTracks, remove.playlistId, {}, {two}}};
    QVERIFY(lib.apply(set).ok);
    remove.trackPositions = {0, 3};
    set.playlists = {remove};
    QVERIFY(lib.apply(set).ok);
    QCOMPARE(lib.titles(*lib.playlist(name)), (QStringList{"Two", "Three", "Two"}));
    QVERIFY(lib.find(QStringLiteral("One")));
}

void LibraryTest::keptAcrossRestarts() {
    int count = 0;
    {
        Library lib(dbPath());
        count = static_cast<int>(lib.snapshot->tracks.size());
        QVERIFY(count >= 5);
    }
    Library lib(dbPath());
    QCOMPARE(lib.snapshot->tracks.size(), count);
    QCOMPARE(lib.folders.size(), 1);
    QCOMPARE(lib.find(QStringLiteral("One"))->rating, 4);

    // Opening a library with songs keeps a daily copy.
    const QDir backups(QFileInfo(dbPath()).absolutePath() + QStringLiteral("/library-backups"));
    QCOMPARE(backups.entryList({QStringLiteral("library-*.sqlite")}, QDir::Files).size(), 1);

    // Removing the folder removes its songs, not the files.
    const QString onePath = lib.find(QStringLiteral("One"))->localPath;
    LibraryScanResult r;
    lib.scan = {};
    lib.session.removeFolder(music());
    r = lib.scan;
    QVERIFY2(r.ok, qPrintable(r.message));
    QVERIFY(lib.folders.isEmpty());
    QVERIFY(!lib.find(QStringLiteral("One")));
    QVERIFY(lib.find(QStringLiteral("Six")));  // outside the folder: stays
    QVERIFY(QFileInfo::exists(onePath));
}

namespace {

Track song(quint64 id, const QString& artist, const QString& title, qint64 lengthMs, qint64 size,
           const QString& path = {}) {
    Track t;
    t.id = id;
    t.artist = artist;
    t.title = title;
    t.lengthMs = lengthMs;
    t.sizeBytes = size;
    t.localPath = path;
    t.sourceModifiedMs = 1000;
    return t;
}

QList<quint64> ids(const QList<SyncLink>& adoptions) {
    QList<quint64> result;
    for (const auto& a : adoptions) result << a.libraryTrackId << a.ipodTrackId;
    return result;
}

}  // namespace

void LibraryTest::playlistAdoptionRequiresOverlap() {
    using Kind = Playlist::Kind;
    using Change = SyncPlaylistChange::Kind;
    IpodSnapshot library, ipod;
    library.tracks.resize(2);
    ipod.tracks.resize(2);
    library.tracks[0].id = 1;
    library.tracks[1].id = 2;
    ipod.tracks[0].id = 11;
    ipod.tracks[1].id = 12;
    const QList<SyncLink> links{{11, 1}, {12, 2}};
    const QString name = QStringLiteral("Road trip");
    library.playlists = {{3, name, Kind::Normal, {0}, {}}};
    ipod.playlists = {{13, name, Kind::Normal, {1}, {}}};
    SyncSettings settings;
    settings.mode = SyncMode::Everything;
    auto plan = [&] { return buildSyncPlan(library, ipod, settings, links, {}, {}, true); };

    auto changes = plan().playlists;
    QCOMPARE(changes.size(), 1);
    QCOMPARE(changes.front().kind, Change::Create);
    QCOMPARE(changes.front().link.ipodPlaylistId, 0u);

    ipod.playlists[0].trackIndexes = {1, 0};
    changes = plan().playlists;
    QCOMPARE(changes.front().kind, Change::Adopt);
    QCOMPARE(changes.front().link.ipodPlaylistId, 13u);

    ipod.playlists[0].kind = Kind::Smart;
    QCOMPARE(plan().playlists.front().kind, Change::Create);
    library.playlists[0].kind = Kind::Smart;
    QCOMPARE(plan().playlists.front().kind, Change::Adopt);

    library.playlists[0].trackIndexes.clear();
    ipod.playlists[0].trackIndexes.clear();
    QCOMPARE(plan().playlists.front().kind, Change::Adopt);
}

void LibraryTest::ranksTrackAdoptionCandidates() {
    IpodSnapshot library, ipod;
    Track track;
    track.id = 1;
    track.title = QStringLiteral("Title");
    track.artist = QStringLiteral("Artist");
    track.album = QStringLiteral("Album");
    track.lengthMs = 120000;
    track.discNumber = 2;
    track.trackNumber = 3;
    library.tracks = {track};
    ipod.tracks = {track, track, track, track};
    for (int i = 0; i < ipod.tracks.size(); ++i) ipod.tracks[i].id = 11 + i;
    ipod.tracks[0].album = QStringLiteral("Other album");
    ipod.tracks[1].discNumber = 1;
    ipod.tracks[2].trackNumber = 2;
    SyncSettings settings;
    settings.mode = SyncMode::Everything;
    auto plan = [&] { return buildSyncPlan(library, ipod, settings, {}, {}); };

    QCOMPARE(ids(plan().adopt), QList<quint64>({1, 14}));

    ipod.tracks.remove(1, 2);
    ipod.tracks[0].missing = true;
    track.id = 2;
    library.tracks.append(track);
    QCOMPARE(ids(plan().adopt), QList<quint64>({1, 14}));
    QCOMPARE(plan().add, QList<quint64>{2});

    library.tracks.removeLast();
    ipod.tracks[0].missing = false;
    library.tracks[0].album.clear();
    library.tracks[0].discNumber = library.tracks[0].trackNumber = 0;
    QVERIFY(plan().adopt.isEmpty());
    QCOMPARE(plan().add, QList<quint64>{1});
}

void LibraryTest::selectedSyncFallsBackForLimitedSmartPlaylists() {
    IpodSnapshot library;
    Track track;
    track.id = 1;
    library.tracks = {track};
    SmartRules rules;
    rules.limit = true;
    rules.limitValue = 1;
    rules.limitSort = SmartLimitSort::Random;
    rules.rules = {{SmartField::Rating, SmartOp::GreaterThan, {}, 1}};
    library.playlists = {{2, QStringLiteral("Smart"), Playlist::Kind::Smart, {0}, rules}};
    SyncSettings settings;
    settings.mode = SyncMode::Selected;
    settings.playlists = {2};
    auto change = [&] { return buildSyncPlan(library, {}, settings, {}, {}).playlists.front(); };

    QVERIFY(!change().rules);
    QCOMPARE(change().smartFallbackReason, QStringLiteral("A random selection would differ on the iPod"));
    QCOMPARE(change().libraryTrackIds, QList<quint64>{1});
    library.playlists[0].rules->limitSort = SmartLimitSort::HighestRating;
    QVERIFY(!change().rules);
    QVERIFY(!change().smartFallbackReason.isEmpty());

    settings.mode = SyncMode::Everything;
    QVERIFY(change().rules);
    // Songs that stay on the iPod but aren't from the library would be
    // candidates for the limit there too.
    IpodSnapshot ipod;
    Track other;
    other.id = 50;
    other.title = QStringLiteral("Not from the library");
    ipod.tracks = {other};
    QVERIFY(!buildSyncPlan(library, ipod, settings, {}, {}).playlists.front().rules);
    settings.mode = SyncMode::Selected;
    library.playlists[0].rules->limit = false;
    QVERIFY(change().rules && change().rules->liveUpdate);
}

void LibraryTest::syncsSmartDateRules() {
    const QDate day(2025, 3, 9);
    const auto nextDay = day.addDays(1).startOfDay();
    const QDateTime now(QDate(2025, 3, 31), QTime(12, 0));
    IpodSnapshot library;
    library.tracks.resize(3);
    library.tracks[0].added = day.startOfDay();
    library.tracks[1].added = nextDay.addSecs(-1);
    library.tracks[2].added = nextDay;
    SmartRules rules;
    rules.rules = {{SmartField::DateAdded, SmartOp::Is, {}, day.startOfDay().toMSecsSinceEpoch()}};
    library.playlists = {{1, QStringLiteral("Added on this day"), Playlist::Kind::Smart, {0, 1}, rules}};
    SyncSettings settings;
    settings.mode = SyncMode::Everything;
    const auto plan = buildSyncPlan(library, {}, settings, {}, {});
    QVERIFY(plan.playlists.front().rules);
    const SmartRules& deviceRules = *plan.playlists.front().rules;
    QCOMPARE(deviceRules.rules.front().op, SmartOp::InRange);
    QCOMPARE(evaluateSmartRules(deviceRules, library, now), (QVector<int>{0, 1}));
    QCOMPARE(evaluateSmartRules(deviceRules, library, now), evaluateSmartRules(rules, library, now));

    const std::unique_ptr<Itdb_Playlist, decltype(&itdb_playlist_free)> native(
        itdb_playlist_new("Date rule", TRUE), itdb_playlist_free);
    QVERIFY(writeSmartPlaylist(*native, deviceRules));
    QVERIFY(native->splrules.rules);
    auto* nativeRule = static_cast<Itdb_SPLRule*>(native->splrules.rules->data);
    QCOMPARE(nativeRule->action, quint32(ITDB_SPLACTION_IS_IN_THE_RANGE));
    const std::unique_ptr<Itdb_iTunesDB, decltype(&itdb_free)> db(itdb_new(), itdb_free);
    Itdb_Track track{};
    track.itdb = db.get();
    for (int i = 0; i < library.tracks.size(); ++i) {
        track.time_added = library.tracks[i].added.toSecsSinceEpoch();
        QCOMPARE(bool(itdb_splr_eval(nativeRule, &track)), i < 2);
    }

    library.tracks[0].added = now.addSecs(-ITDB_SPLACTION_LAST_MONTHS_VALUE - 1);
    library.tracks[1].added = now.addSecs(-ITDB_SPLACTION_LAST_MONTHS_VALUE);
    library.tracks[2].added = now.addSecs(-ITDB_SPLACTION_LAST_MONTHS_VALUE + 1);
    rules.rules = {{SmartField::DateAdded, SmartOp::InTheLast, {}, 1, 0, SmartUnit::Months}};
    QCOMPARE(evaluateSmartRules(rules, library, now), QVector<int>{2});
    rules.rules[0].op = SmartOp::NotInTheLast;
    QCOMPARE(evaluateSmartRules(rules, library, now), (QVector<int>{0, 1}));
}

void LibraryTest::syncPlans() {
    IpodSnapshot library;
    library.tracks << song(1, QStringLiteral("X"), QStringLiteral("A"), 200000, 5000000, QStringLiteral("C:/m/a.mp3"))
                   << song(2, QStringLiteral("X"), QStringLiteral("B"), 180000, 30000000, QStringLiteral("C:/m/b.flac"))
                   << song(3, QStringLiteral("Y"), QStringLiteral("C"), 150000, 4000000, QStringLiteral("C:/m/c.mp3"))
                   << song(4, QStringLiteral("Z"), QStringLiteral("D"), 240000, 6000000, QStringLiteral("C:/m/d.mp3"));
    library.tracks[2].missing = true;
    library.tracks[3].genre = QStringLiteral("Jazz");
    Playlist favourites;
    favourites.id = 7;
    favourites.name = QStringLiteral("Favourites");
    favourites.trackIndexes = {0};
    library.playlists << favourites;

    IpodSnapshot ipod;
    ipod.device.freeBytes = 100000000;
    ipod.tracks << song(10, QStringLiteral("x"), QStringLiteral("A"), 200000, 5000000)    // linked to 1, artist differs
                << song(11, QStringLiteral("X"), QStringLiteral("B"), 181000, 25000000)   // unlinked copy of 2
                << song(12, QStringLiteral("W"), QStringLiteral("Gone"), 100000, 3000000) // from the library, removed since
                << song(13, QStringLiteral("V"), QStringLiteral("Mine"), 90000, 2000000); // not from the library
    QList<SyncLink> links = {{10, 1, 5000000, 1000}, {12, 0, 3000000, 1000}, {99, 4, 1, 1}};  // 99: no longer on the iPod

    AddOptions options;
    SyncSettings settings;
    settings.mode = SyncMode::Everything;
    SyncPlan plan = buildSyncPlan(library, ipod, settings, links, options);
    QCOMPARE(plan.add, QList<quint64>({4}));
    QCOMPARE(plan.missing, QList<quint64>({3}));
    QCOMPARE(ids(plan.adopt), QList<quint64>({2, 11}));
    QVERIFY(plan.updateFiles.isEmpty());
    QCOMPARE(plan.updateInfo.size(), 1);
    QCOMPARE(plan.updateInfo[0].trackIds, QList<quint64>({10}));
    QCOMPARE(plan.updateInfo[0].fields.value(TrackField::Artist).toString(), QStringLiteral("X"));
    QCOMPARE(plan.updateInfo[0].fields.size(), 1);
    QCOMPARE(plan.remove, QList<quint64>({12}));
    QVERIFY(plan.removeUnknown.isEmpty());
    QCOMPARE(plan.keepUnknown, 1);
    QCOMPARE(plan.bytesToAdd, 6000000);
    QCOMPARE(plan.bytesToRemove, 3000000);
    QVERIFY(plan.fits());

    // Removing songs that aren't from the library only when asked.
    settings.removeUnknown = true;
    plan = buildSyncPlan(library, ipod, settings, links, options);
    QCOMPARE(plan.removeUnknown, QList<quint64>({13}));
    QCOMPARE(plan.keepUnknown, 0);

    // A changed library file is copied again.
    links[0].sourceSize = 4999999;
    plan = buildSyncPlan(library, ipod, settings, links, options);
    QCOMPARE(plan.updateFiles.size(), 1);
    QCOMPARE(plan.updateFiles[0].ipodTrackId, quint64(10));
    QVERIFY(plan.updateInfo.isEmpty());  // the new copy brings the new tags
    QCOMPARE(plan.bytesToRemove, 3000000 + 2000000 + 5000000);
    links[0].sourceSize = 5000000;

    // Manual: only linked songs, kept up to date; nothing added or removed.
    settings = {};
    plan = buildSyncPlan(library, ipod, settings, links, options);
    QVERIFY(plan.add.isEmpty());
    QVERIFY(plan.adopt.isEmpty());
    QVERIFY(plan.remove.isEmpty());
    QCOMPARE(plan.updateInfo.size(), 1);
    QCOMPARE(plan.keepUnknown, 2);  // 11 and 13; 12 stays as well

    // Selected: a playlist and a genre.
    settings.mode = SyncMode::Selected;
    settings.playlists = {7};
    settings.genres = {QStringLiteral("jazz")};
    plan = buildSyncPlan(library, ipod, settings, links, options);
    QCOMPARE(plan.add, QList<quint64>({4}));
    QVERIFY(plan.adopt.isEmpty());
    QCOMPARE(plan.remove, QList<quint64>({12}));
    QCOMPARE(plan.keepUnknown, 2);

    settings.playlists.clear();
    settings.genres.clear();
    settings.albums = {SyncSettings::albumKey(QStringLiteral("X"), QString())};
    plan = buildSyncPlan(library, ipod, settings, links, options);
    QCOMPARE(ids(plan.adopt), QList<quint64>({2, 11}));
    QVERIFY(plan.add.isEmpty());

    // Not enough space.
    settings.mode = SyncMode::Everything;
    ipod.device.freeBytes = 1000;
    QVERIFY(!buildSyncPlan(library, ipod, settings, links, options).fits());

    // Size estimates after conversion.
    const Track& flac = library.tracks[1];
    QCOMPARE(estimatedSizeOnIpod(flac, options), flac.sizeBytes);  // ALAC: about the same
    options.losslessTarget = LosslessTarget::Aac;
    options.aacBitrateKbps = 256;
    QCOMPARE(estimatedSizeOnIpod(flac, options), qint64(256000 / 8 * 180 + 64 * 1024));
    QCOMPARE(estimatedSizeOnIpod(library.tracks[0], options), library.tracks[0].sizeBytes);  // MP3 as is
}

void LibraryTest::syncSettingsAndLinksAreStored() {
    const QString path = m_tmp.filePath(QStringLiteral("sync/library.sqlite"));
    QDir().mkpath(QFileInfo(path).absolutePath());
    QList<quint64> trackIds;
    {
        LibraryDatabase db;
        QString error;
        QVERIFY2(db.open(path, &error), qPrintable(error));
        AudioTags tags;
        tags.title = QStringLiteral("One");
        trackIds << db.insertTrack(QStringLiteral("C:/m/one.mp3"), 100, 5, tags);
        tags.title = QStringLiteral("Two");
        trackIds << db.insertTrack(QStringLiteral("C:/m/two.mp3"), 200, 6, tags);
        QVERIFY(trackIds[0] && trackIds[1]);

        QCOMPARE(db.syncSettings(QStringLiteral("SERIAL1")), SyncSettings());  // never set: Manual
        SyncSettings settings;
        settings.mode = SyncMode::Selected;
        settings.playlists = {3, 9};
        settings.artists = {QStringLiteral("Clipse")};
        settings.albums = {SyncSettings::albumKey(QStringLiteral("Clipse"), QStringLiteral("Hell Hath No Fury"))};
        settings.genres = {QStringLiteral("Hip-Hop")};
        settings.removeUnknown = true;
        settings.syncOnConnect = true;
        settings.convertLosslessToAac = true;
        settings.losslessAacBitrateKbps = 192;
        QVERIFY2(db.setSyncSettings(QStringLiteral("SERIAL1"), QStringLiteral("polgePod"), settings),
                 qPrintable(db.lastError()));
        QCOMPARE(db.syncSettings(QStringLiteral("SERIAL1")), settings);
        QCOMPARE(db.syncSettings(QStringLiteral("SERIAL2")), SyncSettings());

        // iPod ids use all 64 bits.
        const QList<SyncLink> links = {{1001, trackIds[0], 100, 5}, {1002, trackIds[1], 200, 6},
                                       {0xF234567890ABCDEFull, trackIds[0], 1, 1, 0, 0, 0, false, 192}};
        QVERIFY2(db.setSyncLinks(QStringLiteral("SERIAL1"), links), qPrintable(db.lastError()));
        QCOMPARE(db.syncLinks(QStringLiteral("SERIAL1")), links);
        QVERIFY(db.syncLinks(QStringLiteral("SERIAL2")).isEmpty());

        // Replaced and forgotten.
        QVERIFY(db.setSyncLinks(QStringLiteral("SERIAL1"), {{1002, trackIds[1], 250, 7}}, {1001, 0xF234567890ABCDEFull}));
        QCOMPARE(db.syncLinks(QStringLiteral("SERIAL1")), QList<SyncLink>({{1002, trackIds[1], 250, 7}}));

        // Removing the library song keeps the link, without the library id.
        QVERIFY(db.removeTracks({trackIds[1]}));
        QCOMPARE(db.syncLinks(QStringLiteral("SERIAL1")), QList<SyncLink>({{1002, 0, 250, 7}}));
    }
    LibraryDatabase reopened;
    QString error;
    QVERIFY2(reopened.open(path, &error), qPrintable(error));
    const auto settings = reopened.syncSettings(QStringLiteral("SERIAL1"));
    QCOMPARE(settings.mode, SyncMode::Selected);
    QVERIFY(settings.convertLosslessToAac);
    QCOMPARE(settings.losslessAacBitrateKbps, 192);
    QCOMPARE(reopened.syncLinks(QStringLiteral("SERIAL1")).size(), 1);
    const IpodSnapshot snapshot = reopened.snapshot();
    QCOMPARE(snapshot.tracks.size(), 1);
    QCOMPARE(snapshot.tracks[0].sourceModifiedMs, qint64(5));
}

void LibraryTest::migratesSyncSettingsFromV2() {
    const QString dir = m_tmp.filePath(QStringLiteral("schema-v2"));
    const QString path = dir + QStringLiteral("/library.sqlite");
    const QString key = QStringLiteral("SERIAL1");
    quint64 trackId;
    SyncSettings settings;
    settings.mode = SyncMode::Selected;
    settings.artists = {QStringLiteral("Library Band")};
    settings.removeUnknown = true;
    {
        LibraryDatabase db;
        QString error;
        QVERIFY2(db.open(path, &error), qPrintable(error));
        trackId = db.insertTrack(QStringLiteral("C:/music/one.mp3"), 100, 5, AudioTags{});
        QVERIFY(trackId);
        QVERIFY(db.setSyncSettings(key, QStringLiteral("Test iPod"), settings));
        QVERIFY(db.setSyncLinks(key, {{123, trackId, 100, 5}}));
    }
    // Re-create the v2 schema with its existing settings and song links.
    const QString connection = QStringLiteral("migration-test");
    const auto cleanup = qScopeGuard([&] { QSqlDatabase::removeDatabase(connection); });
    {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(path);
        QVERIFY(db.open());
        QSqlQuery q(db);
        QVERIFY(q.exec(QStringLiteral("DROP INDEX playlists_by_import_key")));
        QVERIFY(q.exec(QStringLiteral("ALTER TABLE playlists DROP COLUMN import_key")));
        QVERIFY(q.exec(QStringLiteral("DROP TABLE device_playlists")));
        QVERIFY(q.exec(QStringLiteral("ALTER TABLE devices DROP COLUMN sync_on_connect")));
        QVERIFY(q.exec(QStringLiteral("DROP TABLE excluded_paths")));
        QVERIFY(q.exec(QStringLiteral("ALTER TABLE playlists RENAME COLUMN rules_json TO rules")));
        QVERIFY(dropRecentColumns(q));
        QVERIFY(q.exec(QStringLiteral("PRAGMA user_version=2")));
    }

    LibraryDatabase migrated;
    QString error;
    QVERIFY2(migrated.open(path, &error), qPrintable(error));
    QCOMPARE(migrated.syncSettings(key), settings);
    QCOMPARE(migrated.syncLinks(key), QList<SyncLink>({{123, trackId, 100, 5}}));
    QVERIFY(migrated.syncPlaylistLinks(key).isEmpty());
    QVERIFY(!migrated.hasSynced(key));

    const QDir backups(dir + QStringLiteral("/library-backups"));
    const QStringList files = backups.entryList({QStringLiteral("*.sqlite")}, QDir::Files);
    QCOMPARE(files.size(), 1);
    auto backup = QSqlDatabase::database(connection, false);
    backup.close();
    backup.setDatabaseName(backups.filePath(files.front()));
    backup.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
    QVERIFY(backup.open());
    QSqlQuery q(backup);
    QVERIFY(q.exec(QStringLiteral("PRAGMA user_version")) && q.next());
    QCOMPARE(q.value(0).toInt(), 2);
}

void LibraryTest::migratesPlaylistProvenanceFromV3() {
    const QString dir = m_tmp.filePath(QStringLiteral("migrate-import"));
    const QString path = dir + QStringLiteral("/library.sqlite");
    quint64 original = 0;
    quint64 song = 0;
    {
        LibraryDatabase db;
        QString error;
        QVERIFY2(db.open(path, &error), qPrintable(error));
        original = db.createPlaylist(QStringLiteral("Mix"));
        song = db.insertTrack(QStringLiteral("C:/Music/song.mp3"), 100, 1, AudioTags{});
        QVERIFY(original && song);
        QVERIFY(db.addToPlaylist(original, {song}));
    }
    const auto connection = QStringLiteral("v3-import-migration");
    const auto cleanup = qScopeGuard([&] { QSqlDatabase::removeDatabase(connection); });
    {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(path);
        QVERIFY(db.open());
        QSqlQuery q(db);
        QVERIFY(q.exec(QStringLiteral("DROP INDEX playlists_by_import_key")));
        QVERIFY(q.exec(QStringLiteral("ALTER TABLE playlists DROP COLUMN import_key")));
        QVERIFY(q.exec(QStringLiteral("DROP TABLE excluded_paths")));
        QVERIFY(q.exec(QStringLiteral("ALTER TABLE playlists RENAME COLUMN rules_json TO rules")));
        QVERIFY(dropRecentColumns(q));
        QVERIFY(q.exec(QStringLiteral("PRAGMA user_version=3")));
    }

    LibraryDatabase migrated;
    QString error;
    QVERIFY2(migrated.open(path, &error), qPrintable(error));
    bool created = false;
    QVERIFY(migrated.transaction());
    QVERIFY(migrated.replaceImportedPlaylist(QStringLiteral("test-source"), QStringLiteral("Mix"), {}, created));
    QVERIFY(created);
    QVERIFY(migrated.commit());
    const auto snapshot = migrated.snapshot();
    QCOMPARE(snapshot.playlists.size(), 3);
    QCOMPARE(snapshot.playlists[1].id, original);
    QCOMPARE(snapshot.playlists[1].trackIndexes.size(), 1);
    QCOMPARE(snapshot.tracks[snapshot.playlists[1].trackIndexes.front()].id, song);

    const QDir backups(dir + QStringLiteral("/library-backups"));
    const auto files = backups.entryList({QStringLiteral("*.sqlite")}, QDir::Files);
    QCOMPARE(files.size(), 1);
    auto db = QSqlDatabase::database(connection, false);
    db.close();
    db.setDatabaseName(backups.filePath(files.front()));
    QVERIFY(db.open());
    QSqlQuery q(db);
    QVERIFY(q.exec(QStringLiteral("PRAGMA user_version")) && q.next());
    QCOMPARE(q.value(0).toInt(), 3);
    q.finish();
    db.close();
    db.setDatabaseName(path);
    QVERIFY(db.open());
    QVERIFY(q.exec(QStringLiteral("PRAGMA user_version")) && q.next());
    QCOMPARE(q.value(0).toInt(), 10);
}

void LibraryTest::detectsDuplicateGroups() {
    Track a;
    a.artist = QStringLiteral("Band");
    a.title = QStringLiteral("Song");
    a.album = QStringLiteral("Deluxe");
    a.discNumber = 1;
    a.trackNumber = 1;
    a.lengthMs = 10000;
    Track b = a;
    b.artist = QStringLiteral("band");
    b.title = QStringLiteral("SONG");
    b.album = QStringLiteral("DELUXE");
    b.trackNumber = 2;
    QVERIFY(findDuplicateTracks({a, b}).isEmpty());
    b.trackNumber = 1;
    b.discNumber = 2;
    QVERIFY(findDuplicateTracks({a, b}).isEmpty());
    b.trackNumber = 0;
    QVERIFY(findDuplicateTracks({a, b}).isEmpty());
    b.discNumber = 0;
    QCOMPARE(findDuplicateTracks({a, b}), QVector<int>({0, 1}));
    b.trackNumber = 1;
    b.discNumber = 1;
    b.album = QStringLiteral("  DELUXE!  ");
    b.albumArtist = QStringLiteral("Band.");
    b.lengthMs += 2000;
    QCOMPARE(findDuplicateTracks({a, b}), QVector<int>({0, 1}));

    b.lengthMs = 14000;
    Track bridge = a;
    bridge.lengthMs = 12000;
    // A track of intermediate length cannot put both endpoints in one group.
    const auto groups = findDuplicateGroups({a, b, bridge});
    QCOMPARE(groups.size(), 1);
    QCOMPARE(groups.front().size(), 2);
    QVERIFY(groups.front().contains(2));

    b = a;
    b.trackNumber = 2;
    bridge = a;
    bridge.trackNumber = 0;
    QCOMPARE(findDuplicateGroups({a, b, bridge}).front().size(), 2);
}

void LibraryTest::keepsDifferentAlbumEditions_data() {
    QTest::addColumn<QString>("artist");
    QTest::addColumn<QString>("title");
    QTest::addColumn<QString>("album");
    QTest::addColumn<QString>("otherAlbum");
    QTest::newRow("Bowie compilation versus studio album") << QStringLiteral("David Bowie")
        << QStringLiteral("Ziggy Stardust") << QStringLiteral("ChangesOneBowie")
        << QStringLiteral("The Rise and Fall of Ziggy Stardust and the Spiders from Mars");
    QTest::newRow("Donda editions") << QStringLiteral("Kanye West") << QStringLiteral("Jail")
        << QStringLiteral("Donda (Audiophile Fan Remaster)") << QStringLiteral("Donda (Deluxe)");
    QTest::newRow("same album name and song artist") << QStringLiteral("Guest") << QStringLiteral("Song")
        << QStringLiteral("Greatest Hits") << QStringLiteral("Greatest Hits");
}

void LibraryTest::keepsDifferentAlbumEditions() {
    QFETCH(QString, artist);
    QFETCH(QString, title);
    QFETCH(QString, album);
    QFETCH(QString, otherAlbum);
    Track a;
    a.id = 1;
    a.artist = artist;
    a.title = title;
    a.album = album;
    a.albumArtist = artist;
    a.trackNumber = 2;
    a.discNumber = 1;
    a.lengthMs = 200000;
    Track b = a;
    b.id = 2;
    b.album = otherAlbum;
    if (album == otherAlbum) b.albumArtist = QStringLiteral("Another Headliner");
    QVERIFY(findDuplicateTracks({a, b}).isEmpty());

    IpodSnapshot library, ipod;
    library.tracks = {a};
    ipod.tracks = {b};
    SyncSettings settings;
    settings.mode = SyncMode::Everything;
    auto plan = buildSyncPlan(library, ipod, settings, {}, {});
    QVERIFY(plan.adopt.isEmpty());
    QCOMPARE(plan.add, QList<quint64>{1});

    Track copy = a;
    copy.id = 3;
    copy.lengthMs += 1999;
    copy.album = album.toUpper();
    QCOMPARE(findDuplicateTracks({a, b, copy}), QVector<int>({0, 2}));
    ipod.tracks.append(copy);
    plan = buildSyncPlan(library, ipod, settings, {}, {});
    QCOMPARE(ids(plan.adopt), QList<quint64>({1, 3}));
    QVERIFY(plan.add.isEmpty());
}

void LibraryTest::picksDuplicateKeeper() {
    Track a;
    a.id = 2;
    a.fileType = QStringLiteral("Apple Lossless audio file");
    a.bitrateKbps = 200;
    a.playCount = 2;
    a.added = QDateTime::fromMSecsSinceEpoch(20);
    Track b = a;
    b.id = 1;
    QCOMPARE(preferredDuplicate({a, b}, {0, 1}), 1);
    b.added = QDateTime::fromMSecsSinceEpoch(30);
    QCOMPARE(preferredDuplicate({a, b}, {0, 1}), 0);
    b.playCount = 3;
    QCOMPARE(preferredDuplicate({a, b}, {0, 1}), 1);
    a.bitrateKbps = 220;
    QCOMPARE(preferredDuplicate({a, b}, {0, 1}), 0);
    a.fileType = QStringLiteral("MPEG audio file");
    QCOMPARE(preferredDuplicate({a, b}, {0, 1}), 1);
    b.missing = true;
    QCOMPARE(preferredDuplicate({a, b}, {0, 1}), 0);
}

void LibraryTest::recognizesLowBitrateAlac() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("lossless.m4a"));
    QString error;
    QVERIFY2(test::makeAudio(path, {QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                   QStringLiteral("sine=sample_rate=8000:duration=1"),
                                   QStringLiteral("-c:a"), QStringLiteral("alac")}, &error),
             qPrintable(error));
    AudioTags tags;
    QVERIFY2(TagReader::read(path, &tags, &error), qPrintable(error));
    QVERIFY(tags.bitrateKbps < 400);
    const QString type = QStringLiteral("Apple Lossless audio file");
    QCOMPARE(LibraryDatabase::fileTypeFor(path, tags), type);
    QCOMPARE(TagReader::mp4AudioType(path), type);
}

void LibraryTest::removesExtraCopies() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("library.sqlite"));
    QString error;
    LibraryDatabase library;
    QVERIFY2(library.open(path, &error), qPrintable(error));
    const auto insert = [&](const char* name) {
        return library.insertTrack(dir.filePath(QString::fromLatin1(name)), 5, 20, AudioTags{});
    };
    const quint64 keep = insert("keep.mp3");
    const quint64 first = insert("first.mp3");
    const quint64 second = insert("second.mp3");
    const quint64 failed = insert("failed.mp3");
    const quint64 rated = insert("rated.mp3");
    const quint64 ratedExtra = insert("rated-extra.mp3");
    QVERIFY(keep && first && second && failed && rated && ratedExtra);

    const QString connection = QStringLiteral("duplicate-verification");
    const auto cleanup = qScopeGuard([&] { QSqlDatabase::removeDatabase(connection); });
    auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    db.setDatabaseName(path);
    QVERIFY(db.open());
    QSqlQuery q(db);
    q.prepare(QStringLiteral("UPDATE tracks SET play_count=?, skip_count=?, last_played=?, "
                             "last_skipped=?, date_added=?, rating=? WHERE id=?"));
    const auto setStats = [&](const QVariantList& values) {
        for (int i = 0; i < values.size(); ++i) q.bindValue(i, values[i]);
        return q.exec();
    };
    QVERIFY(setStats({2, 10, 50, 100, 40, 0, keep}));
    QVERIFY(setStats({9, 5, 100, 60, 30, 3, first}));
    QVERIFY(setStats({5, 2, 80, 160, 50, 4, second}));
    QVERIFY(setStats({90, 60, 1000, 1000, 10, 5, failed}));
    QVERIFY(setStats({0, 0, 0, 0, 50, 2, rated}));
    QVERIFY(setStats({0, 0, 0, 0, 50, 5, ratedExtra}));

    const quint64 move = library.createPlaylist(QStringLiteral("Move"));
    const quint64 dedup = library.createPlaylist(QStringLiteral("Dedup"));
    QVERIFY(move && dedup);
    QVERIFY(library.addToPlaylist(move, {failed, first, second}));
    QVERIFY(library.addToPlaylist(dedup, {first, failed, keep}));
    const QString deviceA = QStringLiteral("Device A");
    const QString deviceB = QStringLiteral("Device B");
    QVERIFY(library.setSyncLinks(deviceA, {{1, keep, 10, 20}, {2, first, 11, 21},
                                          {3, failed, 12, 22}}));
    QVERIFY(library.setSyncLinks(deviceB, {{4, first, 13, 23, 8, 9, 4},
                                          {5, second, 14, 24}}));

    int removed = 0;
    QStringList failures;
    QStringList trashed;
    const auto trash = [](const QString& path) { return !path.endsWith(u"failed.mp3"); };
    QVERIFY2(library.removeExtraCopies({{keep, {first, second, failed}}, {rated, {ratedExtra}}},
                                      trash, [] { return true; }, removed, failures, trashed),
             qPrintable(library.lastError()));
    QCOMPARE(removed, 3);
    QCOMPARE(trashed.size(), 3);
    QCOMPARE(failures, QStringList{QDir::toNativeSeparators(dir.filePath(QStringLiteral("failed.mp3")))});
    QVERIFY(library.trackPath(first).isEmpty());
    QVERIFY(!library.trackPath(failed).isEmpty());
    QVERIFY(q.exec(QStringLiteral("SELECT play_count, skip_count, last_played, last_skipped, date_added, rating "
                                  "FROM tracks ORDER BY id")));
    QVERIFY(q.next());
    QList<int> stats;
    for (int i = 0; i < 6; ++i) stats << q.value(i).toInt();
    QCOMPARE(stats, QList<int>({9, 10, 100, 160, 30, 4}));
    QVERIFY(q.next());
    QCOMPARE(q.value(0).toInt(), 90);
    QVERIFY(q.next());
    QCOMPARE(q.value(5).toInt(), 2);
    QVERIFY(!q.next());

    QVERIFY(q.exec(QStringLiteral("SELECT playlist_id, position, track_id FROM playlist_items "
                                  "ORDER BY playlist_id, position")));
    const QList<QList<quint64>> expected{{move, 0, failed}, {move, 1, keep},
                                         {dedup, 1, failed}, {dedup, 2, keep}};
    QList<QList<quint64>> items;
    while (q.next()) items << QList<quint64>{q.value(0).toULongLong(), q.value(1).toULongLong(),
                                            q.value(2).toULongLong()};
    QCOMPARE(items, expected);

    QVERIFY(q.exec(QStringLiteral("SELECT ipod_track_id, library_track_id, source_size, source_modified_ms, "
                                  "play_count, skip_count, rating FROM device_tracks ORDER BY ipod_track_id")));
    QVERIFY(q.next());
    QCOMPARE(q.value(1).toULongLong(), keep);
    QVERIFY(q.next());
    QVERIFY(q.value(1).isNull());
    QVERIFY(q.next());
    QCOMPARE(q.value(1).toULongLong(), failed);
    QVERIFY(q.next());
    QCOMPARE(q.value(1).toULongLong(), keep);
    QCOMPARE(q.value(2).toInt(), 13);
    QCOMPARE(q.value(3).toInt(), 23);
    QCOMPARE(q.value(4).toInt(), 8);
    QCOMPARE(q.value(5).toInt(), 9);
    QCOMPARE(q.value(6).toInt(), 4);
    QVERIFY(q.next());
    QVERIFY(q.value(1).isNull());
}

void LibraryTest::excludesRemovedSongsFromScans() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString music = dir.filePath(QStringLiteral("music"));
    QVERIFY(QDir().mkpath(music));
    const QString song = music + QStringLiteral("/one.mp3");
    const QString playlist = dir.filePath(QStringLiteral("mix.m3u8"));
    QString error;
    QVERIFY2(makeSong(song, QStringLiteral("libmp3lame"), QStringLiteral("One"), &error), qPrintable(error));
    QVERIFY(writeFixture(playlist, QByteArray("music/one.mp3\n")));
    Library library(dir.filePath(QStringLiteral("library.sqlite")));
    QVERIFY2(library.snapshot, qPrintable(library.error));
    QVERIFY(library.addFolder(music).ok);
    const auto remove = [&] {
        ChangeSet change;
        change.deleteTracks = {library.snapshot->tracks.front().id};
        return library.apply(change).ok;
    };
    QCOMPARE(library.snapshot->tracks.size(), 1);
    QVERIFY(remove());
    QVERIFY(QFile::exists(song));
    QVERIFY(library.rescan().ok);
    QVERIFY(library.snapshot->tracks.isEmpty());
    ChangeSet add;
    add.addFiles = {song};
    QVERIFY(library.apply(add).ok);
    QCOMPARE(library.snapshot->tracks.size(), 1);
    QVERIFY(remove());
    QVERIFY(library.addFolder(music).ok);
    QCOMPARE(library.snapshot->tracks.size(), 1);
    QVERIFY(remove());
    library.session.importPlaylists({playlist});
    QVERIFY2(library.imported.ok, qPrintable(library.imported.message));
    QCOMPARE(library.snapshot->tracks.size(), 1);
}

void LibraryTest::migratesExcludedPathsFromV4() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("library.sqlite"));
    const QString song = dir.filePath(QStringLiteral("one.mp3"));
    QString error;
    quint64 id = 0;
    {
        LibraryDatabase library;
        QVERIFY2(library.open(path, &error), qPrintable(error));
        id = library.insertTrack(song, 10, 20, AudioTags{});
        QVERIFY(id);
    }
    const QString connection = QStringLiteral("v4-exclusions-migration");
    const auto cleanup = qScopeGuard([&] { QSqlDatabase::removeDatabase(connection); });
    auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    db.setDatabaseName(path);
    QVERIFY(db.open());
    {
        QSqlQuery q(db);
        QVERIFY(q.exec(QStringLiteral("DROP TABLE excluded_paths")));
        QVERIFY(q.exec(QStringLiteral("ALTER TABLE playlists RENAME COLUMN rules_json TO rules")));
        QVERIFY(dropRecentColumns(q));
        QVERIFY(q.exec(QStringLiteral("PRAGMA user_version=4")));
    }
    db.close();
    LibraryDatabase library;
    QVERIFY2(library.open(path, &error), qPrintable(error));
    QCOMPARE(library.trackPath(id), LibraryDatabase::normalizePath(song));
    QVERIFY(library.transaction());
    QVERIFY(library.removeTracks({id}, true));
    QVERIFY(library.commit());
    QSet<QString> excluded;
    QVERIFY(library.excludedPaths(excluded));
    QCOMPARE(excluded, QSet<QString>{LibraryDatabase::pathKey(song)});

    const QDir backups(dir.filePath(QStringLiteral("library-backups")));
    const auto files = backups.entryList({QStringLiteral("*.sqlite")}, QDir::Files);
    QCOMPARE(files.size(), 1);
    db.setDatabaseName(backups.filePath(files.front()));
    db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
    QVERIFY(db.open());
    QSqlQuery q(db);
    QVERIFY(q.exec(QStringLiteral("PRAGMA user_version")) && q.next());
    QCOMPARE(q.value(0).toInt(), 4);
    QVERIFY(q.exec(QStringLiteral("SELECT id FROM tracks")) && q.next());
    QCOMPARE(q.value(0).toULongLong(), id);
}

void LibraryTest::uniquePlaylistNames() {
    const QStringList taken{QStringLiteral("Mix"), QStringLiteral("mix (2)"), QStringLiteral("Road Trip")};
    QCOMPARE(uniquePlaylistName(QStringLiteral("Chill"), taken), QStringLiteral("Chill"));
    QCOMPARE(uniquePlaylistName(QStringLiteral("MIX"), taken), QStringLiteral("MIX (3)"));
    QCOMPARE(uniquePlaylistName(QStringLiteral("Road Trip"), taken), QStringLiteral("Road Trip (2)"));
}

void LibraryTest::importsITunesLibrary() {
    const QString one = music() + QStringLiteral("/Ålbum/01 One.mp3");
    const QString two = music() + QStringLiteral("/Ålbum/02 Two.flac");
    const QString missing = music() + QStringLiteral("/Missing.mp3");
    const QString xmlPath = m_tmp.filePath(QStringLiteral("iTunes Library.xml"));
    auto fixture = [&](bool second) {
        QString oneUrl = fileUrl(one);
        QVERIFY(oneUrl.contains(QStringLiteral("%20")));
        oneUrl.replace(QStringLiteral("file:///"), QStringLiteral("file://localhost/"));
        const QString xml = QStringLiteral(R"xml(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Library Persistent ID</key><string>ABCD</string>
<key>Playlists</key><array>
  <dict><key>Name</key><string>Music</string><key>Distinguished Kind</key><integer>4</integer></dict>
  <dict><key>Name</key><string>Folder</string><key>Folder</key><true/></dict>
  <dict><key>Name</key><string>Smart</string><key>Playlist Persistent ID</key><string>FEED</string>
    <key>Smart Info</key><data>%15</data><key>Smart Criteria</key><data>%16</data></dict>
  <dict><key>Name</key><string>Nested</string><key>Smart Info</key><data>%15</data>
    <key>Smart Criteria</key><data>%17</data></dict>
  <dict><key>Name</key><string>Mix</string><key>Playlist Persistent ID</key><string>DEAD</string>
    <key>Parent Persistent ID</key><string>1234</string>
    <key>Playlist Items</key><array>
      <dict><key>Track ID</key><integer>%1</integer></dict>
      <dict><key>Track ID</key><integer>%2</integer></dict>
      <dict><key>Track ID</key><integer>3</integer></dict>
    </array>
  </dict>
</array>
<key>Tracks</key><dict>
  <key>1</key><dict><key>Track ID</key><integer>1</integer><key>Location</key><string>%3</string>
    <key>Track Type</key><string>File</string>
    <key>Rating</key><integer>%4</integer>
    <key>Play Count</key><integer>%5</integer><key>Skip Count</key><integer>%6</integer>
    <key>Play Date UTC</key><date>%7</date><key>Date Added</key><date>%8</date>
  </dict>
  <key>2</key><dict><key>Location</key><string>%9</string>
    <key>Rating</key><integer>%10</integer>%14
    <key>Play Date UTC</key><date>%11</date><key>Date Added</key><date>%12</date>
  </dict>
  <key>3</key><dict><key>Location</key><string>%13</string></dict>
  <key>4</key><dict><key>Name</key><string>Radio</string><key>Track Type</key><string>URL</string>
    <key>Location</key><string>https://example.com/live</string></dict>
  <key>5</key><dict><key>Name</key><string>Podcast</string><key>Podcast</key><true/>
    <key>Location</key><string>%3</string></dict>
</dict></dict></plist>)xml")
            .arg(QString::number(second ? 1 : 2), QString::number(second ? 2 : 1), oneUrl,
                 QString::number(second ? 100 : 60), QString::number(second ? 7 : 4), QString::number(second ? 2 : 5),
                 QStringView(second ? u"2024-02-01T12:00:00Z" : u"2024-01-01T12:00:00Z"),
                 QStringView(second ? u"2022-01-01T12:00:00Z" : u"2023-01-01T12:00:00Z"),
                 fileUrl(two), QString::number(second ? 40 : 60),
                 QStringView(second ? u"2024-01-01T12:00:00Z" : u"2024-02-01T12:00:00Z"),
                 QStringView(second ? u"2023-01-01T12:00:00Z" : u"2022-01-01T12:00:00Z"),
                 fileUrl(missing),
                 // A rating iTunes computed from the album rating is not imported.
                 QStringView(second ? u"" : u"<key>Album Rating</key><integer>60</integer><key>Rating Computed</key><true/>"));
        // MHOD 50 preferences: live, check rules, then limit type and sort.
        QByteArray info(72, '\0');
        info[0] = info[1] = 1;
        info[3] = ITDB_LIMITTYPE_SONGS;
        info[4] = ITDB_LIMITSORT_RANDOM;
        // MHOD 51: 136-byte SLst header, then field/action, 44 reserved bytes,
        // and a 32-bit payload size. The numeric payload is 68 bytes with
        // from/to operands at byte 0/24, each stored big-endian.
        QByteArray criteria(136 + 56 + 68, '\0');
        criteria.replace(0, 4, "SLst");
        qToBigEndian<quint32>(1, criteria.data() + 8);
        qToBigEndian<quint32>(ITDB_SPLFIELD_PLAYCOUNT, criteria.data() + 136);
        qToBigEndian<quint32>(ITDB_SPLACTION_IS_GREATER_THAN, criteria.data() + 140);
        qToBigEndian<quint32>(68, criteria.data() + 188);
        qToBigEndian<quint64>(second ? 6 : 3, criteria.data() + 192);
        auto nested = criteria;
        qToBigEndian<quint32>(0x28, nested.data() + 136);  // nested rules field
        QVERIFY(writeFixture(xmlPath, xml.arg(QString::fromLatin1(info.toBase64()),
                                              QString::fromLatin1(criteria.toBase64()),
                                              QString::fromLatin1(nested.toBase64())).toUtf8()));
    };
    const QString path = m_tmp.filePath(QStringLiteral("itunes/library.sqlite"));
    quint64 manualId = 0;
    {
        LibraryDatabase db;
        QString error;
        QVERIFY2(db.open(path, &error), qPrintable(error));
        manualId = db.createPlaylist(QStringLiteral("Mix"));
        QVERIFY(manualId);
    }
    Library lib(path);
    fixture(false);
    lib.session.importITunesLibrary(xmlPath);
    QVERIFY2(lib.imported.ok, qPrintable(lib.imported.message));
    QCOMPARE(lib.imported.songsAdded, 2);
    QCOMPARE(lib.imported.statsUpdated, 0);
    QCOMPARE(lib.imported.playlistsCreated, 2);
    QCOMPARE(lib.imported.smartPlaylistsImported, 1);
    QVERIFY(lib.imported.skipped.contains(QStringLiteral("Smart playlist Nested: rule 1 not supported")));
    const auto* smart = lib.playlist(QStringLiteral("Smart"));
    QVERIFY(smart && smart->isSmartEditable());
    const auto smartId = smart->id;
    QCOMPARE(lib.titles(*smart), QStringList{QStringLiteral("One")});
    QCOMPARE(lib.imported.skipped.size(), 5);
    QCOMPARE(lib.imported.missing, QStringList{QDir::toNativeSeparators(missing)});
    QVERIFY(lib.folders.isEmpty());
    QCOMPARE(lib.snapshot->playlists.size(), 4);
    const auto importedId = lib.snapshot->playlists.back().id;
    QVERIFY(importedId != manualId);
    // The library already has a "Mix", so the imported one gets its own name.
    QCOMPARE(lib.snapshot->playlists.back().name, QStringLiteral("Mix (2)"));
    QCOMPARE(lib.titles(lib.snapshot->playlists.back()), (QStringList{QStringLiteral("Two"), QStringLiteral("One")}));
    QCOMPARE(lib.find(QStringLiteral("Two"))->rating, 0);

    fixture(true);
    lib.session.importITunesLibrary(xmlPath);
    QVERIFY2(lib.imported.ok, qPrintable(lib.imported.message));
    QCOMPARE(lib.imported.songsAdded, 0);
    QCOMPARE(lib.imported.statsUpdated, 2);
    QCOMPARE(lib.imported.playlistsCreated, 0);
    QCOMPARE(lib.imported.playlistsUpdated, 2);
    QCOMPARE(lib.imported.smartPlaylistsImported, 1);
    QCOMPARE(lib.playlist(QStringLiteral("Smart"))->id, smartId);
    QCOMPARE(lib.playlist(QStringLiteral("Smart"))->rules->rules.front().value, qint64(6));
    QCOMPARE(lib.snapshot->playlists.size(), 4);
    QCOMPARE(lib.playlist(QStringLiteral("Mix"))->id, manualId);
    QVERIFY(lib.playlist(QStringLiteral("Mix"))->trackIndexes.isEmpty());
    QCOMPARE(lib.snapshot->playlists.back().id, importedId);
    QCOMPARE(lib.titles(lib.snapshot->playlists.back()), (QStringList{QStringLiteral("One"), QStringLiteral("Two")}));
    QCOMPARE(lib.snapshot->playlists.back().name, QStringLiteral("Mix (2)"));
    const auto* first = lib.find(QStringLiteral("One"));
    const auto* second = lib.find(QStringLiteral("Two"));
    QVERIFY(first && second);
    const auto played = QDateTime::fromString(QStringLiteral("2024-02-01T12:00:00Z"), Qt::ISODate);
    const auto added = QDateTime::fromString(QStringLiteral("2022-01-01T12:00:00Z"), Qt::ISODate);
    QCOMPARE(first->playCount, 7);
    QCOMPARE(first->skipCount, 5);
    QCOMPARE(first->rating, 3);
    QCOMPARE(first->lastPlayed, played);
    QCOMPARE(first->added, added);
    QCOMPARE(second->rating, 2);
    QCOMPARE(second->lastPlayed, played);
    QCOMPARE(second->added, added);

    lib.session.importITunesLibrary(xmlPath);
    QVERIFY2(lib.imported.ok, qPrintable(lib.imported.message));
    QCOMPARE(lib.imported.songsAdded, 0);
    QCOMPARE(lib.imported.statsUpdated, 0);
    QCOMPARE(lib.imported.playlistsCreated, 0);
    QCOMPARE(lib.snapshot->playlists.back().id, importedId);

    // A song whose file has since moved (or been converted) is found by its
    // artist, title and album, so its plays still come over.
    const Track two2 = *lib.find(QStringLiteral("Two"));
    const QString movedXml = QStringLiteral(R"xml(<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict><key>Tracks</key><dict>
  <key>9</key><dict><key>Track ID</key><integer>9</integer><key>Location</key><string>%1</string>
    <key>Name</key><string>%2</string><key>Artist</key><string>%3</string><key>Album</key><string>%4</string>
    <key>Total Time</key><integer>%5</integer><key>Play Count</key><integer>50</integer></dict>
</dict></dict></plist>)xml")
                                 .arg(fileUrl(music() + QStringLiteral("/Old Place/02 Two.m4a")), two2.title.toHtmlEscaped(),
                                      two2.artist.toHtmlEscaped(), two2.album.toHtmlEscaped())
                                 .arg(two2.lengthMs + 500);
    QVERIFY(writeFixture(xmlPath, movedXml.toUtf8()));
    lib.session.importITunesLibrary(xmlPath);
    QVERIFY2(lib.imported.ok, qPrintable(lib.imported.message));
    QCOMPARE(lib.imported.matchedByDetails, 1);
    QVERIFY(lib.imported.missing.isEmpty());
    QCOMPARE(lib.imported.statsUpdated, 1);
    QCOMPARE(lib.find(QStringLiteral("Two"))->playCount, 50);
}

void LibraryTest::importsPlaylistFiles() {
    const QString one = m_tmp.filePath(QStringLiteral("Import Ålbum/01 One.mp3"));
    const QString two = m_tmp.filePath(QStringLiteral("Import Ålbum/02 Two.flac"));
    const QString relative = QStringLiteral("Import Ålbum\\03 Three.m4a");
    QString error;
    QVERIFY2(makeSong(one, QStringLiteral("libmp3lame"), QStringLiteral("One"), &error), qPrintable(error));
    QVERIFY2(makeSong(two, QStringLiteral("flac"), QStringLiteral("Two"), &error), qPrintable(error));
    QVERIFY2(makeSong(m_tmp.filePath(QStringLiteral("Import Ålbum/03 Three.m4a")), QStringLiteral("aac"),
                      QStringLiteral("Three"), &error), qPrintable(error));
    const QString m3u = m_tmp.filePath(QStringLiteral("Relative.m3u"));
    const QString m3u8 = m_tmp.filePath(QStringLiteral("Unicode.m3u8"));
    const QString pls = m_tmp.filePath(QStringLiteral("Fallback.pls"));
    // A BOM allows UTF-8 even with the M3U extension.
    QVERIFY(writeFixture(m3u, QByteArray::fromHex("efbbbf") +
                              QStringLiteral("#EXTM3U\r\n#EXTINF:1,Ignored\r\n%1\r\n%2\r\n")
                                  .arg(relative, QDir::toNativeSeparators(one)).toUtf8()));
    QVERIFY(writeFixture(m3u8, (QDir(m_tmp.path()).relativeFilePath(two) + u'\n').toUtf8()));
    QVERIFY(writeFixture(pls, "[playlist]\nFile2=gone/not-the-name.flac\nTitle2=Library Band - Two\n"
                              "File1=gone/01 One.mp3\nTitle1=Library Band - Two\nFile3=missing.mp3\n"
                              "NumberOfEntries=3\nVersion=2\n"));
    Library lib(m_tmp.filePath(QStringLiteral("playlist-import/library.sqlite")));
    lib.session.importPlaylists({m3u, m3u8, pls});
    QVERIFY2(lib.imported.ok, qPrintable(lib.imported.message));
    QCOMPARE(lib.imported.songsAdded, 3);
    QCOMPARE(lib.imported.playlistsCreated, 3);
    QVERIFY2(lib.imported.unmatched.size() == 1, qPrintable(lib.imported.unmatched.join(u'\n')));
    QVERIFY(lib.imported.unmatched.front().endsWith(QStringLiteral("missing.mp3")));
    QCOMPARE(lib.titles(*lib.playlist(QStringLiteral("Relative"))),
             (QStringList{QStringLiteral("Three"), QStringLiteral("One")}));
    QCOMPARE(lib.titles(*lib.playlist(QStringLiteral("Unicode"))), QStringList{QStringLiteral("Two")});
    QCOMPARE(lib.titles(*lib.playlist(QStringLiteral("Fallback"))),
             (QStringList{QStringLiteral("One"), QStringLiteral("Two")}));

    const auto original = lib.playlist(QStringLiteral("Relative"))->id;
    QVERIFY(writeFixture(m3u, "#EXTM3U\n#EXTINF:1,Library Band - Three\nmissing-file.m4a\n"));
    lib.session.importPlaylists({m3u});
    QVERIFY2(lib.imported.ok, qPrintable(lib.imported.message));
    QCOMPARE(lib.imported.songsAdded, 0);
    QCOMPARE(lib.imported.playlistsCreated, 0);
    QCOMPARE(lib.imported.playlistsUpdated, 1);
    QCOMPARE(lib.playlist(QStringLiteral("Relative"))->id, original);
    QCOMPARE(lib.titles(*lib.playlist(QStringLiteral("Relative"))), QStringList{QStringLiteral("Three")});
    QCOMPARE(lib.snapshot->playlists.size(), 4);
#ifdef Q_OS_WIN
    QCOMPARE(LibraryDatabase::pathKey(localFileUrl(QStringLiteral("file://NAS/share/My%20Music.mp3"))),
             QStringLiteral("//nas/share/my music.mp3"));
#endif
}

void LibraryTest::playlistPathTransformations() {
    const QString path = QStringLiteral("Artist/1-02 - Album/03-04 - Track.FLAC");
    QCOMPARE(playlistPathVariants(path), (QStringList{
        QStringLiteral("Artist/1-02 - Album/Track.FLAC"),
        QStringLiteral("Artist/1-02 - Album/03-04 - Track.m4a"),
        QStringLiteral("Artist/1-02 - Album/Track.m4a"),
    }));
    QVERIFY(playlistPathVariants(QStringLiteral("Artist.flac/Album/03 - Track.m4a")).isEmpty());
}

void LibraryTest::importsServerPlaylistPaths() {
    const QDir exportDir(m_tmp.filePath(QStringLiteral("server-playlist/export")));
    const QString firstRoot = m_tmp.filePath(QStringLiteral("server-playlist/music-a"));
    const QString secondRoot = m_tmp.filePath(QStringLiteral("server-playlist/music-b"));
    const QString album = secondRoot + QStringLiteral("/Artist/Album/");
    QString error;
    QVERIFY2(makeSong(exportDir.filePath(QStringLiteral("Artist/Album/01-01 - Exact.flac")),
                      QStringLiteral("flac"), QStringLiteral("Exact"), &error), qPrintable(error));
    const QList<QPair<QString, QString>> songs{
        {album + QStringLiteral("Exact.m4a"), QStringLiteral("Transformed exact")},
        {album + QStringLiteral("Combined.m4a"), QStringLiteral("Combined")},
        {firstRoot + QStringLiteral("/Other/Combined.m4a"), QStringLiteral("Other combined")},
        {album + QStringLiteral("Backslash.m4a"), QStringLiteral("Backslash")},
        {firstRoot + QStringLiteral("/Other/Backslash.m4a"), QStringLiteral("Other backslash")},
        {album + QStringLiteral("Relative.m4a"), QStringLiteral("Relative")},
        {firstRoot + QStringLiteral("/Other/Relative.m4a"), QStringLiteral("Other relative")},
        {firstRoot + QStringLiteral("/Other/01-02 - Extension.m4a"), QStringLiteral("Extension only")},
        {firstRoot + QStringLiteral("/Other/Prefix.m4a"), QStringLiteral("Prefix only")},
    };
    for (const auto& [path, title] : songs)
        QVERIFY2(makeSong(path, QStringLiteral("aac"), title, &error), qPrintable(error));

    const QString m3u8 = exportDir.filePath(QStringLiteral("Server.m3u8"));
    const QByteArray playlist = "#EXTM3U\nArtist/Album/01-01 - Exact.flac\nArtist/Album/01-02 - Combined.FLAC\n"
                                "Artist\\Album\\Backslash.m4a\nArtist/Album/Relative.m4a\nArtist/Album/missing.flac\n";
    QVERIFY(writeFixture(m3u8, playlist));
    const QString pls = exportDir.filePath(QStringLiteral("Server PLS.pls"));
    QVERIFY(writeFixture(pls, "[playlist]\nFile1=Artist/Album/01-02 - Extension.flac\n"
                              "File2=Artist/Album/01-03 - Prefix.m4a\nNumberOfEntries=2\nVersion=2\n"));

    Library lib(m_tmp.filePath(QStringLiteral("server-playlist/library.sqlite")));
    QVERIFY(lib.addFolder(firstRoot).ok);
    QVERIFY(lib.addFolder(secondRoot).ok);
    lib.session.importPlaylists({m3u8, pls});
    QVERIFY2(lib.imported.ok, qPrintable(lib.imported.message));
    QCOMPARE(lib.imported.songsAdded, 1);
    QCOMPARE(lib.imported.unmatched, QStringList{QStringLiteral("Server.m3u8: Artist/Album/missing.flac")});
    const Playlist* server = lib.playlist(QStringLiteral("Server"));
    QVERIFY(server);
    QCOMPARE(lib.titles(*server), (QStringList{QStringLiteral("Exact"), QStringLiteral("Combined"),
                                               QStringLiteral("Backslash"), QStringLiteral("Relative")}));
    const Playlist* serverPls = lib.playlist(QStringLiteral("Server PLS"));
    QVERIFY(serverPls);
    QCOMPARE(lib.titles(*serverPls), (QStringList{QStringLiteral("Extension only"), QStringLiteral("Prefix only")}));
    QFile source(m3u8);
    QVERIFY(source.open(QIODevice::ReadOnly));
    QCOMPARE(source.readAll(), playlist);
}

void LibraryTest::cancelsImport() {
    const QString playlist = m_tmp.filePath(QStringLiteral("Cancel.m3u8"));
    QVERIFY(writeFixture(playlist, (fileUrl(music() + QStringLiteral("/Ålbum/01 One.mp3")) + u'\n').toUtf8()));
    Library lib(m_tmp.filePath(QStringLiteral("cancel-import/library.sqlite")));
    const auto cancel = connect(&lib.session, &LibrarySession::progress, &lib.session,
                                [&](const QString&, int done, int) {
                                    if (done > 0) lib.session.requestCancel();
                                });
    lib.session.importPlaylists({playlist});
    disconnect(cancel);
    QVERIFY(lib.imported.ok);
    QCOMPARE(lib.imported.songsAdded, 0);
    QVERIFY(lib.snapshot->tracks.isEmpty());
    QVERIFY(!lib.playlist(QStringLiteral("Cancel")));
    lib.session.importPlaylists({playlist});
    QVERIFY2(lib.imported.ok, qPrintable(lib.imported.message));
    QCOMPARE(lib.imported.songsAdded, 1);
}

namespace {

// A DeviceSession on this thread whose sync links go into the library.
struct SyncRig {
    Library& lib;
    DeviceSession device;
    SnapshotPtr ipod;
    ChangeResult result;
    int saves = 0;
    SyncSettings settings;
    SyncPlan plan;
    SyncJob job;
    QList<SyncLink> adopted;

    SyncRig(Library& library, const QString& mountPoint) : lib(library) {
        QObject::connect(&device, &DeviceSession::opened, [this](const SnapshotPtr& s) {
            ipod = s;
            lib.session.importDeviceStats(s);
        });
        QObject::connect(&device, &DeviceSession::changesApplied, [this](const ChangeResult& r, const SnapshotPtr& s) {
            result = r;
            ipod = s;
        });
        QObject::connect(&device, &DeviceSession::syncSaved,
                         [this](const QString& key, const QList<SyncLink>& linked, const QList<quint64>& forgotten) {
                             ++saves;
                             lib.session.recordSyncLinks(key, linked, forgotten);
                         });
        QObject::connect(&device, &DeviceSession::syncFinished, &lib.session, &LibrarySession::finishSync);
        QObject::connect(&lib.session, &LibrarySession::syncPlanned,
                         [this](const SyncSettings& s, const SyncPlan& p, const SyncJob& j, const QList<SyncLink>& a) {
                             settings = s;
                             plan = p;
                             job = j;
                             adopted = a;
                         });
        device.open(mountPoint);
    }

    void planSync() {
        plan = {};
        job = {};
        lib.session.planSync(ipod, AddOptions());
    }

    ChangeResult sync(int batchSize = 50) {
        saves = 0;
        result = {};
        lib.session.recordSyncLinks(job.deviceKey, adopted, {});
        job.batchSize = batchSize;
        device.sync(job);
        return result;
    }

    const Playlist* playlist(const QString& name) const {
        for (const Playlist& p : ipod->playlists) {
            if (p.name == name) return &p;
        }
        return nullptr;
    }

    QStringList titles(const Playlist& playlist) const {
        QStringList result;
        for (int index : playlist.trackIndexes) result.append(ipod->tracks[index].title);
        return result;
    }

    const Track* onIpod(const QString& title) const {
        for (const Track& t : ipod->tracks) {
            if (t.title == title) return &t;
        }
        return nullptr;
    }
};

}  // namespace

void LibraryTest::syncsMisnamedAudio() {
    const QString root = m_tmp.filePath(QStringLiteral("misnamed-audio"));
    const QString songs = root + QStringLiteral("/Music");
    const QString ipodDir = root + QStringLiteral("/iPod");
    QVERIFY(QDir().mkpath(ipodDir));

    QString error;
    const QString aac = QStringLiteral("Misnamed AAC");
    const QString opus = QStringLiteral("Misnamed Opus");
    const QString mp3 = QStringLiteral("Real MP3");
    const QString aacPath = songs + QStringLiteral("/aac.mp3");
    const QString opusPath = songs + QStringLiteral("/opus.mp3");
    const QString mp3Path = songs + QStringLiteral("/real.mp3");
    QVERIFY2(makeSong(songs + QStringLiteral("/aac.m4a"), QStringLiteral("aac"), aac, &error), qPrintable(error));
    QVERIFY(QFile::rename(songs + QStringLiteral("/aac.m4a"), aacPath));
    QVERIFY2(makeSong(songs + QStringLiteral("/opus.webm"), QStringLiteral("libopus"), opus, &error), qPrintable(error));
    QVERIFY(QFile::rename(songs + QStringLiteral("/opus.webm"), opusPath));
    QVERIFY2(makeSong(mp3Path, QStringLiteral("libmp3lame"), mp3, &error), qPrintable(error));
    QVERIFY(writeFixture(songs + QStringLiteral("/broken.mp3"), "this is not audio"));

    Library lib(root + QStringLiteral("/library.sqlite"));
    const auto scan = lib.addFolder(songs);
    QVERIFY2(scan.ok, qPrintable(scan.message));
    QCOMPARE(scan.added, 3);
    QCOMPARE(scan.warnings.size(), 1);
    QVERIFY(scan.warnings.front().contains(QStringLiteral("contents may not match the .mp3 extension")));
    QVERIFY(lib.find(aac) && lib.find(opus) && lib.find(mp3));
    QCOMPARE(lib.find(aac)->fileType, QStringLiteral("AAC audio file"));
    QCOMPARE(lib.find(opus)->fileType, QStringLiteral("WEBM audio file"));
    QCOMPARE(lib.find(opus)->artist, QStringLiteral("Library Band"));
    QCOMPARE(lib.find(opus)->sampleRate, 48000);

    QVERIFY2(test::createVideoIpod(ipodDir, 0, &error), qPrintable(error));
    SyncRig rig(lib, ipodDir);
    QVERIFY(rig.ipod);
    SyncSettings settings;
    settings.mode = SyncMode::Everything;
    settings.convertLosslessToAac = true;
    settings.losslessAacBitrateKbps = 320;
    lib.session.setSyncSettings(rig.ipod->device.backupKey, rig.ipod->device.name, settings);
    rig.planSync();
    QCOMPARE(rig.plan.add.size(), 3);
    QCOMPARE(rig.plan.addAsAac, QList<quint64>{lib.find(opus)->id});

    const auto conversion = [&](const QString& title) {
        const Track& song = *lib.find(title);
        return Transcoder::conversionFor(song.localPath, song.fileType, song.sampleRate, rig.job.options);
    };
    QCOMPARE(conversion(aac).target, AudioTarget::Copy);
    QCOMPARE(conversion(mp3).target, AudioTarget::Copy);
    QCOMPARE(conversion(opus).target, AudioTarget::Aac);
    QCOMPARE(conversion(opus).bitrateKbps, rig.job.options.aacBitrateKbps);
    QCOMPARE(conversion(opus).losslessAacBitrateKbps, 0);

    const auto result = rig.sync();
    QVERIFY2(result.ok, qPrintable(result.message));
    QVERIFY2(result.warnings.isEmpty(), qPrintable(result.warnings.join(u'\n')));
    QCOMPARE(rig.ipod->tracks.size(), 3);
    QVERIFY(rig.onIpod(aac) && rig.onIpod(opus) && rig.onIpod(mp3));
    for (const QString& title : {aac, mp3}) {
        const QString copiedPath = rig.onIpod(title)->filePath(ipodDir);
        QCOMPARE(QFileInfo(copiedPath).suffix(), title == aac ? QStringLiteral("m4a") : QStringLiteral("mp3"));
        QFile original(lib.find(title)->localPath);
        QFile copied(copiedPath);
        QVERIFY(original.open(QIODevice::ReadOnly));
        QVERIFY(copied.open(QIODevice::ReadOnly));
        QCOMPARE(copied.readAll(), original.readAll());
    }
    const QString converted = rig.onIpod(opus)->filePath(ipodDir);
    QCOMPARE(QFileInfo(converted).suffix(), QStringLiteral("m4a"));
    QCOMPARE(TagReader::mp4AudioType(converted), QStringLiteral("AAC audio file"));

    ChangeSet edit;
    edit.edits = {{{lib.find(aac)->id}, {{TrackField::Album, QStringLiteral("Updated album")}}, {}, false}};
    const auto edited = lib.apply(edit);
    QVERIFY2(edited.ok && edited.warnings.isEmpty(), qPrintable(edited.warnings.join(u'\n')));
    AudioTags tags;
    QVERIFY2(TagReader::read(aacPath, &tags, &error), qPrintable(error));
    QCOMPARE(tags.album, QStringLiteral("Updated album"));
    QCOMPARE(tags.mp4AudioType, QStringLiteral("AAC audio file"));
}

void LibraryTest::syncReplacesLosslessCopiesInManualMode() {
    const QString root = m_tmp.filePath(QStringLiteral("lossless-sync"));
    const QString songs = root + QStringLiteral("/Music");
    const QString ipodDir = root + QStringLiteral("/iPod");
    QVERIFY(QDir().mkpath(songs));
    QVERIFY(QDir().mkpath(ipodDir));
    QString error;
    const QString first = QStringLiteral("First");
    const QString second = QStringLiteral("Second");
    const QString alreadyAac = QStringLiteral("AAC");
    const QString appleLossless = QStringLiteral("ALAC");
    for (const QString& title : {first, second}) {
        QVERIFY2(makeSong(songs + u'/' + title + QStringLiteral(".wav"), QStringLiteral("pcm_s16le"), title,
                          &error), qPrintable(error));
    }
    QVERIFY2(makeSong(songs + QStringLiteral("/AAC.m4a"), QStringLiteral("aac"), alreadyAac, &error), qPrintable(error));
    QVERIFY2(makeSong(songs + QStringLiteral("/ALAC.m4a"), QStringLiteral("alac"), appleLossless, &error),
             qPrintable(error));

    Library lib(root + QStringLiteral("/library.sqlite"));
    QVERIFY2(lib.error.isEmpty(), qPrintable(lib.error));
    QVERIFY2(lib.addFolder(songs).ok, qPrintable(lib.scan.message));
    QCOMPARE(lib.snapshot->tracks.size(), 4);
    QVERIFY2(test::createVideoIpod(ipodDir, 0, &error), qPrintable(error));
    SyncRig rig(lib, ipodDir);
    QVERIFY(rig.ipod);
    const QString key = rig.ipod->device.backupKey;
    const auto manualAdd = [&](const QStringList& titles) {
        ChangeSet change;
        change.addOptions = lib.session.deviceAddOptions(key, {});
        for (const QString& title : titles) {
            const Track* track = lib.find(title);
            change.addFiles.append(track->localPath);
            change.addLibraryIds.append(track->id);
        }
        rig.device.applyChanges(change, QStringLiteral("Add library songs"));
        return rig.result;
    };

    auto result = manualAdd({first, second, alreadyAac});
    QVERIFY2(result.ok && result.warnings.isEmpty(), qPrintable(result.message));
    QVERIFY(rig.onIpod(first) && rig.onIpod(second) && rig.onIpod(alreadyAac));
    const quint64 firstIpodId = rig.onIpod(first)->id;
    const QString firstOldFile = rig.onIpod(first)->filePath(ipodDir);
    const QString unchangedAac = rig.onIpod(alreadyAac)->filePath(ipodDir);

    const QString playlistName = QStringLiteral("Favourites");
    ChangeSet deviceEdits;
    deviceEdits.playlists = {{PlaylistChange::Kind::Create, 0, playlistName, {firstIpodId}}};
    deviceEdits.edits = {{{firstIpodId}, {{TrackField::Rating, 4}, {TrackField::PlayCount, 7}}, {}, false}};
    rig.device.applyChanges(deviceEdits, QStringLiteral("Set stats and create playlist"));
    QVERIFY2(rig.result.ok && rig.result.warnings.isEmpty(), qPrintable(rig.result.message));

    SyncSettings settings;
    QSignalSpy analyzed(&lib.session, &LibrarySession::volumeAnalyzed);
    lib.session.analyzeVolume({lib.find(first)->id});
    QCOMPARE(analyzed.size(), 1);
    const auto analysis = qvariant_cast<ChangeResult>(analyzed.first().at(0));
    QVERIFY2(analysis.ok && analysis.warnings.isEmpty(), qPrintable(analysis.warnings.join(u'\n')));
    lib.snapshot = qvariant_cast<SnapshotPtr>(analyzed.first().at(1));
    QVERIFY(lib.snapshot);
    const auto gain = lib.find(first)->volumeGainDb;
    QVERIFY(gain);

    settings.convertLosslessToAac = true;
    settings.losslessAacBitrateKbps = 128;
    lib.session.setSyncSettings(key, rig.ipod->device.name, settings);
    result = manualAdd({appleLossless});
    QVERIFY2(result.ok && result.warnings.isEmpty(), qPrintable(result.message));
    QVERIFY(rig.onIpod(appleLossless));
    QCOMPARE(TagReader::mp4AudioType(rig.onIpod(appleLossless)->filePath(ipodDir)), QStringLiteral("AAC audio file"));

    rig.planSync();
    QCOMPARE(rig.settings.mode, SyncMode::Manual);
    QCOMPARE(rig.plan.updateFiles.size(), 2);
    QCOMPARE(rig.plan.conversionUpdates.size(), 2);
    QVERIFY(rig.plan.conversionBytesSaved > 0);
    QVERIFY(rig.job.additions.isEmpty() && rig.job.removeTracks.isEmpty());

    const auto actualIpod = rig.ipod;
    auto nearlyFull = std::make_shared<IpodSnapshot>(*actualIpod);
    nearlyFull->device.freeBytes = kTransferFreeSpaceMargin;
    rig.ipod = nearlyFull;
    rig.planSync();
    QVERIFY(!rig.plan.fits());
    QVERIFY(rig.plan.bytesToAdd < rig.plan.bytesToRemove);
    rig.ipod = actualIpod;
    rig.planSync();

    int replacements = 0;
    const auto stop = QObject::connect(&rig.device, &DeviceSession::progress, [&](const QString& message, int, int) {
        if (message.startsWith(QStringLiteral("Replacing")) && ++replacements == 2) rig.device.requestCancel();
    });
    result = rig.sync(1);
    QObject::disconnect(stop);
    QVERIFY2(result.ok, qPrintable(result.message));
    rig.planSync();
    QCOMPARE(rig.plan.updateFiles.size(), 1);
    result = rig.sync();
    QVERIFY2(result.ok && result.warnings.isEmpty(), qPrintable(result.message));
    QVERIFY(rig.onIpod(first) && rig.onIpod(second));
    QCOMPARE(rig.onIpod(first)->id, firstIpodId);
    QCOMPARE(rig.onIpod(first)->rating, 4);
    QCOMPARE(rig.onIpod(first)->playCount, 7);
    rig.device.open(ipodDir);
    QVERIFY(rig.onIpod(first));
    QCOMPARE(rig.onIpod(first)->soundCheck, soundCheckValue(gain));
    QCOMPARE(TagReader::mp4AudioType(rig.onIpod(first)->filePath(ipodDir)), QStringLiteral("AAC audio file"));
    QCOMPARE(TagReader::mp4AudioType(rig.onIpod(second)->filePath(ipodDir)), QStringLiteral("AAC audio file"));
    QVERIFY(!QFileInfo::exists(firstOldFile));
    QVERIFY(rig.playlist(playlistName));
    QCOMPARE(rig.titles(*rig.playlist(playlistName)), QStringList{first});
    QCOMPARE(rig.onIpod(alreadyAac)->filePath(ipodDir), unchangedAac);
    rig.planSync();
    QVERIFY(rig.plan.isEmpty());

    settings.losslessAacBitrateKbps = 192;
    lib.session.setSyncSettings(key, rig.ipod->device.name, settings);
    rig.planSync();
    QCOMPARE(rig.plan.conversionUpdates.size(), 3);
    // The source can disappear after the preview. Keep its existing iPod
    // copy, commit the other replacements, and retry it on the next sync.
    const QString source = lib.find(first)->localPath;
    const QString unavailable = source + QStringLiteral(".unavailable");
    const QString currentCopy = rig.onIpod(first)->filePath(ipodDir);
    QVERIFY(QFile::rename(source, unavailable));
    result = rig.sync();
    QVERIFY(QFile::rename(unavailable, source));
    QVERIFY2(result.ok && !result.warnings.isEmpty(), qPrintable(result.message));
    QCOMPARE(rig.onIpod(first)->filePath(ipodDir), currentCopy);
    QVERIFY(QFileInfo::exists(currentCopy));
    QCOMPARE(rig.onIpod(first)->soundCheck, soundCheckValue(gain));
    rig.planSync();
    QCOMPARE(rig.plan.conversionUpdates.size(), 1);
    QVERIFY(rig.plan.conversionUpdates.contains(lib.find(first)->id));
    result = rig.sync();
    QVERIFY2(result.ok && result.warnings.isEmpty(), qPrintable(result.message));
    rig.planSync();
    QVERIFY(rig.plan.isEmpty());

    settings.convertLosslessToAac = false;
    lib.session.setSyncSettings(key, rig.ipod->device.name, settings);
    rig.planSync();
    QCOMPARE(rig.plan.conversionUpdates.size(), 3);
    QVERIFY(!rig.plan.conversionUpdates.value(lib.find(first)->id, true));
    result = rig.sync();
    QVERIFY2(result.ok && result.warnings.isEmpty(), qPrintable(result.message));
    QCOMPARE(rig.onIpod(first)->id, firstIpodId);
    QCOMPARE(rig.onIpod(first)->fileType, QStringLiteral("WAV audio file"));
    QCOMPARE(rig.onIpod(first)->soundCheck, soundCheckValue(gain));
    QCOMPARE(TagReader::mp4AudioType(rig.onIpod(appleLossless)->filePath(ipodDir)),
             QStringLiteral("Apple Lossless audio file"));
    QCOMPARE(TagReader::mp4AudioType(lib.find(appleLossless)->localPath), QStringLiteral("Apple Lossless audio file"));
    rig.planSync();
    QVERIFY(rig.plan.isEmpty());
}

void LibraryTest::readsVolumeTags_data() {
    QTest::addColumn<QString>("extension");
    QTest::addColumn<QString>("codec");
    QTest::addColumn<QString>("gainTag");
    QTest::addColumn<bool>("norm");
    QTest::addColumn<double>("expected");
    QTest::addColumn<bool>("hasGain");

    QTest::newRow("xiph") << QStringLiteral("flac") << QStringLiteral("flac") << QStringLiteral(" +3.25 dB ") << false << 3.25 << true;
    QTest::newRow("ape") << QStringLiteral("wv") << QStringLiteral("wavpack") << QStringLiteral("-4.50 dB") << false << -4.5 << true;
    QTest::newRow("id3-txxx") << QStringLiteral("mp3") << QStringLiteral("libmp3lame") << QStringLiteral("-6.25 dB") << true << -6.25 << true;
    QTest::newRow("mp4-freeform") << QStringLiteral("m4a") << QStringLiteral("aac") << QStringLiteral("+0.00 dB") << true << 0.0 << true;
    QTest::newRow("id3-itunnorm") << QStringLiteral("mp3") << QStringLiteral("libmp3lame") << QStringLiteral("invalid") << true
                                  << -10.0 * std::log10(2.0) << true;
    QTest::newRow("mp4-itunnorm") << QStringLiteral("m4a") << QStringLiteral("aac") << QString() << true
                                  << -10.0 * std::log10(2.0) << true;
    QTest::newRow("missing") << QStringLiteral("flac") << QStringLiteral("flac") << QString() << false << 0.0 << false;
    QTest::newRow("malformed") << QStringLiteral("flac") << QStringLiteral("flac") << QStringLiteral("5.0 dB extra") << false << 0.0 << false;
}

void LibraryTest::readsVolumeTags() {
    QFETCH(QString, extension);
    QFETCH(QString, codec);
    QFETCH(QString, gainTag);
    QFETCH(bool, norm);
    QFETCH(double, expected);
    QFETCH(bool, hasGain);

    const QString path = m_tmp.filePath(QStringLiteral("volume-tags.") + extension);
    QString error;
    QVERIFY2(makeSong(path, codec, QStringLiteral("Volume Tags"), &error), qPrintable(error));
    {
#ifdef Q_OS_WIN
        const auto filename = longPathSafe(path).toStdWString();
#else
        const auto filename = QFile::encodeName(path).toStdString();
#endif
        TagLib::FileRef file(filename.c_str());
        QVERIFY(!file.isNull());
        const TagLib::String normText(" 000003E8 000007D0 00000000 00000000 00000000"
                                      " 00000000 00000000 00000000 00000000 00000000");
        if (auto* mp4 = dynamic_cast<TagLib::MP4::File*>(file.file())) {
            if (!gainTag.isEmpty())
                mp4->tag()->setItem("----:com.apple.iTunes:replaygain_track_gain",
                                    TagLib::StringList(gainTag.toStdString()));
            if (norm)
                mp4->tag()->setItem("----:com.apple.iTunes:iTunNORM", TagLib::StringList(normText));
        } else {
            if (!gainTag.isEmpty()) {
                auto props = file.properties();
                props.replace("REPLAYGAIN_TRACK_GAIN", TagLib::StringList(gainTag.toStdString()));
                QVERIFY(file.setProperties(props).isEmpty());
            }
            if (norm) {
                auto* mpeg = dynamic_cast<TagLib::MPEG::File*>(file.file());
                QVERIFY(mpeg);
                auto* comment = new TagLib::ID3v2::CommentsFrame;
                comment->setLanguage("eng");
                comment->setDescription("iTunNORM");
                comment->setText(normText);
                mpeg->ID3v2Tag(true)->addFrame(comment);
            }
        }
        QVERIFY(file.save());
    }

    AudioTags tags;
    QVERIFY2(TagReader::read(path, &tags, &error), qPrintable(error));
    QCOMPARE(tags.volumeGainDb.has_value(), hasGain);
    if (hasGain) QVERIFY(std::abs(*tags.volumeGainDb - expected) < 1e-8);
}

void LibraryTest::convertsSoundCheck() {
    QCOMPARE(soundCheckValue({}), 0u);
    QCOMPARE(soundCheckValue(std::numeric_limits<double>::infinity()), 0u);
    QCOMPARE(soundCheckValue(0.0), 1000u);
    QCOMPARE(soundCheckValue(-3.0), 1995u);
    QCOMPARE(soundCheckValue(3.0), 501u);
    QCOMPARE(soundCheckValue(100.0), 1u);
    QCOMPARE(soundCheckValue(-100.0), 1000000u);
}

void LibraryTest::addsTaggedSoundCheck() {
    const QString root = m_tmp.filePath(QStringLiteral("tagged-sound-check"));
    const QString mount = root + QStringLiteral("/iPod");
    QVERIFY(QDir().mkpath(mount));
    QString error;
    QVERIFY2(test::createVideoIpod(mount, 1, &error), qPrintable(error));

    const QString path = root + QStringLiteral("/tagged.mp3");
    QStringList args{QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                     QStringLiteral("sine=frequency=440:duration=1"), QStringLiteral("-c:a"),
                     QStringLiteral("libmp3lame"), QStringLiteral("-metadata"),
                     QStringLiteral("REPLAYGAIN_TRACK_GAIN=-3.0 dB")};
    QVERIFY2(test::makeAudio(path, args, &error), qPrintable(error));
    Library lib(root + QStringLiteral("/library.sqlite"));
    QVERIFY2(lib.error.isEmpty(), qPrintable(lib.error));
    SyncRig rig(lib, mount);
    QVERIFY(rig.ipod);

    ChangeSet files;
    files.addFiles << path;
    files.addOptions.setSoundCheck = false;
    rig.device.applyChanges(files, QStringLiteral("Copy file with Sound Check off"));
    QVERIFY2(rig.result.ok, qPrintable(rig.result.message));
    QVERIFY(rig.onIpod(QStringLiteral("tagged")));
    QCOMPARE(rig.onIpod(QStringLiteral("tagged"))->soundCheck, 0u);

    files.addOptions.setSoundCheck = true;
    files.addOptions.skipDuplicates = false;
    rig.device.applyChanges(files, QStringLiteral("Copy file with Sound Check on"));
    QVERIFY2(rig.result.ok, qPrintable(rig.result.message));
    const auto tagged = std::count_if(rig.ipod->tracks.cbegin(), rig.ipod->tracks.cend(), [](const Track& track) {
        return track.title == QStringLiteral("tagged") && track.soundCheck == soundCheckValue(-3.0);
    });
    QCOMPARE(tagged, 1);
}

void LibraryTest::migratesVolumeGain_data() {
    QTest::addColumn<int>("version");
    QTest::newRow("before-volume-gain") << 7;
    QTest::newRow("before-lossless-aac") << 8;
}

void LibraryTest::migratesVolumeGain() {
    QFETCH(int, version);
    const QString path = m_tmp.filePath(QStringLiteral("volume-schema-%1.sqlite").arg(version));
    const QString deviceKey = QStringLiteral("legacy-device");
    quint64 id = 0;
    QString error;
    {
        LibraryDatabase db;
        QVERIFY2(db.open(path, &error), qPrintable(error));
        AudioTags tags;
        tags.title = QStringLiteral("Existing Song");
        id = db.insertTrack(m_tmp.filePath(QStringLiteral("existing.mp3")), 100, 1, tags);
        QVERIFY(id > 0);
        SyncSettings settings;
        settings.mode = SyncMode::Everything;
        QVERIFY(db.setSyncSettings(deviceKey, QStringLiteral("Legacy iPod"), settings));
        if (version == 8) QVERIFY(db.setVolumeGain(id, -3.5));
    }
    const QString connection = QStringLiteral("volume-migration");
    {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(path);
        QVERIFY(db.open());
        QSqlQuery q(db);
        if (version == 7) {
            QVERIFY(q.exec(QStringLiteral("ALTER TABLE tracks DROP COLUMN volume_gain_db")));
            QVERIFY(q.exec(QStringLiteral("ALTER TABLE tracks DROP COLUMN volume_tags_checked")));
        }
        QVERIFY(q.exec(QStringLiteral("ALTER TABLE devices DROP COLUMN convert_lossless_to_aac")));
        QVERIFY(q.exec(QStringLiteral("ALTER TABLE devices DROP COLUMN lossless_aac_bitrate")));
        QVERIFY(q.exec(QStringLiteral("ALTER TABLE device_tracks DROP COLUMN lossless_aac_bitrate")));
        QVERIFY(q.exec(QStringLiteral("DROP TABLE sound_lookup_files")));
        QVERIFY(q.exec(QStringLiteral("DROP TABLE sound_lookup_results")));
        QVERIFY(q.exec(QStringLiteral("PRAGMA user_version=%1").arg(version)));
    }
    QSqlDatabase::removeDatabase(connection);
    {
        LibraryDatabase db;
        QVERIFY2(db.open(path, &error), qPrintable(error));
        const auto snapshot = db.snapshot();
        QCOMPARE(snapshot.tracks.size(), 1);
        QCOMPARE(snapshot.tracks.front().id, id);
        QCOMPARE(snapshot.tracks.front().title, QStringLiteral("Existing Song"));
        const auto priorGain = version == 8 ? std::optional<double>(-3.5) : std::nullopt;
        QCOMPARE(snapshot.tracks.front().volumeGainDb, priorGain);
        QCOMPARE(snapshot.tracks.front().volumeTagsChecked, version == 8);
        const auto settings = db.syncSettings(deviceKey);
        QCOMPARE(settings.mode, SyncMode::Everything);
        QVERIFY(!settings.convertLosslessToAac);
        QCOMPARE(settings.losslessAacBitrateKbps, 256);
        QVERIFY(db.setVolumeGain(id, 0.0));
    }
    LibraryDatabase db;
    QVERIFY2(db.open(path, &error), qPrintable(error));
    const auto snapshot = db.snapshot();
    QCOMPARE(snapshot.tracks.front().volumeGainDb, std::optional<double>(0.0));
    QVERIFY(snapshot.tracks.front().volumeTagsChecked);
}

void LibraryTest::analyzesVolumeWithProcessingLimit_data() {
    QTest::addColumn<int>("threads");
    QTest::addColumn<bool>("cancel");
    QTest::newRow("one") << 1 << false;
    QTest::newRow("two") << 2 << false;
    QTest::newRow("cancel") << 2 << true;
}

void LibraryTest::analyzesVolumeWithProcessingLimit() {
    QFETCH(int, threads);
    QFETCH(bool, cancel);
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString path = temp.filePath("library.sqlite");
    const QString first = temp.filePath("first.mp3");
    LibraryDatabase db;
    QString error;
    QVERIFY2(db.open(path, &error), qPrintable(error));
    AudioTags tags;
    tags.title = QStringLiteral("Song");
    QVERIFY(db.insertTrack(first, 0, 0, tags));
    QVERIFY(db.insertTrack(temp.filePath("second.mp3"), 0, 0, tags));
    QVERIFY(db.insertTrack(temp.filePath("third.mp3"), 0, 0, tags));

    QSemaphore firstStarted, releaseFirst;
    std::atomic<bool> stalled{false};
    QMutex mutex;
    QSet<QThread*> workers;
    int active = 0;
    int peak = 0;
    LibrarySession session([&](const QString& song, const std::atomic<bool>& cancelled, QString*)
                               -> std::optional<double> {
        {
            QMutexLocker lock(&mutex);
            workers.insert(QThread::currentThread());
            peak = std::max(peak, ++active);
        }
        const auto finished = qScopeGuard([&] {
            QMutexLocker lock(&mutex);
            --active;
        });
        if (threads > 1) {
            if (QDir::fromNativeSeparators(song) == first) {
                firstStarted.release(2);
                if (!releaseFirst.tryAcquire(1, 5000)) stalled = true;
            } else if (!firstStarted.tryAcquire(1, 5000)) {
                stalled = true;
            }
        }
        if (cancelled) return {};
        return -4.0;
    });
    QSignalSpy opened(&session, &LibrarySession::opened);
    session.open(path);
    QCOMPARE(opened.size(), 1);

    QList<int> progress;
    connect(&session, &LibrarySession::progress, this, [&](const QString&, int done, int total) {
        progress << done;
        QCOMPARE(total, 3);
        if (threads == 1 || done != 2) return;
        const auto release = qScopeGuard([&] { releaseFirst.release(); });
        const auto tracks = db.snapshot().tracks;
        QCOMPARE(tracks.size(), 3);
        // The first song is still running while the next two are already saved.
        QVERIFY(!tracks[0].volumeGainDb);
        QCOMPARE(tracks[1].volumeGainDb, std::optional<double>(-4.0));
        QCOMPARE(tracks[2].volumeGainDb, std::optional<double>(-4.0));
        if (cancel) session.requestCancel();
    });
    QSignalSpy analyzed(&session, &LibrarySession::volumeAnalyzed);
    session.analyzeVolume({}, threads);
    QVERIFY2(!stalled, "Volume analysis waited for the first song before saving the next two");
    QCOMPARE(peak, threads);
    QCOMPARE(workers.size(), threads);
    QCOMPARE(progress, (QList<int>{0, 1, 2, 3}));
    QCOMPARE(analyzed.size(), 1);
    const auto result = analyzed.first().at(0).value<ChangeResult>();
    QVERIFY(result.ok);
    QVERIFY(result.warnings.isEmpty());
    QCOMPARE(result.message.contains(QStringLiteral("Analysis stopped.")), cancel);
    const auto tracks = db.snapshot().tracks;
    QCOMPARE(tracks[0].volumeGainDb, cancel ? std::nullopt : std::optional<double>(-4.0));
    QCOMPARE(tracks[1].volumeGainDb, std::optional<double>(-4.0));
    QCOMPARE(tracks[2].volumeGainDb, std::optional<double>(-4.0));
}

void LibraryTest::syncsVolumeInPlace() {
    const QString root = m_tmp.filePath(QStringLiteral("sound-check"));
    QVERIFY(QDir().mkpath(root));
    const QString path = root + QStringLiteral("/measure.mp3");
    const QString title = QStringLiteral("Measure Volume");
    QString error;
    QVERIFY2(makeSong(path, QStringLiteral("libmp3lame"), title, &error), qPrintable(error));
    const QFileInfo original(path);
    const qint64 originalSize = original.size();
    const QDateTime originalModified = original.lastModified();

    const QString mount = root + QStringLiteral("/iPod");
    QVERIFY(QDir().mkpath(mount));
    QVERIFY2(test::createVideoIpod(mount, 1, &error), qPrintable(error));
    const QString libraryPath = root + QStringLiteral("/library.sqlite");
    Library lib(libraryPath);
    QVERIFY2(lib.error.isEmpty(), qPrintable(lib.error));
    ChangeSet files;
    files.addFiles << path;
    QVERIFY(lib.apply(files).ok);

    SyncRig rig(lib, mount);
    QVERIFY(rig.ipod);
    SyncSettings settings;
    settings.mode = SyncMode::Everything;
    lib.session.setSyncSettings(rig.ipod->device.backupKey, rig.ipod->device.name, settings);
    rig.planSync();
    QCOMPARE(rig.plan.add.size(), 1);
    QVERIFY2(rig.sync().ok, qPrintable(rig.result.message));
    QVERIFY(rig.onIpod(title));
    QCOMPARE(rig.onIpod(title)->soundCheck, 0u);
    const quint64 id = rig.onIpod(title)->id;
    const QString copiedPath = rig.onIpod(title)->filePath(mount);

    ChangeResult analysis;
    const auto analyzed = connect(&lib.session, &LibrarySession::volumeAnalyzed, this,
                                  [&](const ChangeResult& r, const SnapshotPtr& s) {
                                      analysis = r;
                                      lib.snapshot = s;
                                  });
    const auto disconnectAnalysis = qScopeGuard([&] { disconnect(analyzed); });
    lib.session.analyzeVolume({});
    QVERIFY2(analysis.ok && analysis.warnings.isEmpty(), qPrintable(analysis.warnings.join(u'\n')));
    const auto gain = lib.find(title)->volumeGainDb;
    QVERIFY(gain.has_value());
    QVERIFY(*gain > 2.0 && *gain < 6.0); // The fixture is a quiet mono sine wave.
    QCOMPARE(QFileInfo(path).size(), originalSize);
    QCOMPARE(QFileInfo(path).lastModified(), originalModified);
    {
        Library reopened(libraryPath);
        QVERIFY2(reopened.error.isEmpty(), qPrintable(reopened.error));
        QCOMPARE(reopened.find(title)->volumeGainDb, gain);
    }

    AddOptions disabled;
    disabled.setSoundCheck = false;
    lib.session.planSync(rig.ipod, disabled);
    QVERIFY(rig.plan.isEmpty());
    rig.planSync();
    QVERIFY(rig.plan.updateFiles.isEmpty());
    QVERIFY(rig.plan.add.isEmpty());
    QCOMPARE(rig.plan.updateInfo.size(), 1);
    QCOMPARE(rig.plan.updateInfo.front().fields.value(TrackField::SoundCheck).toUInt(), soundCheckValue(gain));
    QVERIFY2(rig.sync().ok, qPrintable(rig.result.message));

    rig.device.close();
    rig.device.open(mount);
    QVERIFY(rig.onIpod(title));
    QCOMPARE(rig.onIpod(title)->id, id);
    QCOMPARE(rig.onIpod(title)->filePath(mount), copiedPath);
    QVERIFY(QFileInfo::exists(copiedPath));
    QCOMPARE(rig.onIpod(title)->soundCheck, soundCheckValue(gain));
    rig.planSync();
    QVERIFY(rig.plan.isEmpty());
}

void LibraryTest::syncsToAnIpod() {
    const QString root = m_tmp.filePath(QStringLiteral("sync-e2e"));
    QDir(root).removeRecursively();
    const QString songs = root + QStringLiteral("/Music");
    QVERIFY(QDir().mkpath(songs));
    QString error;
    const struct {
        const char* file;
        const char* codec;
        const char* title;
    } files[] = {{"01 One.mp3", "libmp3lame", "One"},
                 {"02 Two.flac", "flac", "Two"},
                 {"03 Three.m4a", "aac", "Three"},
                 {"04 Four.ogg", "libvorbis", "Four"}};
    for (const auto& f : files) {
        QVERIFY2(makeSong(songs + u'/' + QString::fromLatin1(f.file), QString::fromLatin1(f.codec),
                          QString::fromLatin1(f.title), &error),
                 qPrintable(error));
    }

    Library lib(root + QStringLiteral("/library.sqlite"));
    QVERIFY2(lib.error.isEmpty(), qPrintable(lib.error));
    QVERIFY2(lib.addFolder(songs).ok, qPrintable(lib.scan.message));
    QCOMPARE(lib.snapshot->tracks.size(), 4);

    const QString ipodDir = root + QStringLiteral("/iPod");
    QDir().mkpath(ipodDir);
    QVERIFY2(test::createVideoIpod(ipodDir, 2, &error), qPrintable(error));
    SyncRig rig(lib, ipodDir);
    QVERIFY(rig.ipod);
    QVERIFY2(rig.ipod->device.canWrite, qPrintable(rig.ipod->device.writeBlocker));
    const QString key = rig.ipod->device.backupKey;
    QVERIFY(!key.isEmpty());

    const QString favourites = QStringLiteral("Favourites");
    const QString adopted = QStringLiteral("Road trip");
    const QString renamed = QStringLiteral("Weekend");
    const QString ipodOnly = QStringLiteral("iPod only");
    const quint64 one = lib.find(QStringLiteral("One"))->id;
    const quint64 three = lib.find(QStringLiteral("Three"))->id;
    const quint64 originalIpodTrack = rig.ipod->tracks.front().id;
    ChangeSet libraryLists;
    libraryLists.playlists = {{PlaylistChange::Kind::Create, 0, favourites, {three, one}},
                             {PlaylistChange::Kind::Create, 0, adopted, {}}};
    QVERIFY2(lib.apply(libraryLists).ok, qPrintable(lib.result.message));
    ChangeSet ipodLists;
    ipodLists.playlists = {{PlaylistChange::Kind::Create, 0, adopted, {}},
                          {PlaylistChange::Kind::Create, 0, ipodOnly, {originalIpodTrack}}};
    rig.device.applyChanges(ipodLists, QStringLiteral("Seed test playlists"));
    QVERIFY2(rig.result.ok, qPrintable(rig.result.message));
    QVERIFY(rig.playlist(adopted) && rig.playlist(ipodOnly));
    const quint64 adoptedId = rig.playlist(adopted)->id;
    const quint64 ipodOnlyId = rig.playlist(ipodOnly)->id;
    const auto ipodOnlySongs = rig.titles(*rig.playlist(ipodOnly));

    // A new iPod is Manual: nothing to do.
    rig.planSync();
    QCOMPARE(rig.settings.mode, SyncMode::Manual);
    QVERIFY(rig.plan.isEmpty());
    QCOMPARE(rig.plan.keepUnknown, 2);

    SyncSettings everything;
    everything.mode = SyncMode::Everything;
    lib.session.setSyncSettings(key, rig.ipod->device.name, everything);
    rig.planSync();
    QCOMPARE(rig.plan.add.size(), 4);
    QCOMPARE(rig.job.additions.size(), 4);
    QCOMPARE(rig.plan.playlists.size(), 2);
    using Kind = SyncPlaylistChange::Kind;
    QCOMPARE(rig.plan.playlists[0].kind, Kind::Create);
    QCOMPARE(rig.plan.playlists[1].kind, Kind::Adopt);

    // Stopped while adding the second song: that song finishes, and what
    // was done is kept.
    QMetaObject::Connection stopper =
        QObject::connect(&rig.device, &DeviceSession::progress, [&](const QString& message, int done, int) {
            if (message.startsWith(QStringLiteral("Adding")) && done >= 1) rig.device.requestCancel();
        });
    ChangeResult r = rig.sync(3);
    QObject::disconnect(stopper);
    QVERIFY2(r.ok, qPrintable(r.message));
    QVERIFY2(r.message.contains(QStringLiteral("stopped")), qPrintable(r.message));
    QCOMPARE(rig.ipod->tracks.size(), 4);  // 2 of the iPod's own + 2

    QVERIFY(!rig.playlist(favourites));
    QVERIFY(rig.playlist(adopted));
    QCOMPARE(rig.playlist(adopted)->id, adoptedId);
    QVERIFY(rig.playlist(adopted)->trackIndexes.isEmpty());

    // The next sync carries on.
    rig.planSync();
    QCOMPARE(rig.plan.add.size(), 2);
    r = rig.sync(1);
    QVERIFY2(r.ok, qPrintable(r.message + u'\n' + r.warnings.join(u'\n')));
    QVERIFY2(r.warnings.isEmpty(), qPrintable(r.warnings.join(u'\n')));
    QCOMPARE(rig.saves, 2);  // written after each song
    QCOMPARE(rig.ipod->tracks.size(), 6);
    QVERIFY(rig.onIpod(QStringLiteral("Two")));
    QCOMPARE(rig.onIpod(QStringLiteral("Two"))->fileType, QStringLiteral("Apple Lossless audio file"));

    QVERIFY(rig.playlist(favourites) && rig.playlist(adopted) && rig.playlist(ipodOnly));
    const quint64 favouritesId = rig.playlist(favourites)->id;
    QCOMPARE(rig.titles(*rig.playlist(favourites)), QStringList({QStringLiteral("Three"), QStringLiteral("One")}));
    QCOMPARE(rig.playlist(adopted)->id, adoptedId);
    QVERIFY(rig.playlist(adopted)->trackIndexes.isEmpty());
    QCOMPARE(rig.playlist(ipodOnly)->id, ipodOnlyId);
    QCOMPARE(rig.titles(*rig.playlist(ipodOnly)), ipodOnlySongs);

    // Nothing left to do, and the links survive reopening the iPod.
    rig.device.open(ipodDir);
    rig.planSync();
    QVERIFY2(rig.plan.isEmpty(), qPrintable(QStringLiteral("add %1 info %2 files %3 adopt %4 remove %5 unknown %6")
                                                .arg(rig.plan.add.size())
                                                .arg(rig.plan.updateInfo.size())
                                                .arg(rig.plan.updateFiles.size())
                                                .arg(rig.plan.adopt.size())
                                                .arg(rig.plan.remove.size())
                                                .arg(rig.plan.removeUnknown.size())));

    // A linked track with an unchanged source but no file on the iPod is recopied.
    const auto* oldCopy = rig.onIpod(QStringLiteral("One"));
    QVERIFY(oldCopy && !oldCopy->missing);
    const quint64 oldCopyId = oldCopy->id;
    QVERIFY(QFile::remove(oldCopy->filePath(ipodDir)));
    rig.device.open(ipodDir);
    const auto* missingCopy = rig.onIpod(QStringLiteral("One"));
    QVERIFY(missingCopy && missingCopy->missing);
    rig.planSync();
    QCOMPARE(ids(rig.plan.updateFiles), QList<quint64>({one, oldCopyId}));
    QCOMPARE(rig.plan.bytesToRemove, 0);
    // Recopied in place: the song keeps its id (and so its iPod playlists).
    QVERIFY(!rig.job.removeTracks.contains(oldCopyId));
    QCOMPARE(rig.job.replacements.size(), 1);
    r = rig.sync();
    QVERIFY2(r.ok, qPrintable(r.message));
    QVERIFY2(r.warnings.isEmpty(), qPrintable(r.warnings.join(u'\n')));
    const auto* restored = rig.onIpod(QStringLiteral("One"));
    QVERIFY(restored && !restored->missing && restored->id == oldCopyId);
    rig.planSync();
    QVERIFY(rig.plan.isEmpty());

    // A managed playlist keeps its iPod id when renamed and reordered.
    // A name match after the first sync leaves the iPod-only playlist alone.
    const quint64 libraryListId = lib.playlist(favourites)->id;
    libraryLists.playlists = {{PlaylistChange::Kind::Rename, libraryListId, renamed, {}},
                             {PlaylistChange::Kind::RemoveTracks, libraryListId, {}, {three}},
                             {PlaylistChange::Kind::AddTracks, libraryListId, {}, {three}},
                             {PlaylistChange::Kind::Create, 0, ipodOnly, {one}}};
    QVERIFY2(lib.apply(libraryLists).ok, qPrintable(lib.result.message));
    rig.planSync();
    QCOMPARE(rig.plan.playlists.size(), 2);
    QCOMPARE(rig.plan.playlists[0].kind, Kind::Update);
    QCOMPARE(rig.plan.playlists[1].kind, Kind::Create);
    r = rig.sync();
    QVERIFY2(r.ok, qPrintable(r.message));
    QVERIFY(rig.playlist(renamed));
    QVERIFY(!rig.playlist(favourites));
    QCOMPARE(rig.playlist(renamed)->id, favouritesId);
    QCOMPARE(rig.titles(*rig.playlist(renamed)), QStringList({QStringLiteral("One"), QStringLiteral("Three")}));

    // Deleting one library playlist and switching to Selected removes just
    // the managed copies that are no longer wanted.
    libraryLists.playlists = {{PlaylistChange::Kind::Delete, lib.playlist(adopted)->id, {}, {}}};
    QVERIFY2(lib.apply(libraryLists).ok, qPrintable(lib.result.message));
    // Manual leaves playlists alone, even ones sync made.
    auto manual = everything;
    manual.mode = SyncMode::Manual;
    lib.session.setSyncSettings(key, rig.ipod->device.name, manual);
    rig.planSync();
    QVERIFY(rig.plan.playlists.isEmpty());
    QVERIFY(!rig.plan.retainedPlaylists.isEmpty());
    auto selected = everything;
    selected.mode = SyncMode::Selected;
    selected.playlists = {libraryListId};
    selected.artists = {QStringLiteral("Library Band")};
    lib.session.setSyncSettings(key, rig.ipod->device.name, selected);
    rig.planSync();
    QCOMPARE(rig.plan.playlists.size(), 2);
    for (const auto& change : rig.plan.playlists) QCOMPARE(change.kind, Kind::Remove);
    r = rig.sync();
    QVERIFY2(r.ok, qPrintable(r.message));
    QVERIFY(!rig.playlist(adopted));
    QVERIFY(rig.playlist(ipodOnly));
    QCOMPARE(rig.playlist(ipodOnly)->id, ipodOnlyId);
    QCOMPARE(rig.titles(*rig.playlist(ipodOnly)), ipodOnlySongs);
    rig.planSync();
    QVERIFY(rig.plan.isEmpty());

    // Replacing a file must keep the same song in a device-only playlist.
    const quint64 oneIpodId = rig.onIpod(QStringLiteral("One"))->id;
    const QString oldFile = rig.onIpod(QStringLiteral("One"))->filePath(ipodDir);
    QVERIFY(QFileInfo::exists(oldFile));
    ChangeSet pinSong;
    pinSong.playlists = {{PlaylistChange::Kind::AddTracks, ipodOnlyId, {}, {oneIpodId}}};
    rig.device.applyChanges(pinSong, QStringLiteral("Add song to device-only playlist"));
    QVERIFY2(rig.result.ok, qPrintable(rig.result.message));

    ChangeSet edit;
    TrackEdit e;
    e.trackIds = {lib.find(QStringLiteral("One"))->id};
    e.fields.insert(TrackField::Title, QStringLiteral("One (Remastered)"));
    edit.edits << e;
    // An external edit leaves the source newer than the linked copy.
    QFile changedSource(lib.find(QStringLiteral("One"))->localPath);
    QVERIFY(changedSource.open(QIODevice::ReadWrite));
    QVERIFY(changedSource.setFileTime(changedSource.fileTime(QFileDevice::FileModificationTime).addSecs(-60),
                                      QFileDevice::FileModificationTime));
    changedSource.close();
    QVERIFY(lib.rescan().ok);
    rig.planSync();
    QCOMPARE(rig.plan.updateFiles.size(), 1);
    QVERIFY2(lib.apply(edit).ok, qPrintable(lib.result.message));
    rig.planSync();
    QCOMPARE(rig.plan.updateFiles.size(), 1);
    QVERIFY(rig.plan.add.isEmpty());
    QCOMPARE(rig.job.replacements.size(), 1);
    QVERIFY(rig.job.removeTracks.isEmpty());

    const QString sourcePath = rig.job.replacements.front().path;
    rig.job.replacements.front().path = sourcePath + QStringLiteral(".missing.mp3");
    r = rig.sync();
    QVERIFY2(r.ok, qPrintable(r.message));
    QVERIFY(!r.warnings.isEmpty());
    QCOMPARE(rig.onIpod(QStringLiteral("One"))->id, oneIpodId);
    QVERIFY(QFileInfo::exists(oldFile));
    QVERIFY(rig.titles(*rig.playlist(ipodOnly)).contains(QStringLiteral("One")));

    rig.planSync();
    QCOMPARE(rig.plan.updateFiles.size(), 1);
    stopper = QObject::connect(&rig.device, &DeviceSession::progress,
                               [&](const QString& message, int, int) {
                                   if (message.startsWith(QStringLiteral("Replacing"))) rig.device.requestCancel();
                               });
    r = rig.sync();
    QObject::disconnect(stopper);
    QVERIFY2(r.ok, qPrintable(r.message));
    QVERIFY(r.message.contains(QStringLiteral("stopped")));
    QVERIFY(rig.onIpod(QStringLiteral("One")));
    QVERIFY(QFileInfo::exists(oldFile));

    rig.planSync();
    QCOMPARE(rig.plan.updateFiles.size(), 1);
    r = rig.sync();
    QVERIFY2(r.ok, qPrintable(r.message));
    QCOMPARE(rig.ipod->tracks.size(), 6);
    const Track* remastered = rig.onIpod(QStringLiteral("One (Remastered)"));
    QVERIFY(remastered);
    QCOMPARE(remastered->id, oneIpodId);
    QVERIFY(QFileInfo::exists(remastered->filePath(ipodDir)));
    QVERIFY(!QFileInfo::exists(oldFile));
    QVERIFY(rig.titles(*rig.playlist(ipodOnly)).contains(QStringLiteral("One (Remastered)")));
    QVERIFY(!rig.onIpod(QStringLiteral("One")));
    rig.planSync();
    QVERIFY(rig.plan.isEmpty());

    // Songs that didn't come from the library go only when asked.
    selected.removeUnknown = true;
    lib.session.setSyncSettings(key, rig.ipod->device.name, selected);
    rig.planSync();
    QCOMPARE(rig.plan.removeUnknown.size(), 2);
    r = rig.sync();
    QVERIFY2(r.ok, qPrintable(r.message));
    QCOMPARE(rig.ipod->tracks.size(), 4);

    // Removed from the library: removed from the iPod.
    ChangeSet removal;
    removal.deleteTracks = {lib.find(QStringLiteral("Three"))->id};
    lib.apply(removal);
    rig.planSync();
    QCOMPARE(rig.plan.remove.size(), 1);
    r = rig.sync();
    QVERIFY2(r.ok, qPrintable(r.message));
    QCOMPARE(rig.ipod->tracks.size(), 3);
    QVERIFY(!rig.onIpod(QStringLiteral("Three")));
}

void LibraryTest::songsAddedByHandAreKeptUpToDate() {
    // Manual sync (the default) keeps library songs copied by hand up to date.
    const QString root = m_tmp.filePath(QStringLiteral("sync-manual"));
    QDir(root).removeRecursively();
    QVERIFY(QDir().mkpath(root + QStringLiteral("/Music")));
    QString error;
    QVERIFY2(makeSong(root + QStringLiteral("/Music/01 Hand.mp3"), QStringLiteral("libmp3lame"), QStringLiteral("Hand"),
                      &error),
             qPrintable(error));
    Library lib(root + QStringLiteral("/library.sqlite"));
    QVERIFY(lib.addFolder(root + QStringLiteral("/Music")).ok);
    const QString ipodDir = root + QStringLiteral("/iPod");
    QDir().mkpath(ipodDir);
    QVERIFY2(test::createVideoIpod(ipodDir, 1, &error), qPrintable(error));
    SyncRig rig(lib, ipodDir);

    const Track* hand = lib.find(QStringLiteral("Hand"));
    QVERIFY(hand);
    ChangeSet copy;
    copy.addFiles << hand->localPath;
    copy.addLibraryIds << hand->id;
    rig.saves = 0;
    rig.device.applyChanges(copy, QStringLiteral("test"));
    QVERIFY2(rig.result.ok, qPrintable(rig.result.message));
    QCOMPARE(rig.saves, 1);
    QCOMPARE(rig.ipod->tracks.size(), 2);

    rig.planSync();
    QCOMPARE(rig.settings.mode, SyncMode::Manual);
    QVERIFY(rig.plan.isEmpty());  // linked, and up to date
    QCOMPARE(rig.plan.keepUnknown, 1);
    const auto* original = rig.onIpod(QStringLiteral("Hand"));
    QVERIFY(original);
    const quint64 ipodId = original->id;
    const QString copiedPath = original->filePath(ipodDir);

    ChangeSet edit;
    TrackEdit e;
    e.trackIds = {hand->id};
    e.fields.insert(TrackField::Title, QStringLiteral("Hand (Live)"));
    edit.edits << e;
    QVERIFY2(lib.apply(edit).ok, qPrintable(lib.result.message));
    rig.planSync();
    QVERIFY(rig.plan.updateFiles.isEmpty());
    QCOMPARE(rig.plan.updateInfo.size(), 1);
    QVERIFY(rig.plan.add.isEmpty());
    QVERIFY(rig.plan.remove.isEmpty());
    QVERIFY2(rig.sync().ok, qPrintable(rig.result.message));
    const QString title = QStringLiteral("Hand (Live)");
    QVERIFY(rig.onIpod(title));
    QCOMPARE(rig.ipod->tracks.size(), 2);
    QCOMPARE(rig.onIpod(title)->id, ipodId);
    QCOMPARE(rig.onIpod(title)->filePath(ipodDir), copiedPath);
    rig.planSync();
    QVERIFY(rig.plan.isEmpty());

    const QString cover = root + QStringLiteral("/cover.png");
    QFile image(cover);
    QVERIFY(image.open(QIODevice::WriteOnly));
    QVERIFY(image.write(test::pngData(Qt::red, 200)) > 0);
    image.close();

    e.fields.clear();
    e.artworkFile = cover;
    edit.edits = {e};
    QVERIFY2(lib.apply(edit).ok, qPrintable(lib.result.message));
    rig.planSync();
    QVERIFY(rig.plan.updateFiles.isEmpty());
    QCOMPARE(rig.plan.updateInfo.size(), 1);
    QCOMPARE(rig.plan.updateInfo.front().artworkFromSong, copy.addFiles.front());
    QVERIFY2(rig.sync().ok, qPrintable(rig.result.message));
    QVERIFY2(rig.result.warnings.isEmpty(), qPrintable(rig.result.warnings.join(u'\n')));
    rig.device.open(ipodDir);
    const auto* withArtwork = rig.onIpod(title);
    QVERIFY(withArtwork && withArtwork->hasArtwork);
    QCOMPARE(withArtwork->id, ipodId);
    QCOMPARE(withArtwork->filePath(ipodDir), copiedPath);
    QSignalSpy artwork(&rig.device, &DeviceSession::artworkReady);
    rig.device.requestArtwork(ipodId, 100);
    QCOMPARE(artwork.size(), 1);
    const auto thumbnail = artwork.front().at(1).value<QImage>();
    QVERIFY(!thumbnail.isNull());
    const QColor pixel = thumbnail.pixelColor(thumbnail.width() / 2, thumbnail.height() / 2);
    QVERIFY(pixel.red() > 240 && pixel.green() < 10 && pixel.blue() < 10);
    rig.planSync();
    QVERIFY(rig.plan.isEmpty());

    e.artworkFile.clear();
    e.removeArtwork = true;
    edit.edits = {e};
    QVERIFY2(lib.apply(edit).ok, qPrintable(lib.result.message));
    rig.planSync();
    QVERIFY(rig.plan.updateFiles.isEmpty());
    QCOMPARE(rig.plan.updateInfo.size(), 1);
    QVERIFY2(rig.sync().ok, qPrintable(rig.result.message));
    const auto* withoutArtwork = rig.onIpod(title);
    QVERIFY(withoutArtwork && !withoutArtwork->hasArtwork);
    rig.planSync();
    QVERIFY(rig.plan.isEmpty());
}

void LibraryTest::importsAndSyncsDeviceStats() {
    const QString root = m_tmp.filePath(QStringLiteral("sync-stats"));
    const QString music = root + QStringLiteral("/Music");
    QVERIFY(QDir().mkpath(music));
    const QString title = QStringLiteral("Stats");
    QString error;
    QVERIFY2(makeSong(music + QStringLiteral("/Stats.mp3"), QStringLiteral("libmp3lame"), title, &error),
             qPrintable(error));
    const QString path = root + QStringLiteral("/library.sqlite");
    Library lib(path);
    QVERIFY(lib.addFolder(music).ok);
    const quint64 libraryId = lib.find(title)->id;

    const QString ipodDir = root + QStringLiteral("/iPod");
    QVERIFY(QDir().mkpath(ipodDir));
    QVERIFY2(test::createVideoIpod(ipodDir, 1, &error), qPrintable(error));
    SyncRig rig(lib, ipodDir);
    ChangeSet copy;
    copy.addFiles << lib.find(title)->localPath;
    copy.addLibraryIds << libraryId;
    rig.device.applyChanges(copy, QStringLiteral("test"));
    QVERIFY2(rig.result.ok, qPrintable(rig.result.message));
    QVERIFY(rig.onIpod(title));
    const quint64 ipodId = rig.onIpod(title)->id;
    const QString key = rig.ipod->device.backupKey;
    LibraryDatabase db;
    QVERIFY2(db.open(path, &error), qPrintable(error));
    QCOMPARE(db.syncLinks(key).size(), 1);
    QCOMPARE(db.syncLinks(key).front().playCount, 0);

    const QDateTime played = QDateTime::fromSecsSinceEpoch(1700000000);
    auto changeDevice = [&](int plays, int skips, int rating, const QDateTime& date) {
        std::unique_ptr<Itdb_iTunesDB, decltype(&itdb_free)> device(
            itdb_parse(ipodDir.toUtf8().constData(), nullptr), &itdb_free);
        QVERIFY(device);
        Itdb_Track* track = nullptr;
        for (GList* entry = device->tracks; entry; entry = entry->next) {
            auto* candidate = static_cast<Itdb_Track*>(entry->data);
            if (candidate->dbid == ipodId) track = candidate;
        }
        QVERIFY(track);
        track->playcount = plays;
        track->skipcount = skips;
        track->rating = rating * ITDB_RATING_STEP;
        track->time_played = date.toSecsSinceEpoch();
        QVERIFY(itdb_write(device.get(), nullptr));
        rig.device.open(ipodDir);
    };
    auto rateLibrary = [&](int rating) {
        ChangeSet edit;
        edit.edits.append({{libraryId}, {{TrackField::Rating, rating}}, {}, false});
        QVERIFY(lib.apply(edit).ok);
    };
    QSignalSpy messages(&lib.session, &LibrarySession::deviceStatsMessage);

    // The device alone changed the rating. The first open also imports plays and skips.
    changeDevice(12, 2, 3, played);
    QCOMPARE(lib.find(title)->playCount, 12);
    QCOMPARE(lib.find(title)->skipCount, 2);
    QCOMPARE(lib.find(title)->lastPlayed, played);
    QCOMPARE(lib.find(title)->rating, 3);
    QCOMPARE(messages.size(), 1);
    QVERIFY(messages.front().front().toString().contains(QStringLiteral("12 plays, 2 skips, 1 ratings")));
    const auto afterImport = lib.snapshot;
    rig.device.open(ipodDir);
    QCOMPARE(lib.snapshot.get(), afterImport.get());
    QCOMPARE(messages.size(), 1);

    // A decrease moves the baselines without subtracting from the library totals.
    changeDevice(4, 1, 3, played.addSecs(-100));
    QCOMPARE(lib.find(title)->playCount, 12);
    QCOMPARE(lib.find(title)->skipCount, 2);
    QCOMPARE(lib.find(title)->lastPlayed, played);
    QCOMPARE(db.syncLinks(key).front().playCount, 4);
    QCOMPARE(db.syncLinks(key).front().skipCount, 1);

    // Both ratings changed. The iPod wins, and plays after a decrease count normally.
    rateLibrary(5);
    changeDevice(6, 2, 2, played.addSecs(100));
    QCOMPARE(lib.find(title)->rating, 2);
    QCOMPARE(lib.find(title)->playCount, 14);
    QCOMPARE(lib.find(title)->skipCount, 3);
    QCOMPARE(lib.find(title)->lastPlayed, played.addSecs(100));

    // Planning imports plays even without reopening the iPod.
    ChangeSet play;
    play.edits.append({{ipodId}, {{TrackField::PlayCount, 7}}, {}, false});
    rig.device.applyChanges(play, QStringLiteral("Simulate a play"));
    QVERIFY2(rig.result.ok, qPrintable(rig.result.message));
    QCOMPARE(lib.find(title)->playCount, 14);
    rig.planSync();
    QCOMPARE(lib.find(title)->playCount, 15);

    // The library alone changed the rating. The old baseline remains until the write.
    rateLibrary(4);
    rig.device.open(ipodDir);
    QCOMPARE(lib.find(title)->rating, 4);
    QCOMPARE(db.syncLinks(key).front().rating, 2);
    rig.planSync();
    QVERIFY(rig.plan.updateInfo.isEmpty());
    QCOMPARE(rig.plan.updateStats.size(), 1);
    QVERIFY2(rig.sync().ok, qPrintable(rig.result.message));
    QCOMPARE(db.syncLinks(key).front().playCount, 15);
    QCOMPARE(db.syncLinks(key).front().skipCount, 3);
    QCOMPARE(db.syncLinks(key).front().rating, 4);
    rig.device.open(ipodDir);
    QCOMPARE(rig.onIpod(title)->playCount, 15);
    QCOMPARE(rig.onIpod(title)->skipCount, 3);
    QCOMPARE(rig.onIpod(title)->rating, 4);
    QCOMPARE(lib.find(title)->playCount, 15);
    QCOMPARE(lib.find(title)->skipCount, 3);
    rig.planSync();
    QVERIFY(rig.plan.isEmpty());
}

void LibraryTest::adoptedSongsBringTheirPlaysToTheLibrary() {
    const QString root = m_tmp.filePath(QStringLiteral("sync-adoption-stats"));
    const QString music = root + QStringLiteral("/Music");
    QVERIFY(QDir().mkpath(music));
    const QString title = QStringLiteral("Adopted");
    QString error;
    QVERIFY2(makeSong(music + QStringLiteral("/Adopted.mp3"), QStringLiteral("libmp3lame"), title, &error),
             qPrintable(error));
    const QString path = root + QStringLiteral("/library.sqlite");
    Library lib(path);
    QVERIFY(lib.addFolder(music).ok);

    const QString ipodDir = root + QStringLiteral("/iPod");
    QVERIFY(QDir().mkpath(ipodDir));
    QVERIFY2(test::createVideoIpod(ipodDir, 1, &error), qPrintable(error));
    SyncRig rig(lib, ipodDir);
    ChangeSet copy;
    copy.addFiles << lib.find(title)->localPath;
    rig.device.applyChanges(copy, QStringLiteral("test"));
    QVERIFY2(rig.result.ok, qPrintable(rig.result.message));
    QVERIFY(rig.onIpod(title));
    ChangeSet stats;
    stats.edits.append({{rig.onIpod(title)->id}, {{TrackField::PlayCount, 7}, {TrackField::SkipCount, 2},
                                               {TrackField::Rating, 4}}, {}, false});
    rig.device.applyChanges(stats, QStringLiteral("test"));
    QVERIFY2(rig.result.ok, qPrintable(rig.result.message));
    const QString key = rig.ipod->device.backupKey;
    SyncSettings settings;
    settings.mode = SyncMode::Everything;
    lib.session.setSyncSettings(key, rig.ipod->device.name, settings);
    rig.planSync();
    QCOMPARE(rig.adopted.size(), 1);
    QVERIFY(rig.plan.add.isEmpty());
    // The iPod's plays aren't overwritten by the library's zero.
    QVERIFY(rig.plan.updateStats.isEmpty());

    // Confirm the link before running the device job, as the window does.
    lib.session.recordSyncLinks(key, rig.adopted, {});
    LibraryDatabase db;
    QVERIFY2(db.open(path, &error), qPrintable(error));
    QCOMPARE(db.syncLinks(key).size(), 1);
    QCOMPARE(db.syncLinks(key).front().playCount, 0);
    QCOMPARE(db.syncLinks(key).front().skipCount, 0);
    QCOMPARE(db.syncLinks(key).front().rating, 0);

    // The next import brings the iPod's plays, skips and rating over, once.
    rig.planSync();
    QCOMPARE(lib.find(title)->playCount, 7);
    QCOMPARE(lib.find(title)->skipCount, 2);
    QCOMPARE(lib.find(title)->rating, 4);
    QVERIFY(rig.plan.updateStats.isEmpty());
    rig.planSync();
    QCOMPARE(lib.find(title)->playCount, 7);
    QVERIFY(rig.plan.isEmpty());
}

void LibraryTest::evaluatesSmartRules() {
    IpodSnapshot snapshot;
    auto& tracks = snapshot.tracks;
    tracks.resize(2);
    auto& track = tracks[0];
    track.title = track.album = track.albumArtist = track.artist = QStringLiteral("Blue Sky");
    track.genre = track.composer = track.comment = track.fileType = track.title;
    track.year = track.rating = track.playCount = track.skipCount = track.bitrateKbps = 4;
    track.sampleRate = track.trackNumber = track.discNumber = 4;
    track.lengthMs = 4500;
    track.compilation = true;
    const QDateTime now(QDate(2025, 3, 31), QTime(12, 0));
    track.added = track.lastPlayed = track.lastSkipped = now.addMonths(-1).addSecs(3600);
    tracks[1] = track;
    tracks[1].missing = true;
    using Field = SmartField;
    using Op = SmartOp;
    auto check = [&](const SmartRule& rule, bool expected) {
        SmartRules rules;
        rules.rules = {rule};
        QCOMPARE(evaluateSmartRules(rules, snapshot, now), expected ? QVector<int>{0} : QVector<int>{});
    };
    for (auto field : {Field::Title, Field::Artist, Field::AlbumArtist, Field::Album, Field::Genre,
                       Field::Composer, Field::Comment, Field::Kind}) {
        check({field, Op::Is, QStringLiteral("BLUE SKY")}, true);
        check({field, Op::IsNot, QStringLiteral("BLUE SKY")}, false);
        check({field, Op::Contains, QStringLiteral("ue s")}, true);
        check({field, Op::DoesNotContain, QStringLiteral("ue s")}, false);
        check({field, Op::StartsWith, QStringLiteral("BLUE")}, true);
        check({field, Op::EndsWith, QStringLiteral("SKY")}, true);
    }
    for (auto field : {Field::Year, Field::Rating, Field::PlayCount, Field::SkipCount, Field::Time,
                       Field::Bitrate, Field::SampleRate, Field::TrackNumber, Field::DiscNumber}) {
        check({field, Op::Is, {}, 4}, true);
        check({field, Op::IsNot, {}, 4}, false);
        check({field, Op::GreaterThan, {}, 3}, true);
        check({field, Op::LessThan, {}, 5}, true);
        check({field, Op::InRange, {}, 2, 4}, true);
    }
    for (auto field : {Field::DateAdded, Field::LastPlayed, Field::LastSkipped}) {
        auto day = now.addMonths(-1).toMSecsSinceEpoch();
        check({field, Op::Is, {}, day}, true);
        check({field, Op::IsNot, {}, day}, false);
        check({field, Op::GreaterThan, {}, day}, true);
        check({field, Op::LessThan, {}, now.toMSecsSinceEpoch()}, true);
        check({field, Op::InRange, {}, day, now.toMSecsSinceEpoch()}, true);
        check({field, Op::InTheLast, {}, 1, 0, SmartUnit::Months}, false);
        check({field, Op::NotInTheLast, {}, 4, 0, SmartUnit::Weeks}, true);
        check({field, Op::InTheLast, {}, 31}, true);
    }
    check({Field::Compilation, Op::Is, {}, 1}, true);
    check({Field::Compilation, Op::IsNot, {}, 0}, true);

    snapshot.playlists.append({1, {}, Playlist::Kind::Normal, {0}, {}});
    check({Field::Playlist, Op::Is, {}, 1}, true);
    check({Field::Playlist, Op::IsNot, {}, 1}, false);
    SmartRules cyclic;
    cyclic.rules = {{Field::Playlist, Op::IsNot, {}, 2}};
    snapshot.playlists.append({2, {}, Playlist::Kind::Smart, {}, cyclic});
    evaluateSmartPlaylists(snapshot, now);
    QVERIFY(snapshot.playlists.back().trackIndexes.isEmpty());
    cyclic.matchAll = false;
    cyclic.rules = {{Field::Playlist, Op::IsNot, {}, 3}, {Field::Year, Op::Is, {}, 4}};
    snapshot.playlists[1].rules = cyclic;
    cyclic.rules = {{Field::Playlist, Op::IsNot, {}, 2}};
    snapshot.playlists.append({3, {}, Playlist::Kind::Smart, {}, cyclic});
    evaluateSmartPlaylists(snapshot, now);
    QCOMPARE(snapshot.playlists[1].trackIndexes, QVector<int>{0});
    QVERIFY(snapshot.playlists[2].trackIndexes.isEmpty());
    QCOMPARE(evaluateSmartRules(*snapshot.playlists[2].rules, snapshot, now), QVector<int>{});

    SmartRules jsonRules = *snapshot.playlists[1].rules;
    jsonRules.limit = true;
    jsonRules.limitSort = SmartLimitSort::HighestRating;
    jsonRules.rules.append({Field::DateAdded, Op::InRange, {}, 12345, 1672531200000LL});
    jsonRules.rules.append({Field::Playlist, Op::Is, {}, 9007199254740993LL});
    auto json = smartRulesToJson(jsonRules);
    json.insert(QStringLiteral("futureField"), true);
    QCOMPARE(smartRulesFromJson(json), std::optional(jsonRules));
    json.insert(QStringLiteral("version"), 999);
    QVERIFY(!smartRulesFromJson(json));
}

void LibraryTest::limitsSmartPlaylists() {
    IpodSnapshot snapshot;
    const auto now = QDateTime::currentDateTime();
    auto& tracks = snapshot.tracks;
    tracks.resize(3);
    for (int i = 0; i < 3; ++i) {
        auto& track = tracks[i];
        track.title = track.album = track.artist = track.genre = QString::number(i);
        track.added = track.lastPlayed = now.addDays(-i);
        track.rating = track.playCount = 5 - i;
        track.lengthMs = i ? 30000 : 90000;
        track.sizeBytes = i ? 512 * 1024 : 2 * 1024 * 1024;
    }
    SmartRules rules;
    rules.limit = true;
    rules.limitValue = 1;
    const auto eval = [&] { return evaluateSmartRules(rules, snapshot, now); };
    using Sort = SmartLimitSort;
    for (auto sort : {Sort::Title, Sort::Album, Sort::Artist, Sort::Genre, Sort::HighestRating,
                      Sort::MostRecentlyAdded, Sort::MostRecentlyPlayed, Sort::MostOftenPlayed}) {
        rules.limitSort = sort;
        QCOMPARE(eval(), QVector<int>{0});
    }
    for (auto sort : {Sort::LowestRating, Sort::LeastRecentlyAdded, Sort::LeastRecentlyPlayed, Sort::LeastOftenPlayed}) {
        rules.limitSort = sort;
        QCOMPARE(eval(), QVector<int>{2});
    }
    rules.limitSort = Sort::Title;
    for (auto type : {SmartLimitType::Minutes, SmartLimitType::Hours, SmartLimitType::MB, SmartLimitType::GB}) {
        rules.limitType = type;
        if (type == SmartLimitType::Hours)
            for (auto& track : tracks) track.lengthMs *= 60;
        if (type == SmartLimitType::GB)
            for (auto& track : tracks) track.sizeBytes *= 1024;
        QCOMPARE(eval(), QVector<int>({1, 2}));
    }
    rules.limitType = SmartLimitType::Songs;
    rules.limitSort = Sort::Random;
    tracks.resize(20000);
    for (int i = 0; i < tracks.size(); ++i) tracks[i].artist = QStringLiteral("Test artist %1").arg(i);
    rules.rules = {{SmartField::Artist, SmartOp::Contains, QStringLiteral("ARTIST")}};
    rules.limitValue = 100;
    snapshot.playlists.append({123, {}, Playlist::Kind::Smart, {}, rules});
    snapshot.playlists.append({456, {}, Playlist::Kind::Smart, {}, rules});
    QElapsedTimer timer;
    timer.start();
    evaluateSmartPlaylists(snapshot, now);
    const double perPlaylistMs = timer.nsecsElapsed() / 2e6;
    qInfo() << "20,000 tracks per playlist:" << perPlaylistMs << "ms";
    QVERIFY(perPlaylistMs < 50);
    const auto first = snapshot.playlists[0].trackIndexes;
    QCOMPARE(first.size(), 100);
    QVERIFY(first != snapshot.playlists[1].trackIndexes);
    evaluateSmartPlaylists(snapshot, now);
    QCOMPARE(snapshot.playlists[0].trackIndexes, first);
}

void LibraryTest::migratesSmartPlaylistsFromV5() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath(QStringLiteral("library.sqlite"));
    quint64 id = 0;
    {
        LibraryDatabase db;
        QString error;
        QVERIFY2(db.open(path, &error), qPrintable(error));
        id = db.createPlaylist(QStringLiteral("Regular"));
        QVERIFY(id);
    }
    const auto connection = QStringLiteral("v5-smart-migration");
    const auto cleanup = qScopeGuard([&] { QSqlDatabase::removeDatabase(connection); });
    auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    db.setDatabaseName(path);
    QVERIFY(db.open());
    {
        QSqlQuery q(db);
        QVERIFY(q.exec(QStringLiteral("ALTER TABLE playlists RENAME COLUMN rules_json TO rules")));
        QVERIFY(dropRecentColumns(q));
        QVERIFY(q.exec(QStringLiteral("PRAGMA user_version=5")));
    }
    db.close();
    LibraryDatabase library;
    QString error;
    QVERIFY2(library.open(path, &error), qPrintable(error));
    const auto snapshot = library.snapshot();
    QCOMPARE(snapshot.playlists.back().id, id);
    QVERIFY(snapshot.playlists.back().isEditable());
    const QDir backups(dir.filePath(QStringLiteral("library-backups")));
    const auto files = backups.entryList({QStringLiteral("*.sqlite")}, QDir::Files);
    QCOMPARE(files.size(), 1);
    db.setDatabaseName(backups.filePath(files.front()));
    QVERIFY(db.open());
    QSqlQuery q(db);
    QVERIFY(q.exec(QStringLiteral("PRAGMA user_version")) && q.next());
    QCOMPARE(q.value(0).toInt(), 5);
}

void LibraryTest::changesSmartPlaylists() {
    Library lib(m_tmp.filePath(QStringLiteral("smart-changes/library.sqlite")));
    QVERIFY2(lib.snapshot, qPrintable(lib.error));
    QVERIFY(lib.addFolder(music()).ok);
    SmartRules rules;
    rules.rules = {{SmartField::Title, SmartOp::Is, QStringLiteral("One")}};
    ChangeSet changes;
    changes.playlists = {{PlaylistChange::Kind::Create, 0, QStringLiteral("Smart"), {}, rules}};
    QVERIFY(lib.apply(changes).ok);
    const auto* smart = lib.playlist(QStringLiteral("Smart"));
    QVERIFY(smart && smart->isSmartEditable());
    QCOMPARE(lib.titles(*smart), QStringList{QStringLiteral("One")});
    const auto id = smart->id;
    rules.rules.front().text = QStringLiteral("Two");
    changes.playlists = {{PlaylistChange::Kind::SetRules, id, QStringLiteral("Edited"), {}, rules},
                         {PlaylistChange::Kind::AddTracks, id, {}, {lib.find(QStringLiteral("One"))->id}},
                         {PlaylistChange::Kind::RemoveTracks, id, {}, {lib.find(QStringLiteral("Two"))->id}}};
    const auto result = lib.apply(changes);
    QVERIFY2(result.ok, qPrintable(result.message));
    QCOMPARE(result.warnings.size(), 2);
    smart = lib.playlist(QStringLiteral("Edited"));
    QVERIFY(smart);
    QCOMPARE(smart->id, id);
    QCOMPARE(smart->rules, std::optional(rules));
    QCOMPARE(lib.titles(*smart), QStringList{QStringLiteral("Two")});
}

void LibraryTest::syncsSmartPlaylists() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto songs = dir.filePath(QStringLiteral("Music"));
    QVERIFY(QDir().mkpath(songs));
    QString error;
    QVERIFY2(makeSong(songs + QStringLiteral("/one.mp3"), QStringLiteral("libmp3lame"),
                      QStringLiteral("One"), &error), qPrintable(error));
    Library lib(dir.filePath(QStringLiteral("library.sqlite")));
    QVERIFY(lib.addFolder(songs).ok);
    const auto one = lib.find(QStringLiteral("One"))->id;
    ChangeSet rating;
    rating.edits = {{{one}, {{TrackField::Rating, 4}}, {}, false}};
    QVERIFY(lib.apply(rating).ok);
    const auto normalName = QStringLiteral("Base");
    const auto smartName = QStringLiteral("Smart");
    ChangeSet changes;
    changes.playlists = {{PlaylistChange::Kind::Create, 0, normalName, {one}}};
    QVERIFY(lib.apply(changes).ok);
    const auto base = lib.playlist(normalName)->id;
    SmartRules rules;
    rules.rules = {{SmartField::Playlist, SmartOp::Is, {}, qint64(base)}};
    changes.playlists = {{PlaylistChange::Kind::Create, 0, smartName, {}, rules}};
    QVERIFY(lib.apply(changes).ok);
    const auto smart = lib.playlist(smartName)->id;

    const auto mount = dir.filePath(QStringLiteral("fake"));
    QVERIFY(QDir().mkpath(mount));
    QVERIFY2(test::createVideoIpod(mount, 0, &error), qPrintable(error));
    SyncRig rig(lib, mount);
    QVERIFY(rig.ipod);
    const auto key = rig.ipod->device.backupKey;
    SyncSettings selected;
    selected.mode = SyncMode::Selected;
    selected.playlists = {smart};
    lib.session.setSyncSettings(key, rig.ipod->device.name, selected);
    rig.planSync();
    QCOMPARE(rig.plan.add, QList<quint64>{one});
    QCOMPARE(rig.plan.playlists.size(), 1);
    QVERIFY(!rig.plan.playlists.front().rules);
    QVERIFY(!rig.plan.playlists.front().smartFallbackReason.isEmpty());
    QVERIFY(rig.sync().ok);
    QVERIFY(rig.playlist(smartName)->isEditable());
    QCOMPARE(rig.titles(*rig.playlist(smartName)), QStringList{QStringLiteral("One")});
    const auto previousId = rig.playlist(smartName)->id;

    selected.playlists.append(base);
    lib.session.setSyncSettings(key, rig.ipod->device.name, selected);
    rig.planSync();
    QVERIFY(rig.sync().ok);
    QVERIFY(rig.playlist(smartName)->isSmartEditable());
    QCOMPARE(rig.playlist(smartName)->id, previousId);
    QCOMPARE(quint64(rig.playlist(smartName)->rules->rules.front().value), rig.playlist(normalName)->id);
    QCOMPARE(rig.titles(*rig.playlist(smartName)), QStringList{QStringLiteral("One")});

    SmartRules direct;
    direct.rules = {{SmartField::Title, SmartOp::Is, QStringLiteral("oNe")},
                    {SmartField::Rating, SmartOp::Is, {}, 4},
                    {SmartField::DateAdded, SmartOp::GreaterThan, {}, 1577836800000LL}};
    const auto directName = QStringLiteral("Direct");
    changes.playlists = {{PlaylistChange::Kind::Create, 0, directName, {}, direct}};
    rig.device.applyChanges(changes, QStringLiteral("create smart"));
    QVERIFY2(rig.result.ok, qPrintable(rig.result.message));
    const auto* playlist = rig.playlist(directName);
    QVERIFY(playlist && playlist->isSmartEditable());
    QCOMPARE(playlist->rules, std::optional(direct));
    QCOMPARE(rig.titles(*playlist), QStringList{QStringLiteral("One")});
    direct.rules.front().text = QStringLiteral("Other");
    const auto directId = playlist->id;
    changes.playlists = {{PlaylistChange::Kind::SetRules, directId, {}, {}, direct}};
    rig.device.applyChanges(changes, QStringLiteral("edit smart"));
    QVERIFY(rig.result.ok);
    rig.device.open(mount);
    QCOMPARE(rig.playlist(directName)->rules, std::optional(direct));
    QVERIFY(rig.playlist(directName)->trackIndexes.isEmpty());

    std::unique_ptr<Itdb_iTunesDB, decltype(&itdb_free)> db(itdb_parse(mount.toUtf8().constData(), nullptr), itdb_free);
    QVERIFY(db);
    auto* native = itdb_playlist_by_id(db.get(), previousId);
    QVERIFY(native && native->is_spl && native->splpref.liveupdate);
    itdb_spl_update(native);
    QCOMPARE(native->num, 1);
}

void LibraryTest::groupsSongsIntoAlbums() {
    IpodSnapshot library;
    auto song = [&](quint64 id, const QString& artist, const QString& albumArtist, const QString& album, int year,
                    const QString& folder, bool compilation = false, bool art = false) {
        Track t;
        t.id = id;
        t.artist = artist;
        t.albumArtist = albumArtist;
        t.album = album;
        t.year = year;
        t.localPath = folder + QStringLiteral("/%1.mp3").arg(id);
        t.compilation = compilation;
        t.hasArtwork = art;
        library.tracks.append(t);
    };
    song(1, QStringLiteral("OutKast"), {}, QStringLiteral("Aquemini"), 1998, QStringLiteral("C:/m/a"), false, true);
    song(2, QStringLiteral("OutKast feat. Raekwon"), QStringLiteral("OutKast"), QStringLiteral("Aquemini"), 1998,
         QStringLiteral("C:/m/a"));
    song(3, QStringLiteral("outkast"), {}, QStringLiteral("AQUEMINI"), 0, QStringLiteral("C:/m/b"));
    // Two compilations with the same name stay apart by folder.
    song(4, QStringLiteral("A"), {}, QStringLiteral("Hits"), 2001, QStringLiteral("C:/m/h1"), true);
    song(5, QStringLiteral("B"), QStringLiteral("Various Artists"), QStringLiteral("Hits"), 2001, QStringLiteral("C:/m/h1"), true);
    song(6, QStringLiteral("C"), QStringLiteral("Various Artists"), QStringLiteral("Hits"), 2005, QStringLiteral("C:/m/h2"), true);
    song(7, QStringLiteral("D"), {}, {}, 0, QStringLiteral("C:/m/x"));  // no album: left out
    // Taggers can store the same album artist twice: "A;A".
    song(8, QStringLiteral("Arctic Monkeys"), QStringLiteral("Arctic Monkeys;Arctic Monkeys"), QStringLiteral("AM"), 2013,
         QStringLiteral("C:/m/am"));
    song(9, QStringLiteral("Arctic Monkeys"), QStringLiteral("Arctic Monkeys"), QStringLiteral("AM"), 2013, QStringLiteral("C:/m/am"));

    const auto albums = groupAlbums(library);
    QCOMPARE(albums.size(), 4);  // Aquemini, two "Hits" and AM
    QVERIFY(std::any_of(albums.begin(), albums.end(), [](const AlbumGroup& a) {
        return a.album == QStringLiteral("AM") && a.artist == QStringLiteral("Arctic Monkeys") && a.trackIds.size() == 2;
    }));
    QVERIFY(std::any_of(albums.begin(), albums.end(), [](const AlbumGroup& a) {
        return a.album == QStringLiteral("Aquemini") && a.artist == QStringLiteral("OutKast") &&
               a.trackIds == QList<quint64>({1, 2, 3}) && a.year == 1998 && a.withArtwork == 1 &&
               a.artworkTrackId == 1 && !a.hasArtwork() && !a.missingArtwork() && a.folders.size() == 2;
    }));
    QCOMPARE(std::count_if(albums.begin(), albums.end(), [](const AlbumGroup& a) {
                 return a.artist == QStringLiteral("Various Artists") && a.album == QStringLiteral("Hits");
             }),
             2);
    const QSet<quint64> only{6};
    const auto selected = groupAlbums(library, &only);
    QCOMPARE(selected.size(), 1);
    QCOMPARE(selected.front().year, 2005);
}

QTEST_MAIN(LibraryTest)
#include "tst_library.moc"
