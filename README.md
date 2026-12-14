<p align="center"><img src="resources/icons/mamPod-256.png" width="128" height="128" alt="mamPod icon"></p>

<h1 align="center">mamPod</h1>

<p align="center">
  <b>A free, open-source iPod manager for Windows. No iTunes needed.</b><br>
  <a href="https://github.com/matmar2134/mamPod/releases/latest">Download</a> ·
  <a href="docs/features.md">Features</a> ·
  <a href="docs/troubleshooting.md">Help</a>
</p>

<p align="center">
  <a href="https://github.com/matmar2134/mamPod/actions/workflows/ci.yml"><img src="https://github.com/matmar2134/mamPod/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  <a href="https://github.com/matmar2134/mamPod/releases/latest"><img src="https://img.shields.io/github/v/release/matmar2134/mamPod?label=release" alt="Latest release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-blue" alt="GPL-3.0"></a>
</p>

![mamPod's album view, with an album open below its row and a song playing](docs/images/albums.png)

mamPod keeps a music library on your computer and syncs it to your iPod classic, nano or other click-wheel iPod. It talks to the iPod directly, so you don't need iTunes, Apple Music or Apple Devices.

> **Early development.** mamPod backs up the iPod's database before every change, but keep your own copy of your music too.

## Highlights

- **Sync** your whole library or just some playlists, artists, albums and genres. You see what will change before anything is copied, and plays and ratings come back from the iPod.
- **Converts automatically.** FLAC, Ogg, Opus, WMA and more become Apple Lossless or AAC. Lossless songs can be shrunk to AAC for the iPod while your library keeps the originals.
- **Browse by cover,** artist or genre, and play music with an Up Next queue.
- **Fix your tags:** look up album info and covers for albums and singles in your library or on your iPod. Identify untagged library songs by their sound. Every change is shown before it's saved.
- **Manage the iPod directly:** add, edit and delete songs and playlists, or copy music back to your computer.
- **Safe to use:** a backup before every change, one-click restore, and a rebuild for iPods that show "No Music".

![Opening an album, playing it and showing Up Next](docs/images/browsing.gif)

<table>
  <tr>
    <td width="50%"><img src="docs/images/artists.png" alt="Artists view"><br><sub>Every album by an artist, with its songs</sub></td>
    <td width="50%"><img src="docs/images/ipod-summary.png" alt="iPod summary"><br><sub>An iPod's details, sync options, backups and storage</sub></td>
  </tr>
</table>

## Getting started

You need Windows 10 or 11 (64-bit), and the iPod must show up as a drive. No drivers or iTunes needed.

1. **Download** `mamPod-<version>-windows-x64.msi` from [Releases](https://github.com/matmar2134/mamPod/releases/latest) and run it. mamPod isn't code-signed yet, so Windows may say "Windows protected your PC". Click **More info → Run anyway**. Newer versions install over the old one and keep your library.
2. **Add your music** with **File → Add Folder to Library…**
3. **Plug in your iPod** and pick it in the sidebar. Drag songs onto it, or choose what to sync in **Device → Sync Settings…** and click **Sync iPod**.
4. **Eject** when you're done, and wait for "It is now safe to disconnect your iPod".

See [all features and common tasks](docs/features.md).

## Supported iPods

| Device | Status |
| --- | --- |
| iPod classic 6th gen | Fully tested, including an upgraded 128 GB iPod |
| iPod nano 3rd gen | Tested |
| iPod video 5th/5.5th gen | Tested with generated databases |
| Other iPod classic models, iPod nano 4th gen | Should work; untested |
| iPod shuffle 4th gen | Tested, including VoiceOver |
| Older iPods (1st–4th gen, mini, photo, nano 1st/2nd gen), iPod shuffle 1st–3rd gen | Should work; untested |
| iPod nano 5th gen | Read-only unless the iPod has a `HashInfo` file |
| iPod nano 6th/7th gen | Read-only |
| iPod touch, iPhone, iPad | Not planned |

Newer iPods need a database signed for the device, or they show "No Music". mamPod handles this thanks to the community's reverse-engineering work in [libgpod](https://sourceforge.net/projects/gtkpod/).

## Roadmap

- **Scrobbling** straight to Last.fm and ListenBrainz
- **Audiobooks and podcasts,** with bookmarks, chapters and subscriptions
- **Write support** for the iPod nano 5th–7th gen
- **A code-signed installer**
- **macOS and Linux**

Ideas are welcome in [Issues](https://github.com/matmar2134/mamPod/issues) and [Discussions](https://github.com/matmar2134/mamPod/discussions).

## Help

- **"Bad Image … Error status 0xc0e90002" on Windows 11:** Smart App Control blocks apps that aren't code-signed. See [Troubleshooting](docs/troubleshooting.md#installing-and-starting).
- **The iPod shows "No Music" or songs are missing:** use **Device → Rebuild Database…**.
- **Something looks wrong after a change:** restore a backup from **Device → Backups…**.

[Troubleshooting](docs/troubleshooting.md) covers the rest, including where mamPod keeps its data.

## Why?

Apple no longer supports the iPod, and managing one keeps getting harder. iTunes is slow with big libraries, and on Windows, users report that Apple's newer Music and Devices apps leave iTunes unable to sync their iPods. mamPod is built around the iPod first.

### Why it looks like iTunes

The layout is familiar on purpose. If you managed an iPod in 2008, you already know where things are. mamPod contains no Apple code or artwork, and it does things iTunes never did:

- It talks to the iPod directly, without iTunes, Apple Music or Apple Devices.
- It backs up the iPod's database before every change, with one-click restore.
- It finds missing covers and tags on MusicBrainz and shows every change before saving it.
- It exports plays recorded on the iPod for Last.fm and ListenBrainz.
- It's free and open source.

## How mamPod is built

mamPod is written with heavy help from AI coding tools. I design the features, review the changes, and test them on real iPods, mainly an iPod classic 6th gen (the iPod nano 3rd gen was tested earlier).

Because AI-written code needs checking, mamPod doesn't ask you to take it on trust:

- **Automated tests.** Every pull request is built and tested in [CI](https://github.com/matmar2134/mamPod/actions/workflows/ci.yml), including tests that read and write a simulated iPod.
- **Backups first.** mamPod backs up the iPod's database before it changes anything, and **Device → Backups…** restores it.
- **Open source.** All of the code is here to read, and the iPod database work builds on [libgpod](https://sourceforge.net/projects/gtkpod/), which the community has used for years.

If something breaks, please [open an issue](https://github.com/matmar2134/mamPod/issues). Bug reports from real iPods are the most useful help there is.

## Similar projects

- [iOpenPod](https://therealsavi.github.io/iOpenPod): an open-source, cross-platform iPod manager
- [libgpod](https://sourceforge.net/projects/gtkpod/) / [gtkpod](https://en.wikipedia.org/wiki/Gtkpod): the original open-source iPod database library and Linux app
- [Strawberry](https://www.strawberrymusicplayer.org/): a music player with iPod sync, through a maintained libgpod fork
- [podkit](https://jvgomg.github.io/podkit/similar-projects): keeps a list of related projects

## Contributing

Issues and pull requests are welcome. [Developing mamPod](docs/development.md) covers building, testing and releases, and the [library and sync design](docs/library-and-sync.md) explains how syncing works. Please add tests in [`tests/`](tests) for changes to how mamPod reads or writes iPods.

## Privacy

mamPod checks GitHub for updates at most once a day (you can turn this off). Otherwise it only goes online when you use a lookup feature such as **Find Album Artwork…**. [Privacy](docs/privacy.md) lists exactly what each one sends.

## License

mamPod is free software under the [GNU General Public License v3.0 or later](LICENSE). It bundles Qt 6, FFmpeg, Chromaprint, TagLib, libgpod and other libraries under their own licenses; see [`licenses/`](licenses) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

Copyright (C) 2026 Matt Marana

mamPod is an independent project, not affiliated with or endorsed by Apple Inc. iPod, iTunes and Apple Music are trademarks of Apple Inc.
