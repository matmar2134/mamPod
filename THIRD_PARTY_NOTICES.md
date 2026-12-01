# Third-Party Notices

mamPod is licensed under the GNU General Public License v3.0 or later (see [LICENSE](LICENSE)). It is planned to bundle or link against the third-party components below. Each one stays under its own license. Full license texts are in the [`licenses/`](licenses) directory.

| Component | Used for | License | License text | Source |
| --- | --- | --- | --- | --- |
| [FFmpeg](https://ffmpeg.org/) | Audio/video conversion (bundled `ffmpeg` program) | GPL-3.0-or-later as built by mamPod (`--enable-gpl --enable-version3`); LGPL-2.1-or-later by default | [licenses/ffmpeg](licenses/ffmpeg) | https://ffmpeg.org/download.html |
| [x264](https://www.videolan.org/developers/x264.html) | H.264 video encoding (compiled into FFmpeg) | GPL-2.0-or-later | [licenses/x264](licenses/x264) | https://code.videolan.org/videolan/x264 |
| [libgpod](https://github.com/strawberrymusicplayer/strawberry-libgpod) (Strawberry fork) | Reading and writing the iPod database and artwork | LGPL-2.1-or-later (per source file headers; the bundled `COPYING` is the LGPL v2 text) | [licenses/libgpod](licenses/libgpod) | https://github.com/strawberrymusicplayer/strawberry-libgpod |
| [GLib](https://gitlab.gnome.org/GNOME/glib) | Required by libgpod | LGPL-2.1-or-later | [licenses/glib](licenses/glib) | https://gitlab.gnome.org/GNOME/glib |
| [gdk-pixbuf](https://gitlab.gnome.org/GNOME/gdk-pixbuf) | Album art processing (via libgpod) | LGPL-2.1-or-later | [licenses/gdk-pixbuf](licenses/gdk-pixbuf) | https://gitlab.gnome.org/GNOME/gdk-pixbuf |
| [SQLite](https://sqlite.org/) | Required by libgpod | Public domain | n/a | https://sqlite.org/download.html |
| [zlib](https://zlib.net/) | Required by libgpod | zlib License | [licenses/zlib](licenses/zlib) | https://zlib.net/ |

## Distribution commitments

For every binary release of mamPod:

1. **License texts** for all bundled components ship with the app, inside the install folder and shown on the About screen.
2. **Corresponding source code** for the exact version of every bundled GPL/LGPL component (FFmpeg, x264, libgpod, GLib, gdk-pixbuf) is attached to the matching GitHub release, along with any patches mamPod applies.
3. **Build configuration**: the exact FFmpeg `configure` flags and the versions of all components are documented in the release notes.
4. **No non-free components**: FFmpeg is never built with `--enable-nonfree`, so libraries such as `libfdk_aac` are never bundled.

## Patents

Some formats mamPod converts to (AAC, H.264) may be covered by patents in some countries. Open-source licenses cover copyright, not patents. Users and distributors are responsible for any patent licensing that applies in their jurisdiction.

---

This file is kept up to date as dependencies are added or changed. It is not legal advice.
