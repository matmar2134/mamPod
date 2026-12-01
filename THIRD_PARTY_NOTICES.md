# Third-Party Notices

mamPod is licensed under the GNU General Public License v3.0 or later (see [LICENSE](LICENSE)). It bundles or links against the third-party components below. Each one stays under its own license. Full license texts are in the [`licenses/`](licenses) directory.

| Component | Used for | License | License text | Source |
| --- | --- | --- | --- | --- |
| [FFmpeg](https://ffmpeg.org/) | Converting audio for the iPod (bundled `ffmpeg` program) and playback (through Qt Multimedia) | GPL-3.0-or-later as bundled (`--enable-gpl --enable-version3`, no `--enable-nonfree`); the exact build configuration ships in `licenses/ffmpeg/BUILD-CONFIGURATION.txt` | [licenses/ffmpeg](licenses/ffmpeg) | https://ffmpeg.org/download.html |
| [Qt 6](https://www.qt.io/) | User interface and playback | Used under GPL-3.0 (Qt is also offered under LGPL-3.0) | [licenses/qt](licenses/qt) | https://download.qt.io/official_releases/qt/ |
| [TagLib](https://taglib.org/) | Reading song tags and embedded artwork | LGPL-2.1 or MPL-1.1 (used under LGPL-2.1) | [licenses/taglib](licenses/taglib) | https://github.com/taglib/taglib |
| [x264](https://www.videolan.org/developers/x264.html) | H.264 video encoding (compiled into FFmpeg) | GPL-2.0-or-later | [licenses/x264](licenses/x264) | https://code.videolan.org/videolan/x264 |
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
2. **Corresponding source code**: mamPod's own source (including the libgpod patches) is attached to every GitHub release by GitHub. Every bundled third-party package is listed with its exact version in `licenses/BUNDLED_PACKAGES.md`, with a link to where MSYS2 publishes its source and build recipe.
3. **Build configuration**: the exact FFmpeg build configuration ships in `licenses/ffmpeg/BUILD-CONFIGURATION.txt`, and the versions of all components are in `licenses/BUNDLED_PACKAGES.md`.
4. **No non-free components**: FFmpeg is never built with `--enable-nonfree`, so libraries such as `libfdk_aac` are never bundled.

## Modifications

mamPod applies small patches to libgpod: Windows portability fixes, fixes to album-art writing, and a function for passing device information read directly from the iPod. They are kept as plain, numbered patch files in [`patches/libgpod/`](patches/libgpod) and are distributed with the source.

## Runtime libraries

Windows builds also include runtime DLLs from [MSYS2](https://www.msys2.org/) packages that Qt, GLib, FFmpeg and the GCC toolchain depend on (about 100 packages, for example ICU, HarfBuzz, FreeType, libpng, PCRE2 and the GCC runtime). The packaging script (`scripts/deploy-windows.sh`) generates the list for every build:

- `licenses/BUNDLED_PACKAGES.md` names each package with its exact version, license and MSYS2 package page (which links to its source)
- `licenses/bundled/<package>/` holds the license files each package installed

Open item: MSYS2 labels **jbigkit** (pulled in through libtiff by gdk-pixbuf and FFmpeg) as `GPL-2.0`. Upstream JBIG-KIT is believed to be GPL-2.0-or-later, which is compatible with mamPod's GPL-3.0, but this has not been confirmed yet. Building FFmpeg and gdk-pixbuf with only the features mamPod needs (planned) would remove it.

## Patents

Some formats mamPod converts to (AAC, H.264) may be covered by patents in some countries. Open-source licenses cover copyright, not patents. Users and distributors are responsible for any patent licensing that applies in their jurisdiction.

---

This file is kept up to date as dependencies are added or changed. It is not legal advice.
