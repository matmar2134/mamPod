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

# Qt plugins (platform, styles, image formats) and Qt DLLs.
windeployqt6 --release --no-translations --no-system-d3d-compiler --no-opengl-sw \
  --no-compiler-runtime "$DIST_DIR/mamPod.exe"

# Every remaining DLL the executable or its plugins load from MSYS2
# (GLib, libplist, SQLite, zlib, the GCC runtime, ...).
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

# Licenses must ship with every binary distribution.
cp LICENSE THIRD_PARTY_NOTICES.md "$DIST_DIR/"
cp -r licenses "$DIST_DIR/"

echo "Done: $DIST_DIR ($(du -sh "$DIST_DIR" | cut -f1))"
