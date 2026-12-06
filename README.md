# mamPod

[![CI](https://github.com/matmar2134/mamPod/actions/workflows/ci.yml/badge.svg)](https://github.com/matmar2134/mamPod/actions/workflows/ci.yml)
[![Release](https://github.com/matmar2134/mamPod/actions/workflows/release.yml/badge.svg)](https://github.com/matmar2134/mamPod/actions/workflows/release.yml)

**A free and open-source iPod manager aiming to be better than iTunes.**

mamPod manages the music, playlists and song info on classic-style iPods (classic, nano, mini, shuffle). It talks to the iPod directly, so you don't need iTunes, Apple Music or Apple Devices. It keeps a music library on your computer and syncs your iPod with it, as iTunes did, but faster and built for iPods first.

> **Status: early development, Windows only.** mamPod hasn't been widely tested yet. It backs up the iPod's database before every change, but keep your own copy of your music too.

![mamPod's album view, with an album open below its row and the playing song in the sidebar](docs/images/albums.png)

<details>
<summary><b>More screenshots</b></summary>

Browsing albums and playing one. Click the small cover to make it large:

![Opening albums and playing one](docs/images/browsing.gif)

Artists, with every album and its songs:

![The Artists view](docs/images/artists.png)

An iPod's summary, with its sync options, backups and storage:

![The iPod summary page](docs/images/ipod-summary.png)

</details>

## Getting started

You need Windows 10 or 11 (64-bit). The iPod must show up as a drive in Windows. No iTunes or drivers are needed.

1. **Download** the latest `mamPod-<version>-windows-x64.msi` from [Releases](https://github.com/matmar2134/mamPod/releases).
2. **Run the installer.** Free code signing through the SignPath Foundation is being set up. Until signed builds ship, Windows may say "Windows protected your PC". Click **More info → Run anyway**. Installing a newer version later replaces the old one and keeps your library.
3. **Add your music** with **File → Add Folder to Library…**.
4. **Plug in your iPod** and select it in the sidebar. To copy music, drag songs onto the iPod or one of its playlists. To sync it with your library, use **Device → Sync Settings…** and then **Sync iPod**.
5. When you're done, click **Eject** and wait for "It is now safe to disconnect your iPod".

The first time you change an iPod, mamPod explains that it backs up the iPod's database first. If the iPod has recorded plays, mamPod also offers to export them for Last.fm or ListenBrainz.

## Everyday tasks

| To... | Do this |
| --- | --- |
| Add music | Drop files or folders onto **Library** or the iPod in the sidebar, or use **File → Add Songs…** (Ctrl+Shift+A) |
| Import an iTunes library or playlist files | Use **File → Import iTunes Library…** for an XML export or **File → Import Playlist…** for M3U, M3U8 and PLS files |
| Copy library songs to an iPod | Drag them onto the iPod or one of its playlists, or use **Edit → Add to iPod**. Formats the iPod can't play are converted. |
| Sync an iPod | **Device → Sync Settings…** to choose what goes on it, then **Sync iPod** to review and confirm |
| Play a song | Double-click it, or press Enter. Space pauses. |
| Edit song info | **F2** on a cell, or **Edit → Song Info…** (Ctrl+I) for several songs and artwork |
| Find missing album covers | **Edit → Find Album Artwork…**: covers from the album folders or online (MusicBrainz and the Cover Art Archive). Click one per album, then **Apply**. |
| Fill in missing tags | **Edit → Look Up Album Info…**: matches albums on MusicBrainz and shows every change before saving it |
| Identify songs with missing tags | Select songs in the library and choose **Edit → Identify by Sound…** in an official release build |
| Rate a song | Click a star in the **Rating** column |
| Make a playlist | **Playlist → New Playlist from Selection…** (Ctrl+Shift+N), or drag songs onto a playlist |
| Make a smart playlist | **Playlist → New Smart Playlist…** (Ctrl+Alt+N): songs that match rules, such as rating, plays or date added. Edit it later with **Edit Smart Playlist…** |
| Remove songs | **Shift+Delete**. Removing from the library keeps the files. Deleting from the iPod deletes them there. |
| Copy songs to the computer | **File → Copy Selected Songs to Computer…** or **Copy All Songs…** |
| Undo a change on the iPod | **Device → Backups…**, pick the backup from before the change, then **Restore…** |
| Change the theme, conversion and library folders | **Edit → Preferences…** |

## Features

- **Library** on your computer: background folder scans, playlists, smart playlists, album art, and tag edits saved to the files.
- **Fix up song info:** find missing album covers and fill in missing tags from MusicBrainz, with every change shown before it's saved.
- **Sync** everything, or selected playlists, artists, albums and genres, with a preview first. Playlists are kept in order, songs not from your library are left alone, and plays and ratings from the iPod come back to the library.
- **Sound Check** evens out volume between songs. Use **Edit → Analyze Volume…** for songs without gain tags, then sync and turn on Sound Check in the iPod's settings.
- **Manage the iPod directly:** add, edit, delete, playlists, artwork, ratings and playback.
- **Smaller iPod copies.** Choose AAC for lossless songs in **Device → Sync Settings…**. The library keeps the originals.
- **Automatic conversion** of FLAC, Ogg, Opus, WMA and more to Apple Lossless or AAC, several songs at a time.
- **Browse by album:** Explore the cover grid, browse by artist or genre, and see recently added albums.
- **Safety:** a backup before every change, one-click restore, and a database rebuild for iPods that show "No Music".
- **Get music off the iPod:** copy songs and playlists to the computer, and export plays for Last.fm or ListenBrainz.

See the [full feature list](docs/features.md).

## Roadmap

Roughly in order. Suggestions are welcome in [Issues](https://github.com/matmar2134/mamPod/issues).

- **Scrobbling:** send plays straight to Last.fm and ListenBrainz.
- **Audiobooks and podcasts,** with bookmarks, chapters and podcast subscriptions.
- **More iPods:** write support for the iPod nano 5th–7th gen and iPod shuffle.
- **A code-signed installer** (in progress through the SignPath Foundation application).
- **macOS and Linux.**

## Device support

| Device | Status |
| --- | --- |
| iPod classic 6th gen | Main test device: everything verified, including on an upgraded 128 GB iPod |
| iPod nano 3rd gen | Second test device: checksum and playlists verified |
| iPod video 5th/5.5th gen | Tested with generated test databases |
| Other iPod classic models, iPod nano 4th gen | Should work (same checksum as the classic 6th gen); untested |
| Older iPods (1st–4th gen, mini, photo, nano 1st/2nd gen) | Should work (no checksum needed); untested |
| iPod nano 5th gen | Read-only unless the iPod has a `HashInfo` file |
| iPod nano 6th/7th gen, iPod shuffle | Read-only |
| iPod touch, iPhone, iPad | Not planned |

From the iPod classic and nano 3rd gen on, Apple signs the iPod's database with a checksum tied to the device. If it's wrong, the iPod shows "No Music". mamPod builds on the open-source community's reverse-engineering work, notably [libgpod](https://sourceforge.net/projects/gtkpod/), to support these models.

## Help

Common problems:

- **"Bad Image … Error status 0xc0e90002" on Windows 11.** Smart App Control blocks apps that aren't code-signed. See [Troubleshooting](docs/troubleshooting.md#installing-and-starting).
- **The iPod shows "No Music" or songs are missing.** Use **Device → Rebuild Database…**.
- **Something looks wrong after a change.** Restore a backup from **Device → Backups…**.

See [Troubleshooting](docs/troubleshooting.md) for more, including where mamPod keeps its data and how to uninstall it completely.

## Why?

Apple has abandoned the iPod. Every model is end-of-life, and the software for managing iPods is getting worse:

- **iTunes is slow,** especially with large libraries or iPods upgraded with SD cards or SSDs.
- **iPod support on Windows is breaking.** After installing Apple's new Music and Devices apps, users report that iTunes loses its sync button, stops recognizing the iPod, or stops syncing play counts back.
- **The interface is dated,** and it was never built around iPods.

## Similar projects

- [iOpenPod](https://therealsavi.github.io/iOpenPod): an open-source, cross-platform iPod manager
- [libgpod](https://sourceforge.net/projects/gtkpod/) / [gtkpod](https://en.wikipedia.org/wiki/Gtkpod): the original open-source iPod database library and Linux app
- [Strawberry](https://www.strawberrymusicplayer.org/): a music player with iPod sync, through a maintained libgpod fork
- [podkit](https://jvgomg.github.io/podkit/similar-projects): keeps a list of related projects

## Contributing

Issues and pull requests are welcome. [Developing mamPod](docs/development.md) covers building, testing, the libgpod patches and releases. The [library and sync design](docs/library-and-sync.md) explains how the library and sync work. Every pull request is built and tested automatically. Please add or update tests in [`tests/`](tests) for changes to how mamPod reads or writes iPods.

## Code signing policy

Free code signing provided by [SignPath.io](https://signpath.io), certificate by [SignPath Foundation](https://signpath.org).

- Committers and reviewers: [matmar2134](https://github.com/matmar2134)
- Approvers: [matmar2134](https://github.com/matmar2134)

Only binaries built by GitHub Actions from this public repository are signed. Each release signing request is approved manually.

### Privacy policy

This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it. mamPod uses the following online features:

- **GitHub update checks.** mamPod requests the latest release and sends its version in the request's user agent. By default, it checks at startup at most once every 24 hours. Turn off **Check for updates automatically** under **Preferences → General → Updates**. **Help → Check for Updates…** still checks on request.
- **MusicBrainz album info.** Opening **Look Up Album Info…** starts a search that sends album titles and, when applicable, artist names. There is no separate switch for this online lookup. To avoid these requests, leave the dialog closed.
- **AcoustID sound identification.** **Identify by Sound…** sends a fingerprint and duration for each selected song that needs a lookup. The audio stays on your computer. mamPod can send the matching recording and release IDs to MusicBrainz to fill in tags. If AcoustID requests a user key, mamPod saves the key in your settings and includes it in future AcoustID requests.
- **MusicBrainz and Cover Art Archive artwork.** **Find Album Artwork…** searches MusicBrainz for album titles and, when applicable, artist names, then sends matching release-group IDs to Cover Art Archive to fetch covers. The search starts when the dialog opens. **Also search online (MusicBrainz and Cover Art Archive)** is on by default and can be turned off in that dialog for future searches.
- **External links.** When you choose a help, release, or MusicBrainz link, mamPod opens the requested page in your browser. MusicBrainz result links include the selected release or release-group ID.

Online lookup requests include the mamPod version in the user agent. The services also receive your IP address as part of the connection. Play history exports for Last.fm and ListenBrainz are saved locally for you to import.

## License

mamPod is free software, licensed under the **GNU General Public License v3.0 or later**. See [LICENSE](LICENSE).

mamPod bundles third-party components under their own licenses, including:
- Qt 6 (used under GPL v3)
- FFmpeg (GPL v3 build)
- Chromaprint (LGPL 2.1, with BSD-licensed kissfft on Windows)
- TagLib
- libgpod
- GLib
- gdk-pixbuf
- libplist
- libxml2
- zlib
- SQLite

Their license texts are in [`licenses/`](licenses). [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) explains how to get their source code.

Copyright (C) 2026 Matt Marana

## Disclaimer

mamPod is an independent project. It is not affiliated with, endorsed by, or sponsored by Apple Inc. iPod, iTunes, and Apple Music are trademarks of Apple Inc., registered in the U.S. and other countries.

---

Developed by Matt Marana
