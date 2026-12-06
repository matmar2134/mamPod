#!/usr/bin/env bash
# Builds mamPod and gathers a self-contained Windows folder in dist/mamPod.
# Run from an MSYS2 UCRT64 shell at the repository root:
#
#   ./scripts/deploy-windows.sh
#
set -euo pipefail

BUILD_DIR=${BUILD_DIR:-build}
DIST_DIR=${DIST_DIR:-dist/mamPod}
FFMPEG_DIR=build/ffmpeg

./scripts/build-ffmpeg.sh
cmake -S . -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DMAMPOD_ACOUSTID_KEY="${MAMPOD_ACOUSTID_KEY:-}"
cmake --build "$BUILD_DIR"

rm -rf "$DIST_DIR"
mkdir -p "$DIST_DIR"
cp "$BUILD_DIR/mamPod.exe" "$BUILD_DIR/third_party/libgpod/libgpod.dll" "$DIST_DIR/"

# ffmpeg.exe and Qt's playback plugin share the slim FFmpeg libraries.
cp "$FFMPEG_DIR/bin/"*.{dll,exe} "$DIST_DIR/"

# Qt plugins (including the SQLite driver) and Qt DLLs.
windeployqt6 --release --no-translations --no-system-d3d-compiler --no-opengl-sw \
  --no-compiler-runtime --no-ffmpeg --sql --network --include-plugins qsqlite,qschannelbackend \
  --exclude-plugins windowsmediaplugin,qsqlibase,qsqlmysql,qsqlodbc,qsqlpsql "$DIST_DIR/mamPod.exe"
if [[ ! -f "$DIST_DIR/multimedia/ffmpegmediaplugin.dll" ]]; then
  echo "Qt's FFmpeg multimedia plugin was not deployed." >&2
  exit 1
fi
test -f "$DIST_DIR/Qt6Sql.dll"
test -f "$DIST_DIR/sqldrivers/qsqlite.dll"
test -f "$DIST_DIR/Qt6Network.dll"
test -f "$DIST_DIR/tls/qschannelbackend.dll"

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

# Walk direct PE imports, resolving against the package first. ldd would
# follow Qt's plugin imports into the full FFmpeg on the MSYS2 PATH.
copy_deps() {
  local imports name
  imports=$(objdump -p "$1" | awk '/DLL Name:/ { print $3 }')
  for name in $imports; do
    [[ -f "$DIST_DIR/$name" ]] && continue
    case ${name,,} in
      avcodec-*.dll|avdevice-*.dll|avfilter-*.dll|avformat-*.dll|avutil-*.dll|swresample-*.dll|swscale-*.dll)
        echo "$(basename "$1") requires $name, which is missing from the slim FFmpeg build." >&2
        echo "Check that the pinned FFmpeg version matches the Qt plugin's ABI." >&2
        return 1
        ;;
    esac
    if [[ -f "/ucrt64/bin/$name" ]]; then
      cp "/ucrt64/bin/$name" "$DIST_DIR/"
      copy_deps "$DIST_DIR/$name"
    fi
  done
}
while IFS= read -r -d '' binary; do
  copy_deps "$binary"
done < <(find "$DIST_DIR" \( -name '*.exe' -o -name '*.dll' \) -print0)
# Chromaprint is a direct import. It uses the kissfft backend built into the DLL.
test -f "$DIST_DIR/libchromaprint.dll"

# Licenses must ship with every binary distribution. FFmpeg's exact build
# configuration is recorded as its license requires.
cp LICENSE THIRD_PARTY_NOTICES.md "$DIST_DIR/"
cp -r licenses "$DIST_DIR/"
cp "$FFMPEG_DIR/licenses/"* "$DIST_DIR/licenses/ffmpeg/"

# Every bundled MSYS2 package: version, license and source, plus the
# license files the package installed.
PREFIX=$(cygpath -m /ucrt64)
declare -A ORIGIN
while IFS= read -r file; do
  ORIGIN[$(basename "$file")]=$file
done < <(find /ucrt64/bin /ucrt64/share/qt6/plugins /ucrt64/lib/gdk-pixbuf-2.0 -type f \( -name '*.dll' -o -name '*.exe' \))
SOURCES=()
while IFS= read -r -d '' binary; do
  name=$(basename "$binary")
  [[ -f "$FFMPEG_DIR/bin/$name" ]] && continue
  [ -n "${ORIGIN[$name]:-}" ] && SOURCES+=("${ORIGIN[$name]}")
done < <(find "$DIST_DIR" \( -name '*.exe' -o -name '*.dll' \) -print0)
mapfile -t PACKAGES < <(pacman -Qqo "${SOURCES[@]}" 2>/dev/null | sort -u)

mkdir -p "$DIST_DIR/licenses/bundled"
{
  echo "# Bundled runtime packages"
  echo
  echo "FFmpeg is built from the upstream release listed in [its build configuration](ffmpeg/BUILD-CONFIGURATION.txt),"
  echo "which includes the exact version, corresponding source and configure flags (GPL-3.0-or-later)."
  echo
  echo "These MSYS2 packages provide the DLLs and programs shipped with this build of mamPod."
  echo "Each package's own license files are in \`licenses/bundled/<package>/\`."
  echo "Source code for each exact version is available from MSYS2: the package page links to its"
  echo "build recipe, and https://repo.msys2.org/mingw/sources/ holds the source archives."
  echo
  echo "| Package | Version | License | Package page |"
  echo "| --- | --- | --- | --- |"
  for pkg in "${PACKAGES[@]}"; do
    version=$(pacman -Q "$pkg" | cut -d' ' -f2)
    license=$(pacman -Qi "$pkg" | sed -n 's/^Licenses *: *//p')
    short=${pkg#mingw-w64-ucrt-x86_64-}
    echo "| $short | $version | $license | https://packages.msys2.org/packages/$pkg |"
    if [ -d "/ucrt64/share/licenses/$short" ]; then
      cp -r "/ucrt64/share/licenses/$short" "$DIST_DIR/licenses/bundled/"
    fi
  done
} > "$DIST_DIR/licenses/BUNDLED_PACKAGES.md"

echo "Bundled ${#PACKAGES[@]} MSYS2 packages from $PREFIX"
echo "Done: $DIST_DIR ($(du -sh "$DIST_DIR" | cut -f1))"
