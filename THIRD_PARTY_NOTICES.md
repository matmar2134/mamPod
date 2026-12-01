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
2. **Corresponding source code** for the exact version of every bundled GPL/LGPL component (FFmpeg, x264, Qt, TagLib, libgpod, GLib, gdk-pixbuf, libplist) is attached to the matching GitHub release, along with any patches mamPod applies.
3. **Build configuration**: the exact FFmpeg `configure` flags and the versions of all components are documented in the release notes.
4. **No non-free components**: FFmpeg is never built with `--enable-nonfree`, so libraries such as `libfdk_aac` are never bundled.

## Modifications

mamPod applies small patches to libgpod: Windows portability fixes, fixes to album-art writing, and a function for passing device information read directly from the iPod. They are kept as plain, numbered patch files in [`patches/libgpod/`](patches/libgpod) and are distributed with the source.

## Runtime libraries (before the first release)

Development builds for Windows also include runtime DLLs from MSYS2 that Qt, GLib and the GCC toolchain depend on (for example ICU, HarfBuzz, FreeType, libpng, PCRE2, libiconv, libintl and the GCC runtime). Before the first public release, each of these will be added to this file with its license text, generated automatically from the packaged files.

## Patents

Some formats mamPod converts to (AAC, H.264) may be covered by patents in some countries. Open-source licenses cover copyright, not patents. Users and distributors are responsible for any patent licensing that applies in their jurisdiction.

---

This file is kept up to date as dependencies are added or changed. It is not legal advice.
