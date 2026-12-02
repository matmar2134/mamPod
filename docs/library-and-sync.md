# Design: a library on the computer, and syncing it to the iPod

Status: **draft for review**. Nothing here is built yet. Decisions marked **Decision needed** are open questions for the maintainer.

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

- Moving, renaming or "organizing" the user's music files. The library reads files where they are; mamPod never moves them.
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
| `tracks` | One row per music file: path, size, modification time, all tags, length, format, bitrate, sample rate, artwork hash, **rating, play count, skip count, last played, date added**, ReplayGain values |
| `playlists` | Normal and smart playlists; smart playlist rules stored as JSON, using the same fields and operators as the iPod's smart playlist rules |
| `playlist_items` | Ordered songs in normal playlists |
| `devices` | Each iPod seen: serial number, name, model, sync settings, last sync |
| `device_tracks` | For each iPod, which library song is which song on the iPod: iPod track ID, iPod file path, the source file's size and modification time when it was copied, the conversion settings used, and the play count and rating the iPod had after the last sync |

`device_tracks` is the heart of sync. It's how mamPod knows a song on the iPod came from a library file, whether the file has changed since, and which plays and rating changes happened on the iPod since the last sync.

### Scanning

- The user adds folders (for example `Music`). A background scan reads every supported file with TagLib (the same reader used today).
- Re-scans compare size and modification time and only read changed files, so a re-scan of an unchanged 20,000-song library takes seconds.
- Re-scan happens at startup and on demand. Live watching of folders (`QFileSystemWatcher` and its Windows limits) can come later.
- Missing files are marked "missing" (shown greyed out), not deleted, so a disconnected external drive doesn't empty the library.
- Duplicates are detected with the same artist/title/album/length rules the rebuild uses.

### Editing

Tag edits in the library are written **to the files themselves** (TagLib), so other players see them too, and then to the database. Ratings and play counts live only in the database (writing them into files is non-standard and rewrites large files); an export option can come later.

### Interface

- The sidebar gets two sections: **Library** (with its playlists) and **each connected iPod** (with its playlists), like iTunes.
- The song table, search, playback and editing are shared between the two; the table model already works from immutable snapshots, so the library gets its own snapshot type.
- Dragging songs from the library onto an iPod copies them (manual management), which is the first useful step before full sync exists.

## Sync

### What goes on the iPod

Each iPod has sync settings, stored in `devices`:

- **Everything** in the library, or
- **Selected** playlists, artists, albums and genres, or
- **Manual**: nothing automatic, only what the user drags over.

Plus options: convert lossless to ALAC/AAC (today's preference, per iPod), and "only songs that fit" (fill the iPod in a sensible order — playlists first, then highest rated — when everything doesn't fit).

> **Decision needed:** Should a new iPod default to **Manual** (safest, matches today) or **Everything**? Proposal: Manual, with a clear "Sync this iPod with your library…" button that walks through the choice.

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

The preview dialog shows these counts with expandable lists, the space bar, and a **Sync** button. Nothing is written until the user confirms (or, later, if they opt into automatic sync when an iPod is connected).

> **Decision needed:** Should iPod songs that aren't in the library ever be removed by sync? Proposal: never by default; an explicit per-iPod option "Remove songs that aren't in my library", off by default, and the preview lists them first.

### Carrying out the plan

- A sync is a long-running job on the device worker thread, using the existing add/delete/edit code (`DeviceSession`), the conversion cache and the free-space checks.
- **Backup first**, as for every write.
- **Order**: removals first (to free space), then updates, then additions, then playlists.
- **Resumable**: the database is written every 50 songs or 2 minutes (whichever comes first), and `device_tracks` is updated after each write. If the sync is stopped, the cable is pulled, or mamPod crashes, the iPod's database is consistent up to the last write; the next sync simply builds a new plan and does the rest. Files copied after the last write are found by the rebuild logic (orphan files) and either adopted or cleaned up.
- **Cancel** stops after the current song and writes what was done, as adding does today.

### Play counts and ratings back to the library

At the start of every sync (and when an iPod is opened with a library present):

- **Plays**: libgpod merges the iPod's `Play Counts` file into each track's play count; the difference from the count stored in `device_tracks` after the last sync is the number of new plays. That number is added to the library's play count, last played is set to the later date, and the scrobbler export (already built) can be offered first.
- **Skips**: the same way.
- **Ratings**: if the rating on the iPod differs from the one stored after the last sync, the user changed it on the iPod; it wins unless the library rating also changed since, in which case the most recent change wins (the iPod records when).
- Then sync writes the library's values back to the iPod, so both agree, and stores the new baseline in `device_tracks`.

With several iPods, each has its own baseline, so plays from every iPod are counted exactly once.

### Smart playlists

Library smart playlists use the iPod's own rule model (fields such as artist, genre, rating, play count, last played, date added; operators such as is, contains, greater than, in the last; match any/all; limits and sorting). That allows:

- evaluating them in the library (SQL queries built from the rules),
- writing them to the iPod as **live** smart playlists (libgpod already writes smart playlist rules), so the iPod updates them as you listen,
- importing iTunes smart playlists, whose rules use the same format.

### Importing from iTunes

`iTunes Library.xml` (File → Import iTunes Library…):

- Songs: the `Location` file URLs are added to the library (their folders become library folders), with iTunes' **ratings, play counts, skip counts, last played and date added**.
- Playlists: normal playlists, with their order.
- Smart playlists: the `Smart Criteria` blob is the same rule format as on the iPod; parse it with libgpod's rule parser where possible and import what's supported, listing anything that isn't.
- Files that no longer exist are reported, not imported.

M3U/M3U8/PLS playlists import the same way, with fuzzy matching (by path, then file name, then tags) for entries whose paths don't match.

## Building it in stages

Each stage is useful on its own and ships separately.

| Stage | What | Rough size |
| --- | --- | --- |
| 1 | Library database, folder scanning, browse/search/play/edit in the library, drag songs to an iPod | 1–2 weeks |
| 2 | Sync settings per iPod, plan + preview, carrying out the plan, resumable, adopting existing iPod songs | 2 weeks |
| 3 | Play counts, skips and ratings back to the library | 3–5 days |
| 4 | Import from iTunes (songs, playlists, stats) and M3U/PLS | 1 week |
| 5 | Smart playlists in the library and on the iPod, rule editor, iTunes smart playlist import | 1–2 weeks |

Tests for every stage run against fake iPods and generated libraries in temporary folders, like today. Sync is tested with interruptions at every step (fault injection after N songs) to prove it resumes cleanly.

## Risks

- **Large libraries**: scanning and plan building must stay fast at 100,000 songs. SQLite indexes and incremental scans handle this; the song table already copes with 20,000+.
- **Wrong matches when adopting existing iPod songs** could skip copying a song that's actually different. Matching rules require artist and length agreement, the preview lists adopted songs, and the user can choose to re-copy them.
- **Network and external drives** for library folders: files can disappear temporarily; "missing" status instead of deletion covers this.
- **Two-way rating conflicts** are rare but possible; the rule above is simple and predictable, and the preview can show them.

## Open questions

1. Default sync mode for a new iPod: Manual (proposed) or Everything?
2. Should sync ever remove iPod songs that aren't in the library? (Proposed: only with an explicit option, off by default.)
3. Write ratings into files' tags too (for other players), or keep them in mamPod's database only? (Proposed: database only for now.)
4. Automatic sync when an iPod is plugged in: offer it in stage 2, or leave it for later? (Proposed: stage 2, off by default, still showing a short summary.)
