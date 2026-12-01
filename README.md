# mamPod

A free and open-source iPod manager for Windows, macOS, and Linux. Use it instead of iTunes.

> **Status: pre-alpha / planning.** Nothing is usable yet. This document describes what mamPod is meant to become.

## What is mamPod?

mamPod manages the music, playlists, metadata, and other media on classic-style iPods. It talks to the device directly, so you don't need iTunes, the Apple Music app, or the Apple Devices app. It focuses on iPods (classic, nano, mini, shuffle) and not on iPhones, iPads, or the iPod touch.

## Why?

Apple has abandoned the iPod. Every model is end-of-life and gets no firmware updates. The desktop software for managing iPods is in maintenance mode, getting worse, or being replaced:

- **iTunes is slow.** Launching it, importing playlists, and syncing all take a long time, especially with large libraries or with iPods modded with SD cards or SSDs.
- **iPod support on Windows is breaking.** Apple is moving Windows users to separate Apple Music and Apple Devices apps. Users report that after installing them, iTunes loses its sync button or stops recognizing the iPod, and that play counts no longer sync back.
- **The interface is dated.** iTunes was never designed around iPods, and its interface has barely changed for iPod users in years.

mamPod aims to be fast, modern, and built for iPods first.

## Planned features

### Library and sync
- Import an existing iTunes library (`iTunes Library.xml`), including playlists, smart playlist rules, ratings, and play counts
- Import playlists (M3U/M3U8/PLS) and fuzzy-match their entries against your library
- Add, remove, and manage content on the iPod, with automatic sync or manual management
- Sync preview: see exactly what will be added and removed, and how much space it needs, before anything is written
- Resumable syncs, so an interrupted sync or pulled cable doesn't corrupt the iPod
- Smart playlists
- Duplicate detection

### Device data written back to your library
- Play counts, ratings, skips, and last-played dates go from the iPod back to your library
- Last.fm / ListenBrainz scrobbling of plays logged on the iPod
- Import On-The-Go playlists created on the device

### Device management
- View and edit details of connected iPods (name, capacity, model, firmware, serial)
- Back up the iPod database automatically before every write
- Rebuild the database from the files already on the iPod to recover from corruption or "No Music"
- Safe eject
- Detect and explain FAT32 (Windows) vs. HFS+ (Mac) formatting
- Support for high-capacity modded iPods (iFlash, SD, and SSD conversions) with very large libraries

### Metadata and artwork
- Batch editing for songs, albums, and artists
- Full control over album art, written to the iPod's artwork database in each model's native sizes
- Look up missing metadata and artwork (MusicBrainz, AcoustID fingerprinting, Cover Art Archive, Discogs)

### Formats and conversion
- Convert formats the iPod can't play (FLAC, OGG/Vorbis, Opus, WMA, etc.) automatically during sync
- Choose the output format: ALAC (lossless) or AAC at a chosen bitrate
- Cache converted files, so files aren't re-encoded on every sync
- Convert ReplayGain to Sound Check, and keep gapless playback data
- Convert video to formats compatible with iPods that can play video

### Media types
- Music, audiobooks, podcasts, and video
- Bookmarks and chapters for audiobooks
- Podcast subscriptions via RSS, with automatic download and sync

### Playback and files
- Play from your source library or straight from the iPod's storage
- Handle paths correctly on every OS: Windows and Unix-style paths, case-sensitive file systems, and libraries on network or shared drives (SMB/NFS)

### Interface
- Fast startup and responsive browsing with large libraries
- Themes

## Device support

| Device | Status |
| --- | --- |
| iPod classic 6th gen (80 GB, MB147LL, firmware 1.1.2) | Primary test device |
| Other iPod classic / iPod video models | Planned |
| iPod nano, mini, shuffle | Planned; support will vary by model |
| iPod touch, iPhone, iPad | Not planned |

Starting with the iPod classic 6th gen and the iPod nano 3rd gen, Apple signs the iPod's database with a checksum tied to the device. If the checksum is wrong, the iPod shows "No Music." mamPod builds on the open-source community's reverse-engineering work (notably [libgpod](https://sourceforge.net/projects/gtkpod/)) to support these models.

## Tech stack

The application language and UI framework are still to be decided. The core dependencies are:

- **[libgpod](https://github.com/strawberrymusicplayer/strawberry-libgpod)** (Strawberry's maintained fork) for reading and writing the iPod's database (iTunesDB), artwork database (ArtworkDB), and the device checksums (hash58/hash72)
- **[FFmpeg](https://ffmpeg.org/)**, bundled with mamPod, for audio and video conversion, built as GPL v3 (`--enable-gpl --enable-version3`) with x264 for H.264 video. It is never built with `--enable-nonfree`.

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for every bundled component and its license.

## Similar projects

mamPod isn't the only effort in this space, and it benefits from the work of others:

- [iOpenPod](https://therealsavi.github.io/iOpenPod): open-source, cross-platform iPod manager
- [libgpod](https://sourceforge.net/projects/gtkpod/) / [gtkpod](https://en.wikipedia.org/wiki/Gtkpod): the original open-source iPod database library and Linux GUI
- [Strawberry](https://www.strawberrymusicplayer.org/): music player with iPod sync through a maintained libgpod fork
- [podkit](https://jvgomg.github.io/podkit/similar-projects): keeps a list of related projects

## Building

Instructions will be added once development begins.

## Contributing

Contribution guidelines will be added once the project has a codebase. Issues and ideas are welcome in the meantime.

## License

mamPod is free software, licensed under the **GNU General Public License v3.0 or later**. See [LICENSE](LICENSE).

mamPod bundles third-party components under their own licenses, all compatible with the GPL v3: FFmpeg (GPL v3 build), x264 (GPL v2+), libgpod, GLib and gdk-pixbuf (LGPL v2.1+), zlib, and SQLite (public domain). Their license texts are in [`licenses/`](licenses), and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) explains how source code for each one is provided with every release.

Copyright (C) 2026 Matt Marana

## Disclaimer

mamPod is an independent project. It is not affiliated with, endorsed by, or sponsored by Apple Inc. iPod, iTunes, and Apple Music are trademarks of Apple Inc., registered in the U.S. and other countries.

---

Developed by Matt Marana
