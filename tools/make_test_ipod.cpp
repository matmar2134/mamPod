// Creates a fake iPod folder (iPod_Control + iTunesDB) for testing mamPod
// without a real device. Tracks have database entries only, no audio files.
//
// Usage: make_test_ipod <empty-folder> [track-count]
//
// The fake device is an iPod video (5th gen, model MA444), which needs no
// database checksum, so the database can be written without hardware.

#include <itdb.h>

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

const char* const kArtists[] = {"Aurora Lane", "The Night Shifts", "Kofi Mensah", "Bluebird Static", "Mira Holt",
                                "Échelon",     "Dust & Daylight",  "Saturn Valley"};
const char* const kGenres[] = {"Rock", "Electronic", "Jazz", "Indie", "Hip-Hop", "Classical"};

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <empty-folder> [track-count]\n", argv[0]);
        return 2;
    }
    const char* mountpoint = argv[1];
    const int count = argc > 2 ? std::atoi(argv[2]) : 500;

    GError* error = nullptr;
    if (!itdb_init_ipod(mountpoint, "MA444", "Test iPod", &error)) {
        std::fprintf(stderr, "itdb_init_ipod failed: %s\n", error ? error->message : "unknown");
        return 1;
    }

    Itdb_iTunesDB* db = itdb_parse(mountpoint, &error);
    if (!db) {
        std::fprintf(stderr, "itdb_parse failed: %s\n", error ? error->message : "unknown");
        return 1;
    }
    Itdb_Playlist* mpl = itdb_playlist_mpl(db);
    Itdb_Playlist* favourites = itdb_playlist_new("Favourites", FALSE);
    itdb_playlist_add(db, favourites, -1);

    for (int i = 0; i < count; ++i) {
        Itdb_Track* t = itdb_track_new();
        const int albumNo = i / 12;
        t->title = g_strdup_printf("Track %d", i + 1);
        t->artist = g_strdup(kArtists[albumNo % 8]);
        t->album = g_strdup_printf("Album %d", albumNo + 1);
        t->albumartist = g_strdup(t->artist);
        t->genre = g_strdup(kGenres[albumNo % 6]);
        t->filetype = g_strdup(i % 3 ? "MPEG audio file" : "AAC audio file");
        t->ipod_path = g_strdup_printf(":iPod_Control:Music:F%02d:TEST%04d.mp3", i % 20, i);
        t->track_nr = i % 12 + 1;
        t->year = 1990 + albumNo % 35;
        t->tracklen = 150000 + (i * 7919) % 240000;
        t->bitrate = 256;
        t->samplerate = 44100;
        t->size = static_cast<guint32>(t->tracklen / 1000 * 32000);
        t->playcount = static_cast<guint32>((i * 31) % 50);
        t->rating = static_cast<guint32>(i % 6) * ITDB_RATING_STEP;
        t->time_added = 1700000000 + i * 3600;
        t->mediatype = ITDB_MEDIATYPE_AUDIO;
        itdb_track_add(db, t, -1);
        itdb_playlist_add_track(mpl, t, -1);
        if (t->rating >= 4 * ITDB_RATING_STEP) itdb_playlist_add_track(favourites, t, -1);
    }

    if (!itdb_write(db, &error)) {
        std::fprintf(stderr, "itdb_write failed: %s\n", error ? error->message : "unknown");
        itdb_free(db);
        return 1;
    }
    std::printf("Wrote %d tracks to %s\n", count, mountpoint);
    itdb_free(db);
    return 0;
}
