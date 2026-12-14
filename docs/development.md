# Developing mamPod

[Back to the README](../README.md)

## Tech stack

mamPod is written in **C++20** with **Qt 6 (Widgets)** and built with CMake. The core dependencies are:

- **[libgpod](https://github.com/strawberrymusicplayer/strawberry-libgpod)** (Strawberry's maintained fork) reads and writes the iPod's database (iTunesDB), its artwork database (ArtworkDB), and the device checksums (hash58/hash72).
- **[FFmpeg](https://ffmpeg.org/)** converts audio to Apple Lossless and AAC, and handles playback through Qt Multimedia. The Windows package builds a pinned FFmpeg release under GPL v3, with only the decoders and formats mamPod uses. `ffmpeg.exe` and Qt's playback plugin share the same DLLs.
- **[Chromaprint](https://acoustid.org/chromaprint)** fingerprints PCM decoded by FFmpeg for Identify by Sound.
- **[TagLib](https://taglib.org/) 2.2 or later** reads song tags and embedded artwork, including WebM audio.
- **Qt SQL**, with its SQLite driver, holds the library database.

Windows playback uses Qt's FFmpeg backend because it supports ALAC and AIFF. On Windows 10, Qt's optional Media Foundation backend played MP3 and AAC but rejected the ALAC and AIFF test files.

The UI never touches libgpod directly. A `DeviceSession` object on its own thread owns the open database. The UI receives immutable snapshots of it and sends batches of changes (`ChangeSet`), which are applied in a single, backed-up database write. The library works the same way through `LibrarySession`. The [library and sync design](library-and-sync.md) explains how sync works.

## Building on Windows

1. Install [MSYS2](https://www.msys2.org/) to `C:\msys64`. Open the **MSYS2 UCRT64** shell, and install the toolchain and libraries:

   ```sh
   pacman -S --needed curl git make \
     mingw-w64-ucrt-x86_64-{toolchain,cmake,ninja,pkgconf} \
     mingw-w64-ucrt-x86_64-nasm \
     mingw-w64-ucrt-x86_64-{qt6-base,qt6-tools,qt6-multimedia} \
     mingw-w64-ucrt-x86_64-{glib2,gdk-pixbuf2,libplist,libxml2,sqlite3,zlib} \
     mingw-w64-ucrt-x86_64-{taglib,ffmpeg,chromaprint}
   ```

2. Clone with the libgpod submodule, and build:

   ```sh
   git clone --recursive https://github.com/matmar2134/mamPod.git
   cd mamPod
   ./scripts/deploy-windows.sh
   ```

   This creates a self-contained `dist/mamPod` folder. It holds the app, Qt's SQLite driver (from `qt6-base`), the slim FFmpeg, the licenses and a list of runtime packages. Run `dist/mamPod/mamPod.exe`. Set `DIST_DIR` to package somewhere else.

   [`scripts/build-ffmpeg.sh`](../scripts/build-ffmpeg.sh) verifies the pinned upstream tarball, builds FFmpeg from source, and caches the Windows binaries in `build/ffmpeg`. The pinned FFmpeg version must provide the DLL ABI that MSYS2's Qt playback plugin was built against. See [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md) for FFmpeg licensing and source details.

   Set the `MAMPOD_ACOUSTID_KEY` environment variable when running the deploy script to compile in an AcoustID application key. For a direct CMake build, set the `MAMPOD_ACOUSTID_KEY` cache option. The default is empty, which hides **Identify by Sound…**. Tests use a local server and a fake key.

3. Run the tests:

   ```sh
   ctest --test-dir build --output-on-failure --parallel 4
   ```

   Tests create temporary fake iPods. To generate audio, they use the full MSYS2 `ffmpeg` on `PATH`.

   To exercise the packaged converter instead, run `MAMPOD_FFMPEG="$(cygpath -m "$PWD/dist/mamPod/ffmpeg.exe")" ctest --test-dir build --output-on-failure`.

   The add-to-iPod test covers:
   - FLAC to ALAC, with artwork
   - Vorbis, Opus and WMA to AAC
   - resampling from 96 kHz to 44.1 kHz

macOS and Linux aren't supported yet.

## libgpod patches

The changes mamPod needs in libgpod are numbered patch files in [`patches/libgpod/`](../patches/libgpod). CMake applies them in order at configure time:

| Patch | What it fixes |
| --- | --- |
| `0001-windows-portability` | Builds with MinGW/UCRT (`GStatBuf`, timezone macros, `G_OS_WIN32`) |
| `0002-sysinfo-extended-xml` | Adds `itdb_device_set_sysinfo_extended_xml()`, so device information read over USB can be used without writing a file |
| `0003-artwork-overflow-checks` | `(gint)G_MAXUINT` is `-1`, which made every album-art size check fail (on all platforms) |
| `0004-windows-binary-io` | Opens artwork, preferences and database files in binary mode on Windows |
| `0005-artwork-append-offset` | Fixes artwork offsets in append mode. On Windows, later writes deleted or mixed up album art. |
| `0006-parse-with-sysinfo-extended` | Adds `itdb_parse_with_sysinfo_extended()`. Device information must be known *before* the artwork database is parsed. Supplying it afterwards left existing album art unrecognized, and the next write deleted it. |
| `0007-windows-play-counts-rename` | On Windows, renaming `Play Counts` to `Play Counts.bak` failed when an old `.bak` existed. Plays that were already merged were then counted again. |
| `0008-on-the-go-playlist-names` | Gives newly imported playlists distinct names such as `On-The-Go 1`, skipping names that saved playlists already use |
| `0009-incremental-artwork-write` | Appends new album thumbnails and compacts when dead space exceeds 25% or 8 MiB |
| `0010-library-browse-order` | Sorts the browse indexes case-insensitively and keeps each click-wheel jump section contiguous |
| `0011-shuffle-itunessd` | iPod shuffle (3rd/4th gen): reads every song's plays from `iTunesStats`, not just the first song's. Types Apple Lossless songs as AAC in `iTunesSD`, not MP3. Keeps the format version, volume limit and VoiceOver setting already in the `iTunesSD` header. |

These are candidates to send upstream to the Strawberry libgpod fork.

As safety nets, mamPod refuses to write to an iPod in two cases:
- songs are marked as having artwork, but none of it can be read;
- an iPod that needs a signed database reports device information that doesn't say how to sign it.

## Device information

Many iPods have an empty `SysInfo` file and no `SysInfoExtended` file, so libgpod can't identify the model. On Windows, mamPod reads the same information directly from the device, with read-only SCSI INQUIRY commands (no administrator rights needed), and passes it to libgpod in memory.

Each successful read is saved in `%LOCALAPPDATA%\mamPod\devices\<serial>.xml`. In a Remote Desktop session, Windows refuses the read. mamPod then finds the iPod's serial number through a query that needs no access rights, and uses the saved copy. To see what your iPod reports:

```sh
cmake --build build --target sysinfo_dump
PATH="build/third_party/libgpod:$PATH" ./build/sysinfo_dump.exe 'G:\'
```

## Testing without an iPod

`make_test_ipod` creates a fake iPod folder with a generated library:

```sh
cmake --build build --target make_test_ipod
PATH="build/third_party/libgpod:$PATH" ./build/make_test_ipod.exe /c/temp/fake-ipod 20000
./dist/mamPod/mamPod.exe C:/temp/fake-ipod
```

You can also open any folder that contains an `iPod_Control` directory, such as a backup of your iPod, with **File → Open iPod Folder…**.

Developer tools (build them with `cmake --build build --target <name>`):

| Tool | Purpose |
| --- | --- |
| `mampod_cli` | Runs the app's device code from the command line, for testing writes on fake iPods or copies. Commands include `info`, `list`, `add`, `edit`, `delete`, `playlist-create`, `backup`, `artwork`, `rebuild-check` (read-only) and `rebuild`. |
| `verify_hash` | Checks that mamPod reproduces the checksum of an existing iTunesDB for a connected iPod (read-only) |
| `sysinfo_dump` | Prints, and optionally saves, the device information an iPod reports |
| `make_test_ipod` | Creates a fake iPod with a generated library |

Environment variables for testing:

| Variable | Effect |
| --- | --- |
| `MAMPOD_DATA_DIR` | Keeps the library, backups and converted copies in this folder instead of `%LOCALAPPDATA%\mamPod` |
| `MAMPOD_DEVICE_SERIAL` | A serial number to use as if Windows reported it for the iPod's drive |
| `MAMPOD_FFMPEG` | Path to the FFmpeg executable used for conversion and sound fingerprinting |
| `MAMPOD_NO_DEVICE_WATCH` | Stops the app from detecting connected iPods |
| `MAMPOD_SYSINFO_DENIED` | Acts as if Windows refused to read the device information, as over Remote Desktop |
| `MAMPOD_SYSINFO_XML` | Path to a SysInfoExtended file to use as if it were read from the device |

## CI/CD and releases

GitHub Actions builds and tests on Windows and Fedora. Both jobs cache compiled objects with ccache and run `ctest --parallel 4`. Each test gets its own `MAMPOD_DATA_DIR`.

| Workflow | When | What |
| --- | --- | --- |
| [CI](../.github/workflows/ci.yml) | Every pull request | Packages the app, runs the automated tests with the bundled converter, and checks startup and playback with a Windows-only `PATH`. The **Build and test (Windows)** job is required to merge. **Build and test (Linux)** builds and runs the same tests on Fedora, to keep the shared code portable. |
| [Release](../.github/workflows/release.yml) | Every merge to `main` | Calls CI and passes the `ACOUSTID_KEY` repository secret to its Windows build. It packages the same build that CI tested, from the `mamPod-dist` artifact, as an installer (`.msi`, with [WiX](https://wixtoolset.org) via `scripts/build-msi.ps1`) and a zip. Deploys them to **staging** (the `staging` pre-release, replaced each time). Then waits for **approval** before deploying to **production** (release `v<version>`). |

To publish a release:

1. In a pull request, raise the version in `project(mamPod VERSION ...)` in `CMakeLists.txt`.
2. Merge it. The Release workflow tests, packages and updates the staging pre-release.
3. Try the staging build. Then open the workflow run under **Actions** and choose **Review deployments → production → Approve**. This creates the release `v<version>` with the installer, the zip and generated release notes.

If the version wasn't raised, the run stops after staging: production is skipped, so it neither asks for approval nor overwrites an existing release. Deployments that aren't approved expire after 30 days. Only one release run goes at a time, so a run waiting for approval holds up later ones. Cancel a stale run if a newer one should go out instead.

The installer always replaces an older or same-version install and keeps the user's data. Installing an older version over a newer one is blocked.
