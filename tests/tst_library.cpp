// Tests for the library on the computer: scanning folders, noticing changed
// and missing files, writing tag edits into files, playlists, and keeping the
// library across restarts. Everything happens in a temporary folder.

#include "FakeIpod.h"

#include "library/LibrarySession.h"
#include "media/TagReader.h"

#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>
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
    ChangeResult result;
    QImage artwork;
};

bool makeSong(const QString& path, const QString& codec, const QString& title, QString* error) {
    return test::makeAudio(path,
                           {QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                            QStringLiteral("sine=frequency=440:duration=1"), QStringLiteral("-c:a"), codec,
                            QStringLiteral("-metadata"), QStringLiteral("title=") + title, QStringLiteral("-metadata"),
                            QStringLiteral("artist=Library Band"), QStringLiteral("-metadata"),
                            QStringLiteral("album=Shelf")},
                           error);
}

}  // namespace

class LibraryTest : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase();
    void scansAndNoticesChanges();
    void editsAreWrittenIntoFiles();
    void artworkEdits();
    void playlistsAndRemoval();
    void keptAcrossRestarts();

private:
    QString dbPath() const { return m_tmp.filePath(QStringLiteral("data/library.sqlite")); }
    QString music() const { return m_tmp.filePath(QStringLiteral("Mÿ Music")); }

    QTemporaryDir m_tmp;
};

void LibraryTest::initTestCase() {
    QVERIFY(m_tmp.isValid());
    if (test::ffmpeg().isEmpty()) QSKIP("ffmpeg is needed to make test songs");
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

    // A scan adds it again: it's still in a library folder.
    QCOMPARE(lib.rescan().added, 1);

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

QTEST_MAIN(LibraryTest)
#include "tst_library.moc"
