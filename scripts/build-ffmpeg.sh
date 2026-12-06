#!/usr/bin/env bash
# Build the Windows ffmpeg executable and the shared libraries Qt Multimedia uses.
# Run from the repository root in an MSYS2 UCRT64 shell.
set -euo pipefail

version=9.1
# Verified against the FFmpeg release signing key (FCF986EA15E6E293A5644F10B4322F04D67658D8).
sha256=1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433
archive=ffmpeg-$version.tar.xz
url=https://ffmpeg.org/releases/$archive
output="$PWD/build/ffmpeg"
sources="$PWD/build/ffmpeg-source"
build_key=$(sha256sum "$0" | cut -d' ' -f1)

if [[ ${MSYSTEM:-} != UCRT64 ]]; then
  echo "Run this script in the MSYS2 UCRT64 shell." >&2
  exit 1
fi

if [[ -x "$output/bin/ffmpeg.exe" && -f "$output/build-key" && $(cat "$output/build-key") == "$build_key" ]]; then
  exit 0
fi

mkdir -p "$sources" "$output"
if [[ ! -f "$sources/$archive" ]]; then
  curl --fail --silent --show-error --location --proto '=https' --retry 3 -o "$sources/$archive.part" "$url"
  mv "$sources/$archive.part" "$sources/$archive"
fi
if ! (cd "$sources" && echo "$sha256  $archive" | sha256sum --check); then
  rm -f "$sources/$archive"
  exit 1
fi

work=$(mktemp -d "$sources/build.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
tar -xJf "$sources/$archive" -C "$work"
cd "$work/ffmpeg-$version"

audio=aac,aac_fixed,aac_latm,ac3,alac,ape,dca,dsd_lsbf,dsd_lsbf_planar,dsd_msbf,dsd_msbf_planar
audio+=,eac3,flac,mlp,mp2,mp3,mp3float,opus,truehd,tta,vorbis,wavpack,wmav1,wmav2,wmapro,wmalossless
pcm=pcm_alaw,pcm_mulaw,pcm_s8,pcm_u8,pcm_s16be,pcm_s16le,pcm_s24be,pcm_s24le,pcm_s32be,pcm_s32le
pcm+=,pcm_s64be,pcm_s64le,pcm_f32be,pcm_f32le,pcm_f64be,pcm_f64le,pcm_s16le_planar,pcm_s24le_planar
pcm+=,pcm_s8_planar,pcm_s16be_planar,pcm_s32le_planar,adpcm_ima_qt,adpcm_ima_wav,adpcm_ms

# Keep the Windows DLL ABI for Qt's plugin. ffmpeg.exe can share those DLLs;
# libavfilter adds only the CLI's filters. zlib is already used by mamPod.
./configure \
  --prefix=/ffmpeg --target-os=mingw32 --arch=x86_64 \
  --enable-shared --disable-static --enable-gpl --enable-version3 \
  --disable-autodetect --disable-everything --disable-doc --disable-debug \
  --disable-network --disable-avdevice --disable-ffplay --disable-ffprobe \
  --enable-zlib \
  --enable-decoder="$audio,$pcm,h264,mpeg4,mjpeg,png" \
  --enable-encoder=aac,alac,pcm_s16le \
  --enable-demuxer=aac,aiff,ape,asf,dsf,flac,loas,m4v,matroska,mov,mp3,ogg,tta,wav,wv \
  --enable-muxer=ipod,mov,mp4,null,pcm_s16le \
  --enable-parser=aac,aac_latm,ac3,dca,flac,h264,mjpeg,mlp,mpeg4video,mpegaudio,opus,png,vorbis \
  --enable-protocol=file,pipe \
  --enable-filter=aresample,scale,ebur128

make -j "${FFMPEG_JOBS:-$(nproc)}"
make install DESTDIR="$work/install"

mkdir -p "$work/install/ffmpeg/licenses"
cp COPYING.GPLv3 LICENSE.md "$work/install/ffmpeg/licenses/"
{
  echo "FFmpeg $version, built by mamPod from the unmodified upstream source."
  echo "Corresponding source: $url"
  echo "Source archive SHA-256: $sha256"
  echo "Build script: scripts/build-ffmpeg.sh in the corresponding mamPod source release."
  echo
  bin="$work/install/ffmpeg/bin"
  "$bin/ffmpeg.exe" -version
  "$bin/ffmpeg.exe" -buildconf
} > "$work/install/ffmpeg/licenses/BUILD-CONFIGURATION.txt" 2>&1

# Publish only a complete runtime. The cache excludes headers and import libraries.
rm -f "$output/build-key"
mkdir -p "$output/bin" "$output/licenses"
rm -f "$output/bin/"*.dll
cp "$work/install/ffmpeg/bin/"*.{dll,exe} "$output/bin/"
cp "$work/install/ffmpeg/licenses/"* "$output/licenses/"
echo "$build_key" > "$output/build-key"
