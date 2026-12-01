#!/usr/bin/env bash
# Builds mamPod and gathers a self-contained Windows folder in dist/mamPod.
# Run from an MSYS2 UCRT64 shell at the repository root:
#
#   ./scripts/deploy-windows.sh
#
set -euo pipefail

BUILD_DIR=build
DIST_DIR=dist/mamPod

cmake -S . -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR"

rm -rf "$DIST_DIR"
mkdir -p "$DIST_DIR"
cp "$BUILD_DIR/mamPod.exe" "$BUILD_DIR/third_party/libgpod/libgpod.dll" "$DIST_DIR/"

# ffmpeg converts formats the iPod cannot play. It sits next to mamPod.exe
# and shares the FFmpeg libraries that Qt Multimedia's playback plugin uses.
cp "$(command -v ffmpeg)" "$DIST_DIR/"

# Qt plugins (platform, styles, image formats, multimedia) and Qt DLLs.
windeployqt6 --release --no-translations --no-system-d3d-compiler --no-opengl-sw \
  --no-compiler-runtime "$DIST_DIR/mamPod.exe"

# gdk-pixbuf loads image formats through loader modules; libgpod needs the
# JPEG and PNG loaders to read album art embedded in songs.
PIXBUF_LOADERS_DIR=$(pkg-config --variable=gdk_pixbuf_moduledir gdk-pixbuf-2.0)
PIXBUF_DIST=$DIST_DIR/lib/gdk-pixbuf-2.0/2.10.0
mkdir -p "$PIXBUF_DIST/loaders"
for format in png jpeg bmp gif; do
  cp "$PIXBUF_LOADERS_DIR/libpixbufloader-$format.dll" "$PIXBUF_DIST/loaders/"
done
# Keep only the cache entries (blank-line separated, relative paths) for the
# loaders shipped above.
awk 'BEGIN { RS=""; ORS="\n\n" } /libpixbufloader-(png|jpeg|bmp|gif)\.dll/' \
  "$(dirname "$PIXBUF_LOADERS_DIR")/loaders.cache" > "$PIXBUF_DIST/loaders.cache"

# Every remaining DLL the executables or plugins load from MSYS2
# (GLib, libplist, TagLib, FFmpeg, SQLite, the GCC runtime, ...).
copy_deps() {
  ldd "$1" | awk '/ucrt64/ { print $3 }' | while read -r dll; do
    local name
    name=$(basename "$dll")
    if [ ! -f "$DIST_DIR/$name" ]; then
      cp "$dll" "$DIST_DIR/"
      copy_deps "$DIST_DIR/$name"
    fi
  done
}
while IFS= read -r -d '' binary; do
  copy_deps "$binary"
done < <(find "$DIST_DIR" \( -name '*.exe' -o -name '*.dll' \) -print0)

# Licenses must ship with every binary distribution. FFmpeg's exact build
# configuration is recorded as its license requires.
cp LICENSE THIRD_PARTY_NOTICES.md "$DIST_DIR/"
cp -r licenses "$DIST_DIR/"
{
  echo "FFmpeg binary bundled with mamPod (from MSYS2)."
  echo "Source code: https://ffmpeg.org/releases/ and https://github.com/msys2/MINGW-packages/tree/master/mingw-w64-ffmpeg"
  echo
  ffmpeg -hide_banner -version
  echo
  ffmpeg -hide_banner -buildconf
} > "$DIST_DIR/licenses/ffmpeg/BUILD-CONFIGURATION.txt" 2>&1

echo "Done: $DIST_DIR ($(du -sh "$DIST_DIR" | cut -f1))"
