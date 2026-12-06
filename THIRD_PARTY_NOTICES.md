# Third-Party Notices

mamPod is licensed under the GNU General Public License v3.0 or later (see [LICENSE](LICENSE)). It bundles or links against the third-party components below. Each one stays under its own license. Full license texts are in the [`licenses/`](licenses) directory.

| Component | Used for | License | License text | Source |
| --- | --- | --- | --- | --- |
| [FFmpeg](https://ffmpeg.org/) | Audio conversion and fingerprint input (`ffmpeg.exe`), and playback (shared DLLs used by Qt Multimedia) | GPL-3.0-or-later (`--enable-gpl --enable-version3`) | [licenses/ffmpeg](licenses/ffmpeg) | Exact upstream tarball listed in `licenses/ffmpeg/BUILD-CONFIGURATION.txt` |
| [Chromaprint](https://acoustid.org/chromaprint) | Local audio fingerprinting | LGPL 2.1. The Windows build uses the bundled BSD-3-Clause kissfft backend | [licenses/chromaprint](licenses/chromaprint), [LGPL 2.1 text](licenses/ffmpeg/COPYING.LGPLv2.1) | https://github.com/acoustid/chromaprint |
| [Qt 6](https://www.qt.io/) | User interface and playback | Used under GPL-3.0 (Qt is also offered under LGPL-3.0) | [licenses/qt](licenses/qt) | https://download.qt.io/official_releases/qt/ |
| [TagLib](https://taglib.org/) | Reading song tags and embedded artwork | LGPL-2.1 or MPL-1.1 (used under LGPL-2.1) | [licenses/taglib](licenses/taglib) | https://github.com/taglib/taglib |
| [libgpod](https://github.com/strawberrymusicplayer/strawberry-libgpod) (Strawberry fork) | Reading and writing the iPod database and artwork | LGPL-2.1-or-later (per source file headers; the bundled `COPYING` is the LGPL v2 text) | [licenses/libgpod](licenses/libgpod) | https://github.com/strawberrymusicplayer/strawberry-libgpod |
| [GLib](https://gitlab.gnome.org/GNOME/glib) | Required by libgpod | LGPL-2.1-or-later | [licenses/glib](licenses/glib) | https://gitlab.gnome.org/GNOME/glib |
| [gdk-pixbuf](https://gitlab.gnome.org/GNOME/gdk-pixbuf) | Album art processing (via libgpod) | LGPL-2.1-or-later | [licenses/gdk-pixbuf](licenses/gdk-pixbuf) | https://gitlab.gnome.org/GNOME/gdk-pixbuf |
| [libplist](https://github.com/libimobiledevice/libplist) | Required by libgpod (device property lists) | LGPL-2.1-or-later | [licenses/libplist](licenses/libplist) | https://github.com/libimobiledevice/libplist |
| [libxml2](https://gitlab.gnome.org/GNOME/libxml2) | Required by libgpod (parsing iPod device information) | MIT | [licenses/libxml2](licenses/libxml2) | https://gitlab.gnome.org/GNOME/libxml2 |
| [SQLite](https://sqlite.org/) | Required by libgpod | Public domain | n/a | https://sqlite.org/download.html |
| [zlib](https://zlib.net/) | Required by libgpod | zlib License | [licenses/zlib](licenses/zlib) | https://zlib.net/ |

## Distribution commitments

For every binary release of mamPod:

1. **License texts** for all bundled components ship with the app, inside the install folder and shown on the About screen.
2. **Corresponding source code** is available from the mamPod release source archive (including the libgpod patches and [`scripts/build-ffmpeg.sh`](scripts/build-ffmpeg.sh)). The package links to the exact upstream FFmpeg release tarball and lists the MSYS2 source and build recipes for each runtime package.
3. **Build configuration** ships in `licenses/ffmpeg/BUILD-CONFIGURATION.txt` with the FFmpeg version, tarball URL, SHA-256 and configure flags. `licenses/BUNDLED_PACKAGES.md` links to this file and records the versions and licenses of the bundled MSYS2 components.
4. **No non-free components**: FFmpeg is never built with `--enable-nonfree`, so libraries such as `libfdk_aac` are never bundled.

## Modifications

mamPod applies small patches to libgpod: Windows portability fixes, fixes to album-art writing, and a function for passing device information read directly from the iPod. They are kept as plain, numbered patch files in [`patches/libgpod/`](patches/libgpod) and are distributed with the source.

## Runtime libraries

Windows builds include runtime DLLs from [MSYS2](https://www.msys2.org/), including ICU, HarfBuzz, FreeType, zlib, libpng, PCRE2 and the GCC runtime. FFmpeg uses the bundled zlib for PNG support. The packaging script (`scripts/deploy-windows.sh`) generates the list for every build:

- `licenses/BUNDLED_PACKAGES.md` names each package with its exact version, license and MSYS2 package page (which links to its source)
- `licenses/bundled/<package>/` holds the license files each package installed

MSYS2's Windows Chromaprint DLL includes kissfft and uses the existing C and C++ runtimes. The Fedora CI build uses Fedora's Chromaprint package, which links to FFTW under GPL-2.0-or-later, compatible with mamPod's GPL-3.0-or-later. That build is used for testing.

Open item: MSYS2 labels **jbigkit** (pulled in through libtiff) as `GPL-2.0`. Upstream JBIG-KIT is believed to be GPL-2.0-or-later, which is compatible with mamPod's GPL-3.0, but this has not been confirmed yet.

## Patents

Some formats mamPod supports (such as AAC and H.264) may be covered by patents in some countries. Open-source licenses cover copyright, not patents. Users and distributors are responsible for any patent licensing that applies in their jurisdiction.

---

This file is kept up to date as dependencies are added or changed. It is not legal advice.
