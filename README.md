# mamPod

[![CI](https://github.com/matmar2134/mamPod/actions/workflows/ci.yml/badge.svg)](https://github.com/matmar2134/mamPod/actions/workflows/ci.yml)
[![Release](https://github.com/matmar2134/mamPod/actions/workflows/release.yml/badge.svg)](https://github.com/matmar2134/mamPod/actions/workflows/release.yml)

A free and open-source iPod manager for Windows, macOS, and Linux. Use it instead of iTunes.

> **Status: early development, Windows only.** mamPod can browse, play, edit and add music on an iPod, but it is not yet tested widely. It backs up the iPod's database before every change. Keep your own copy of your music too.

## Getting started (Windows)

You need Windows 10 or 11 (64-bit). To manage an iPod, it must appear as a drive in Windows. You don't need iTunes, the Apple Devices app or any drivers.

1. **Download** the latest `mamPod-<version>-windows-x64.msi` from [Releases](https://github.com/matmar2134/mamPod/releases). The installer is about 35 MB. Use a numbered release for everyday use. The **Staging** pre-release is the newest test build.
2. **Run the installer.** mamPod is not code-signed yet, so Windows may show "Windows protected your PC". Click **More info → Run anyway**. The installer puts mamPod in Program Files with everything it needs (nothing else to install), adds it to the Start menu, and can be removed from **Settings → Apps**. On Windows 11, if you get a "Bad Image" error, see [Troubleshooting](#troubleshooting).
3. **Start mamPod** from the Start menu.
4. **Add your music.** Choose **File → Add Folder to Library…**. Select **Library** in the sidebar to browse, search or play songs as they appear during the scan.
5. **Plug in your iPod when you want to use it.** Select its name in the sidebar to see its songs, playlists and details. To copy music from your library, drag songs onto the iPod or one of its playlists.

### Your first change

The first time you change an iPod (add songs, edit, make a playlist), mamPod explains that it backs up the iPod's database first. If your iPod has recorded plays since it was last synced, mamPod also offers to export them for Last.fm or ListenBrainz before they are merged into the play counts.

When you are done, click **Eject** and wait for "It is now safe to disconnect your iPod" before unplugging.

### Everyday tasks

| To... | Do this |
| --- | --- |
| Add music | Drop files or folders onto **Library** or the iPod in the sidebar. **File → Add Songs…** (Ctrl+Shift+A) adds songs to the selected source. |
| Manage library folders | Open **Edit → Preferences… → Library Folders** to add or remove folders and rescan. |
| Copy library songs to an iPod | Drag them onto the iPod or one of its playlists, or select them and use **Edit → Add to iPod**. mamPod converts formats the iPod cannot play. |
| Sync an iPod with your library | Open **Device → Sync Settings…** to choose what goes on the iPod. Sync copies your chosen playlists in order. Click **Sync iPod** to review changes and space before confirming. You can also ask mamPod to offer to sync when that iPod connects. |
| Play a song | Double-click it, or select it and press Enter. Space pauses. |
| Edit song info | Press **F2** on a cell or click it again once selected. Right-click the column header to show more fields. For batch edits and artwork, use **Edit → Song Info…** (Ctrl+I). |
| Rate a song | Click a star in the **Rating** column. Click the current star again to clear the rating. |
| Rename the iPod | **Device → Rename iPod…** |
| Make a playlist | **Playlist → New Playlist from Selection…** (Ctrl+Shift+N), or drag songs onto a playlist |
| Remove songs | Press **Shift+Delete**. **Remove from Library** keeps the files on your computer. **Delete from iPod** deletes the files from the iPod. Delete alone removes songs from the current playlist. |
| Copy songs to the computer | **File → Copy Selected Songs to Computer…** or **Copy All Songs…** |
| Undo a change | **Device → Backups…**, pick the backup from before the change, **Restore…** |
| Change conversion speed | Open **Edit → Preferences… → Convert songs**. **Automatic** uses one conversion per physical core. You can choose from 1 up to the number of processor threads. Preferences shows the core count and the thread count if it differs. |
| Clear converted copies | In **Edit → Preferences…**, click **Clear** beside **Keep converted files**. The default limit is 5 GB. |
| Change the theme | **Edit → Preferences…** |

### Troubleshooting

- **"Bad Image … libwinpthread-1.dll (or another DLL) is either not designed to run on Windows … Error status 0xc0e90002".** The files are fine: this is Windows 11's **Smart App Control** refusing to load files that aren't code-signed, which mamPod's aren't yet. Smart App Control has no per-app exception. To run mamPod, open **Windows Security → App & browser control → Smart App Control settings** and turn it **Off**. Note that this lowers Windows' protection against unknown apps for every program, not just mamPod.
- **mamPod says the iPod appears to be formatted for Mac.** Windows can't read HFS+. Restore the iPod with iTunes or Apple Devices on Windows to use it there. Restoring **erases everything on the iPod**. Copy your music off it on a Mac first.
- **The iPod doesn't appear.** Check for it in File Explorer or try another USB port or cable.
- **"Read-only: …" in the bottom-right corner.** mamPod shows why it won't change this iPod, for example a model it can't sign the database for yet. Browsing, playback and copying songs off still work.
- **Over Remote Desktop the iPod shows "Unknown model", no album art, and is read-only.** Windows doesn't let programs in a Remote Desktop session read the iPod's device details. Open mamPod once while signed in at the computer itself, with the iPod connected. mamPod then remembers that iPod and works with it normally over Remote Desktop too.
- **Something looks wrong after a change made with mamPod.** Open **Device → Backups…**, choose the backup from before the change, and click **Restore…**.
- **The iPod shows "No Music", mamPod says it can't read the database, or songs are missing but the iPod is still full.** The music files are usually still on the iPod; only its database is damaged or out of date. Choose **Device → Rebuild Database…**. mamPod first shows what it found and what it will do, then backs up the old database and rebuilds it from the files:
  - If the database can still be read, it adds songs that are on the iPod but missing from the list, and removes entries whose file is gone. Playlists, play counts and ratings are kept.
  - If it can't be read, mamPod builds a new one. Song details and artwork come from the files' own tags; playlists, play counts and ratings can't be recovered.
- **"mamPod is already running."** Only one copy runs at a time, so two copies can't change the same iPod at once. Look for it in the taskbar.
- **Library songs are greyed out.** mamPod could not find their files. Reconnect the drive or put the files back, then rescan under **Edit → Preferences… → Library Folders**.
- **I'd rather not install anything.** Download the `.zip` from the same release instead, unzip it anywhere and run `mamPod\mamPod.exe`. Keep the files together: `mamPod.exe` needs the DLLs next to it. To remove it, delete the folder.

### Data and uninstalling

mamPod keeps its data in `%LOCALAPPDATA%\mamPod`.

- `library.sqlite` holds the library, its playlists and ratings.
- `library-backups` keeps the last five copies of the library database. mamPod makes a copy once a day when it opens the library and before database upgrades.
- `backups` holds iPod database backups, one folder per iPod.
- `devices` remembers each iPod's device details (model and artwork formats), so it is recognized over Remote Desktop.
- `conversions` holds converted copies. Use **Clear** beside **Keep converted files** in Preferences to free that space.

Uninstall from **Settings → Apps**. To remove the saved data and preferences too, delete `%LOCALAPPDATA%\mamPod` and the registry key `HKEY_CURRENT_USER\Software\mamPod`.

## What is mamPod?

mamPod manages the music, playlists, metadata, and other media on classic-style iPods. It talks to the device directly, so you don't need iTunes, the Apple Music app, or the Apple Devices app. It focuses on iPods (classic, nano, mini, shuffle) and not on iPhones, iPads, or the iPod touch.

## Why?

Apple has abandoned the iPod. Every model is end-of-life and gets no firmware updates. The desktop software for managing iPods is in maintenance mode, getting worse, or being replaced:

- **iTunes is slow.** Launching it, importing playlists, and syncing all take a long time, especially with large libraries or with iPods modded with SD cards or SSDs.
- **iPod support on Windows is breaking.** Apple is moving Windows users to separate Apple Music and Apple Devices apps. Users report that after installing them, iTunes loses its sync button or stops recognizing the iPod, and that play counts no longer sync back.
- **The interface is dated.** iTunes was never designed around iPods, and its interface has barely changed for iPod users in years.

mamPod aims to be fast, modern, and built for iPods first.

## Implemented

### Music library
- Browse, search, play and edit music on your computer, with playlists and album art
- Add library folders and scan them in the background. Songs appear as the scan runs. Rescans read new and changed files and keep missing songs visible in grey.
- Edits to song tags are saved in the music files. Library ratings stay in mamPod's database. Removing songs from the library leaves their files on disk.
- Copy library songs to the iPod or one of its playlists from the sidebar or Edit menu
- Sync songs to an iPod on demand. Manual keeps songs you added yourself up to date. You can also sync the whole library or choose songs by playlist, artist, album, or genre.
- Preview sync changes and check the space needed before confirming. Sync saves in batches, so you can stop and run it again later.
- Opening an iPod imports new plays, skips, ratings, and last-played dates for linked songs. Sync can send the library counts and ratings back to the iPod.
- Keep songs outside your library by default. You can choose to remove them when syncing the whole library or selected songs.

### Device
- Detects iPods automatically when they are plugged in, and supports several at once
- Detects iPods that appear to be Mac-formatted and explains how to restore them for Windows
- Shows the iPod's name, model, generation, model number, firmware, serial number, capacity and free space, including real capacity on iPods with upgraded storage
- Renames the iPod from the Device menu
- Identifies iPods whose `SysInfo` file is empty by reading the device information directly over USB (Windows, read-only, no administrator rights), and remembers them so the iPod is still recognized over Remote Desktop
- Signs the database with the device-specific checksum that the iPod classic and nano 3G/4G require (hash58). Verified against a real iPod classic 6G.
- Safe eject (Windows)
- Opens a copied `iPod_Control` folder, such as a backup, as if it were an iPod
- **Rebuild the database** from the music files on the iPod, to recover from "No Music", a damaged database, or songs that take up space but don't show. It previews what it will change first, keeps playlists and play counts when the old database can still be read, and backs up the old database.

### Browsing and playback
- Fast, sortable, searchable song table that handles libraries of 20,000+ songs. Sorting by artist keeps albums together in track order, with natural number ordering.
- Playlists, smart playlists and the podcasts list in a sidebar
- Shows On-The-Go playlists in the sidebar and saves them as regular playlists on the next database write
- Album art for the selected or playing song
- Plays songs directly from the iPod, with play/pause, previous/next, seeking and volume
- Lists possible duplicates (same artist and title, similar length)

### Managing music on the iPod
- **Add songs** by menu or by dragging files and folders onto the window. Tags and embedded cover art are read automatically, and songs already on the iPod are skipped.
- **Automatic conversion** of formats the iPod cannot play (FLAC, Ogg Vorbis, Opus, WMA, APE, WavPack, ...) to Apple Lossless or AAC, and of hi-res files (above 48 kHz) to iPod-compatible files
- A smaller Windows installer (about 35 MB, down from about 79 MB) with FFmpeg built for mamPod's conversion and playback formats
- **Edit song info** for one song or many at once: title, artist, album artist, album, genre, composer, comment, year, track/disc numbers, rating, compilation flag and artwork. With several songs selected, only the fields you change are applied.
- **Edit song info in the table** with F2, including text, year, track and disc numbers, and rating
- **Delete songs** from the iPod, including their files and playlist entries
- **Playlists**: create (empty or from a selection), rename, delete, add songs (by menu or drag and drop) and remove songs
- **Automatic database backup before every change.** Backups are incremental (unchanged files are hard-linked), and any backup can be restored from **Device → Backups**.
- Stopping a long add operation partway keeps everything added so far
- **Converted files are kept** (up to 5 GB by default, set in **Edit → Preferences…**), so a song added again, to another iPod or after deleting it, doesn't have to be converted again
- **Several songs are converted at once**, one per physical core by default. **Edit → Preferences… → Convert songs** sets how many.

### Getting music and data off the iPod
- Copy selected songs, or the whole iPod, to a folder on the computer, organized as `Artist/Album/01 Title.ext`
- Export playlists as `.m3u8` files, with their songs
- Export plays recorded on the iPod as a `.scrobbler.log` file for Last.fm or ListenBrainz. mamPod offers to do this before a change would merge those plays into the total play counts.

### Interface
- Clickable stars in the Rating column. The song list keeps its selection and scroll position after edits.
- Light, dark or system theme, with a choice of accent color
- Preferences for the conversion format (Apple Lossless or AAC), AAC quality and duplicate skipping
- Windows installer (MSI)

## Planned

### Library and sync
The [library and sync design](docs/library-and-sync.md#building-it-in-stages) describes the remaining stages.

- Automatic sync when you connect an iPod, if enabled
- Copy library playlists to the iPod and keep their song order in sync
- Import an existing iTunes library (`iTunes Library.xml`), including playlists, smart playlist rules, ratings, and play counts
- Import playlists (M3U/M3U8/PLS) and fuzzy-match their entries against your library
- Creating and editing smart playlists

### Device data written back to your library
- Direct Last.fm / ListenBrainz scrobbling (today: `.scrobbler.log` export)

### Device management
- Writing to the iPod nano 5G/6G/7G and iPod shuffle (read-only for now)

### Metadata and artwork
- Look up missing metadata and artwork (MusicBrainz, AcoustID fingerprinting, Cover Art Archive, Discogs)

### Formats and conversion
- Convert ReplayGain to Sound Check, and keep gapless playback data
- Convert video to formats compatible with iPods that can play video

### Media types
- Audiobooks, podcasts, and video, with bookmarks and chapters for audiobooks
- Podcast subscriptions via RSS, with automatic download and sync

### Files and platforms
- macOS and Linux
- Handle paths correctly on every OS: Windows and Unix-style paths, case-sensitive file systems, and libraries on network or shared drives (SMB/NFS)

## Device support

| Device | Status |
| --- | --- |
| iPod classic 6th gen (MB147LL, firmware 1.1.2, upgraded to 128 GB) | Primary test device: reading, playback, adding, editing, playlists, artwork and restore verified |
| iPod nano 3rd gen (MA978, firmware 1.1.3) | Second test device: checksum verified, playlists written |
| iPod video 5th/5.5th gen | Tested with generated test databases |
| Other iPod classic models, iPod nano 4th gen | Should work (same checksum as the 6th gen); untested |
| Older iPods (1st–4th gen, mini, photo, nano 1st/2nd gen) | Should work (no checksum); untested |
| iPod nano 5th gen | Read-only unless the iPod has a `HashInfo` file |
| iPod nano 6th/7th gen, iPod shuffle | Read-only |
| iPod touch, iPhone, iPad | Not planned |

Starting with the iPod classic 6th gen and the iPod nano 3rd gen, Apple signs the iPod's database with a checksum tied to the device. If the checksum is wrong, the iPod shows "No Music." mamPod builds on the open-source community's reverse-engineering work (notably [libgpod](https://sourceforge.net/projects/gtkpod/)) to support these models.

## Tech stack

mamPod is written in **C++20** with **Qt 6 (Widgets)** and built with CMake. The core dependencies are:

- **[libgpod](https://github.com/strawberrymusicplayer/strawberry-libgpod)** (Strawberry's maintained fork) for reading and writing the iPod's database (iTunesDB), artwork database (ArtworkDB), and the device checksums (hash58/hash72)
- **[FFmpeg](https://ffmpeg.org/)** for audio conversion to Apple Lossless and AAC, and playback through Qt Multimedia. The Windows package builds a pinned FFmpeg release under GPL v3 with the decoders and formats mamPod uses. `ffmpeg.exe` and Qt's playback plugin share the same DLLs.
- **[TagLib](https://taglib.org/)** for reading song tags and embedded artwork
- **Qt SQL** with its SQLite driver for the library database

Windows playback uses Qt's FFmpeg backend for ALAC and AIFF support. On Windows 10, Qt's optional Media Foundation backend played MP3 and AAC but rejected the ALAC and AIFF test files.

The UI never touches libgpod directly. A `DeviceSession` object on its own thread owns the open database. The UI receives immutable snapshots of it and sends batches of changes (`ChangeSet`), which are applied in a single backed-up database write.

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for every bundled component and its license.

## Similar projects

mamPod isn't the only effort in this space, and it benefits from the work of others:

- [iOpenPod](https://therealsavi.github.io/iOpenPod): open-source, cross-platform iPod manager
- [libgpod](https://sourceforge.net/projects/gtkpod/) / [gtkpod](https://en.wikipedia.org/wiki/Gtkpod): the original open-source iPod database library and Linux GUI
- [Strawberry](https://www.strawberrymusicplayer.org/): music player with iPod sync through a maintained libgpod fork
- [podkit](https://jvgomg.github.io/podkit/similar-projects): keeps a list of related projects

## For developers

### Building on Windows

1. Install [MSYS2](https://www.msys2.org/) (to `C:\msys64`), open the **MSYS2 UCRT64** shell, and install the toolchain and libraries:

   ```sh
   pacman -S --needed curl git make \
     mingw-w64-ucrt-x86_64-{toolchain,cmake,ninja,pkgconf} \
     mingw-w64-ucrt-x86_64-nasm \
     mingw-w64-ucrt-x86_64-{qt6-base,qt6-tools,qt6-multimedia} \
     mingw-w64-ucrt-x86_64-{glib2,gdk-pixbuf2,libplist,libxml2,sqlite3,zlib} \
     mingw-w64-ucrt-x86_64-{taglib,ffmpeg}
   ```

2. Clone with the libgpod submodule and build:

   ```sh
   git clone --recursive https://github.com/matmar2134/mamPod.git
   cd mamPod
   ./scripts/deploy-windows.sh
   ```

   This creates a self-contained `dist/mamPod` folder with the app, Qt's SQLite driver (from `qt6-base`), slim FFmpeg, licenses and a runtime package list. [`scripts/build-ffmpeg.sh`](scripts/build-ffmpeg.sh) verifies the pinned upstream tarball, builds FFmpeg from source and caches the Windows binaries in `build/ffmpeg`. The pinned FFmpeg version must provide the DLL ABI that MSYS2's Qt playback plugin was built against. Run `dist/mamPod/mamPod.exe`. Set `DIST_DIR` to package somewhere else. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for FFmpeg licensing and source details.

3. Run the tests:

   ```sh
   ctest --test-dir build --output-on-failure
   ```

   Tests create temporary fake iPods and use the full MSYS2 `ffmpeg` on `PATH` to generate audio. To exercise the packaged converter, run `MAMPOD_FFMPEG="$(cygpath -m "$PWD/dist/mamPod/ffmpeg.exe")" ctest --test-dir build --output-on-failure`. The add-to-iPod test covers FLAC to ALAC with artwork, Vorbis, Opus and WMA to AAC, and 96 kHz to 44.1 kHz resampling.

The changes mamPod needs in libgpod are numbered patch files in [`patches/libgpod/`](patches/libgpod), and CMake applies them in order at configure time:

| Patch | What it fixes |
| --- | --- |
| `0001-windows-portability` | Builds with MinGW/UCRT (`GStatBuf`, timezone macros, `G_OS_WIN32`) |
| `0002-sysinfo-extended-xml` | Adds `itdb_device_set_sysinfo_extended_xml()` so device information read over USB can be used without writing a file |
| `0003-artwork-overflow-checks` | `(gint)G_MAXUINT` is `-1`, which made every album-art size check fail (on all platforms) |
| `0004-windows-binary-io` | Opens artwork, preferences and database files in binary mode on Windows |
| `0005-artwork-append-offset` | Fixes artwork offsets in append mode, which on Windows deleted or mixed up album art on later writes |
| `0006-parse-with-sysinfo-extended` | Adds `itdb_parse_with_sysinfo_extended()`. Device information must be known *before* the artwork database is parsed; supplying it afterwards left existing album art unrecognized, and the next write deleted it |
| `0007-windows-play-counts-rename` | On Windows, renaming `Play Counts` to `Play Counts.bak` failed when an old `.bak` existed, leaving already-merged plays to be counted again |
| `0008-on-the-go-playlist-names` | Gives newly imported playlists distinct names such as `On-The-Go 1`, skipping names already used by saved playlists |

As safety nets, mamPod refuses to write to an iPod if songs are marked as having artwork but none of it can be read, or if an iPod that needs a signed database reports device information that does not say how to sign it.

These are candidates to send upstream to the Strawberry libgpod fork.

Many iPods have an empty `SysInfo` file and no `SysInfoExtended` file, which leaves libgpod unable to identify the model. On Windows, mamPod reads the same information directly from the device with read-only SCSI INQUIRY commands (no administrator rights needed) and passes it to libgpod in memory. Each successful read is saved in `%LOCALAPPDATA%\mamPod\devices\<serial>.xml`; when Windows refuses the read (in a Remote Desktop session), mamPod finds the iPod's serial number through a query that needs no access rights and uses the saved copy. To see what your iPod reports:

```sh
cmake --build build --target sysinfo_dump
PATH="build/third_party/libgpod:$PATH" ./build/sysinfo_dump.exe 'G:\'
```

### Testing without an iPod

`make_test_ipod` creates a fake iPod folder with a generated library:

```sh
cmake --build build --target make_test_ipod
PATH="build/third_party/libgpod:$PATH" ./build/make_test_ipod.exe /c/temp/fake-ipod 20000
./dist/mamPod/mamPod.exe C:/temp/fake-ipod
```

You can also open any folder containing an `iPod_Control` directory (such as a backup of your iPod) with **File → Open iPod Folder…**.

Developer tools (built with `cmake --build build --target <name>`):

| Tool | Purpose |
| --- | --- |
| `mampod_cli` | Runs the same device code as the app from the command line (`info`, `list`, `add`, `edit`, `delete`, `playlist-create`, `backup`, `artwork`, `rebuild-check` (read-only), `rebuild`, ...), for testing writes on fake iPods or copies |
| `verify_hash` | Checks that mamPod reproduces the checksum of an existing iTunesDB for a connected iPod (read-only) |
| `sysinfo_dump` | Prints, and optionally saves, the device information an iPod reports |
| `make_test_ipod` | Creates a fake iPod with a generated library |

Environment variables for testing:

| Variable | Effect |
| --- | --- |
| `MAMPOD_DATA_DIR` | Keeps the library, backups and converted copies in this folder instead of `%LOCALAPPDATA%\mamPod` |
| `MAMPOD_DEVICE_SERIAL` | Serial number to use as if Windows reported it for the iPod's drive |
| `MAMPOD_FFMPEG` | Path to the conversion executable to use in tests |
| `MAMPOD_NO_DEVICE_WATCH` | Stops the app from detecting connected iPods |
| `MAMPOD_SYSINFO_DENIED` | Acts as if Windows refused to read the device information, as over Remote Desktop |
| `MAMPOD_SYSINFO_XML` | Path to a SysInfoExtended file to use as if it were read from the device |

### macOS and Linux

Not supported yet.

### CI/CD and releases

GitHub Actions builds and tests everything on Windows:

| Workflow | When | What |
| --- | --- | --- |
| [CI](.github/workflows/ci.yml) | Every pull request | Packages the app, runs the automated tests with the bundled converter, and checks startup and playback with a Windows-only `PATH`. The **Build and test (Windows)** job is required to merge. |
| [Release](.github/workflows/release.yml) | Every merge to `main` | Runs the tests again, builds the installer (`.msi`, with [WiX](https://wixtoolset.org) via `scripts/build-msi.ps1`) and the zip, and deploys them to **staging** (the `staging` pre-release, replaced each time). It then waits for **approval** before deploying to **production** (release `v<version>`). |

To publish a release:

1. In a pull request, raise the version in `project(mamPod VERSION ...)` in `CMakeLists.txt`.
2. Merge it. The Release workflow tests, packages and updates the staging pre-release.
3. Try the staging build. Then open the workflow run under **Actions** and choose **Review deployments → production → Approve**. The release `v<version>` is created with the installer, the zip and generated release notes.

If the version was not raised, the production step stops with a message instead of overwriting an existing release. Deployments that are not approved expire after 30 days.

## Contributing

Issues and pull requests are welcome. Every pull request is built and tested automatically. Please add or update tests in [`tests/`](tests) for changes to how mamPod reads or writes iPods.

## License

mamPod is free software, licensed under the **GNU General Public License v3.0 or later**. See [LICENSE](LICENSE).

mamPod bundles third-party components under their own licenses, including Qt 6 (used under GPL v3), FFmpeg (GPL v3 build), TagLib, libgpod, GLib, gdk-pixbuf, libplist, libxml2, zlib and SQLite. Their license texts are in [`licenses/`](licenses). [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) explains how to get their corresponding source code.

Copyright (C) 2026 Matt Marana

## Disclaimer

mamPod is an independent project. It is not affiliated with, endorsed by, or sponsored by Apple Inc. iPod, iTunes, and Apple Music are trademarks of Apple Inc., registered in the U.S. and other countries.

---

Developed by Matt Marana
