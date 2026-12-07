# Design: a library on the computer, and syncing it to the iPod

Status: **accepted**. The open questions were decided by the maintainer (see [Decisions](#decisions)). Stages 1–3 are implemented.

## Why

Today mamPod edits the iPod directly: you add files, edit songs and make playlists on the device. That's enough to manage an iPod, but not to replace iTunes. People who use iTunes keep their music on the computer, organize it there, and let the iPod follow. That gives them:

- one place for their music, even when the iPod isn't connected
- an iPod that can be wiped, replaced or swapped without losing anything
- several iPods filled from the same library, each with different contents
- play counts and ratings from the iPod that end up back in the library

This document describes how mamPod gets there without losing what already works: direct editing, backups, and safe writes.

## Goals

1. A **library** on the computer, built from folders you choose, that you can browse, search, play and edit without an iPod.
2. **Sync** that puts a chosen part of the library on an iPod, with a **preview** of exactly what will be added, updated and removed, and how much space it needs, before anything is written.
3. Sync that is **safe to interrupt** and continues where it stopped.
4. **Play counts, skips, ratings and last-played dates** from the iPod written back to the library.
5. **Import from iTunes** (`iTunes Library.xml`): songs, playlists, ratings, play counts, date added, and later smart playlist rules.
6. **Smart playlists** in the library that also work as live smart playlists on the iPod.

### Not goals (for now)

- Renaming or reorganizing music files. The library reads files where they are.
- Streaming, the iTunes Store, podcasts subscriptions (separate item), video sync (later).
- Several separate libraries. One library per Windows user.

## What stays the same

- Direct editing of an iPod keeps working, for people who don't want a library and for quick fixes.
- Every write still goes through `DeviceSession` on the worker thread, with a database backup first.
- The conversion cache (PR #12) is reused, so syncing a converted song to a second iPod doesn't convert it again.

## The library

### Storage

A SQLite database at `%LOCALAPPDATA%\mamPod\library.sqlite` (or under `MAMPOD_DATA_DIR`), through Qt SQL's bundled SQLite driver. SQLite is small, already a dependency of libgpod, handles 100,000+ songs easily, and survives crashes (write-ahead log). The file is backed up automatically before migrations and once a day, keeping the last few copies.

Main tables (simplified):

| Table | Holds |
| --- | --- |
| `folders` | Folders the library watches |
| `excluded_paths` | File paths skipped during library scans after removal |
| `tracks` | One row per music file: path, size, modification time, all tags, length, format, bitrate, sample rate, artwork hash, **rating, play count, skip count, last played, date added**, ReplayGain values |
| `playlists` | Normal and smart playlists; smart playlist rules stored as JSON, using the same fields and operators as the iPod's smart playlist rules |
| `playlist_items` | Ordered songs in normal playlists |
| `devices` | Each iPod seen: serial number, name, model, sync settings, last sync |
| `device_tracks` | For each iPod, which library song is which song on the iPod: iPod track ID, iPod file path, the source file's size and modification time when it was copied, the conversion settings used, and the last recorded play count, skip count, and rating for the iPod |
| `sound_lookup_results`, `sound_lookup_files` | Cached AcoustID results by fingerprint, linked to a file path, size and modification time |

`device_tracks` is the heart of sync. It's how mamPod knows a song on the iPod came from a library file, whether the file has changed since, and which plays and rating changes happened on the iPod since the last sync.

### Scanning

- The user adds folders (for example `Music`). A background scan reads every supported file with TagLib (the same reader used today).
- Re-scans compare size and modification time and only read changed files, so a re-scan of an unchanged 20,000-song library takes seconds.
- Re-scan happens at startup and on demand. Live watching of folders (`QFileSystemWatcher` and its Windows limits) can come later.
- Missing files are marked "missing" (shown greyed out), not deleted, so a disconnected external drive doesn't empty the library.
- **File → Organize Library…** previews moves within each configured library folder. Songs go under the album artist and album, with track numbers in filenames. Compilations go under **Various Artists**, and filename conflicts get numbered suffixes. Only empty source folders are removed, so sidecar files stay in place.
- **Keep library folder organized** in Preferences is off by default. Turn it on to organize files after edits to tags used in the path. Scans and file additions leave paths as they are. Moves preserve the song ID, stats, playlist membership and iPod sync links.
- **Remove from Library** leaves the files on disk and records their paths so future scans skip them. Explicit additions, including file and folder drops and playlist or iTunes imports, can bring those songs back.

### Possible Duplicates

Songs with the same artist and title and lengths within three seconds can appear in **Possible Duplicates**. Two songs on the same album with known track numbers and different disc or track positions do not match each other.

In the library's **Possible Duplicates** list, use **Edit → Remove Extra Copies…** to review each group. You can skip a group or choose a different copy to keep. The extra files go to the Recycle Bin. Listening stats are combined, and playlist entries and iPod links follow the kept copy. Any file that cannot be moved stays in the library.

### Editing

Tag edits in the library are written **to the files themselves** (TagLib), so other players see them too, and then to the database. Ratings and play counts live only in the database (writing them into files is non-standard and rewrites large files); an export option can come later.

### Identifying songs by sound

In an official release, select songs in the library and choose **Edit → Identify by Sound…** or use the song context menu. A scan never starts a lookup. FFmpeg and Chromaprint use up to the first 120 seconds of each selected file to calculate a fingerprint locally. AcoustID receives the fingerprint and full duration. Requests run one at a time, at least 350 ms apart, and back off if the service is busy. MusicBrainz release details follow its separate one-request-per-second limit. You can cancel while the lookup is running.

The library caches matches and no-match results. An unchanged path, size and modification time can reuse the result without decoding the file. A moved file or another copy can reuse it if the fingerprint matches. Check the songs whose suggested title, artist, album, track number and year you want to save, then click **Apply**. Approved changes use the normal tag edit path, including **Keep library folder organized** when enabled.

### Interface

- The sidebar gets two sections: **Library** (with its playlists) and **each connected iPod** (with its playlists), like iTunes.
- The song table, search, playback and editing are shared between the two; the table model already works from immutable snapshots, so the library gets its own snapshot type.
- Album info and artwork lookups use the selected source's snapshot. When applying edits from the iPod, mamPod uses the links in the device_tracks table. Linked songs are edited in the library and pick up the changes on the next sync. iPod-only songs are edited in the iPod database, with a backup before the write.
- Dragging songs from the library onto an iPod copies them (manual management), which is the first useful step before full sync exists.

## Sync

### What goes on the iPod

Each iPod has sync settings, stored in `devices`:

- **Everything** in the library, or
- **Selected** playlists, artists, albums and genres, or
- **Manual**: nothing automatic, only what the user drags over.

Plus options: convert lossless to ALAC/AAC (today's preference, per iPod), and "only songs that fit" (fill the iPod in a sensible order — playlists first, then highest rated — when everything doesn't fit).

> **Decided:** a new iPod defaults to **Manual**, with a clear "Sync this iPod with your library…" button that walks through the choice of Everything or Selected.

### Building the plan

Syncing always starts by building a **plan**, without writing anything:

1. **Wanted** = the library songs the sync settings select.
2. **On the iPod** = the iPod's songs, matched to library songs through `device_tracks`.
3. **Unmatched iPod songs** (copied by iTunes or another tool, or before the library existed) are matched to library songs by artist + title (or artist + album + track number) + similar length — the same rules the rebuild uses — so existing songs are **adopted** instead of copied again.
4. The plan lists:
   - **Add**: wanted songs not on the iPod (with conversion where needed)
   - **Update file**: songs whose library file changed since it was copied (size or modification time)
   - **Update info**: songs whose tags or artwork changed in the library
   - **Remove**: songs on the iPod that came from the library but are no longer wanted
   - **Keep**: songs on the iPod that are *not* from the library. These are never removed unless the user explicitly chooses "remove songs that aren't in my library".
   - **Playlists** to create, update or remove (only playlists that sync manages)
   - **Space**: space needed versus free space, with a warning if it doesn't fit

The preview dialog shows these counts with expandable lists, the space bar, and a **Sync** button. Sync always asks before writing, including when an iPod connects with the option enabled. If the plan removes songs that are outside the library, mamPod opens the full preview.

> **Decided:** never by default. A per-iPod option "Remove songs that aren't in my library", off by default; when it's on, the preview lists those songs first.

### Carrying out the plan

- A sync is a long-running job on the device worker thread, using the existing add/delete/edit code (`DeviceSession`), the conversion cache and the free-space checks.
- **Backup first**, as for every write.
- **Order**: removals first (to free space), then updates, then additions, then playlists.
- **Resumable**: the database is written every 50 songs or 2 minutes (whichever comes first), and `device_tracks` is updated after each write. If the sync is stopped, the cable is pulled, or mamPod crashes, the iPod's database is consistent up to the last write; the next sync simply builds a new plan and does the rest. Files copied after the last write are found by the rebuild logic (orphan files) and either adopted or cleaned up.
- **Cancel** stops after the current song and writes what was done, as adding does today.

### Play counts and ratings back to the library

When an iPod opens with the library loaded, and before planning a sync, mamPod imports stats for songs already linked to the library. libgpod reads the iPod's `Play Counts` file. mamPod adds plays and skips above the last recorded counts and keeps the later last-played date. If a count went down, mamPod records the lower count and adds nothing. Each iPod has its own baseline, so opening it again with the same data adds no plays or skips.

If the iPod rating changed, it wins even if the library rating also changed. If only the library rating changed, sync sends that rating to the iPod. The sync preview lists stats updates separately from tag edits. mamPod records the written values after the iPod database is saved.

Links from 0.1.4 start with a zero baseline, so the first import adds all plays and skips already on the iPod. New copies start with zero counts. Songs that were already on the iPod (copied by iTunes, for example) also start at zero when mamPod links them, so their plays and skips come into the library once, instead of the first sync overwriting them. Their rating counts as changed on the iPod, so it comes into the library too.

### Smart playlists

Library smart playlists use the iPod's rule model for fields such as genre, rating, play count, dates and membership in another playlist. Rules can match any or all conditions, with limits by song count, duration or size. The library evaluates them each time it publishes a snapshot, skips missing songs, and keeps random limits stable for each playlist. Date equality uses the local calendar day. A rule referring back to its own playlist through a cycle never matches.

Schema 6 stores smart rules as versioned JSON. Sync copies the matching songs in Selected mode and writes the rules as a **live** smart playlist. Playlist membership rules use the linked iPod playlist IDs. When a referenced playlist is unavailable on the iPod or references form a cycle, sync copies the evaluated songs to a regular playlist. iPod smart playlists with unsupported rules can still be viewed.

The library stores ratings in stars, track time in seconds, and dates in milliseconds since the Unix epoch. The iPod format uses rating steps of 20, milliseconds for track time, and second-resolution timestamps. Native playlist updates use libgpod's timestamp comparisons and fixed-length months.

### Importing from iTunes

Choose **File → Import iTunes Library…** and select `iTunes Library.xml` or `iTunes Music Library.xml`.

- mamPod reads tags from the music files referenced in the export and adds those files individually. Streams, podcasts, videos and missing files are listed in the import summary.
- For songs already in the library, mamPod matches by path (case-insensitively on Windows). It keeps the higher play and skip counts, the latest last-played date and the earliest date added. It uses the imported track rating when the library song has no rating. iTunes ratings on the 0–100 scale are rounded to the nearest star on mamPod's 0–5 scale.
- Normal playlists retain their song order. Playlists inside folders appear directly in the library. Built-in playlists and folders appear in the skipped list. Supported smart playlists import their rules from the XML export's Smart Info and Smart Criteria data. The import skips the whole playlist when a rule is unsupported, including nested conditions and references to unavailable playlists.
- Re-importing updates the playlists associated with that export, and keeps their current names, so renaming one in mamPod sticks. Playlists you created yourself are never changed.
- Playlist names are unique. An imported playlist whose name is taken gets a number, such as `Mix (2)`, and **New Playlist** and **Rename Playlist** ask for another name.

Choose **File → Import Playlist…** to select one or more M3U, M3U8 or PLS files. mamPod resolves relative paths from each playlist's folder. It tries the library path first, then adds an existing file on disk, then looks for a unique filename match and finally a unique artist and title match from the entry's metadata. The summary lists unmatched entries. Importing the same playlist file again replaces the contents of the playlist created for that file.

Imports run in the background. Stopping an import rolls back its changes.

## Building it in stages

Each stage is useful on its own and ships separately.

| Stage | What | Rough size |
| --- | --- | --- |
| 1 | Library database, folder scanning, browse/search/play/edit in the library, drag songs to an iPod | 1–2 weeks |
| 2 | Implemented. Per-iPod settings, preview, resumable song sync, playlist sync, and an optional prompt on connect | 2 weeks |
| 3 | Implemented. Import plays, skips, ratings and last-played dates, and sync counts and ratings back | 3–5 days |
| 4 | Implemented. Import songs, playlists and stats from iTunes, and import M3U/M3U8/PLS playlists | 1 week |
| 5 | Smart playlists in the library and on the iPod, rule editor, iTunes smart playlist import | Implemented in 0.1.7 |

Tests for every stage run against fake iPods and generated libraries in temporary folders, like today. Sync is tested with interruptions at every step (fault injection after N songs) to prove it resumes cleanly.

## Risks

- **Large libraries**: scanning and plan building must stay fast at 100,000 songs. SQLite indexes and incremental scans handle this; the song table already copes with 20,000+.
- **Wrong matches when adopting existing iPod songs** could skip copying a song that's actually different. Matching rules require artist and length agreement, the preview lists adopted songs, and the user can choose to re-copy them.
- **Network and external drives** for library folders: files can disappear temporarily; "missing" status instead of deletion covers this.

## Decisions

1. **Default sync mode for a new iPod:** Manual, with the option to choose Everything or Selected.
2. **Removing iPod songs that aren't in the library:** off by default, with a per-iPod option to turn it on.
3. **Ratings in file tags:** no; ratings stay in mamPod's database for now.
4. **Automatic sync when an iPod is plugged in:** offered in stage 2 as an option, off by default, still showing a short summary.
