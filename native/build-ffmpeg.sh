#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
root="$PWD"
source_dir="$root/Temp/deps/ffmpeg-7.1.6"
build_dir="$root/Temp/ffmpeg-build"
prefix="$root/Temp/ffmpeg-min"
[[ -f "$source_dir/configure" ]] || { echo 'Extract the verified FFmpeg 7.1.6 release under Temp/deps first.'; exit 1; }
mkdir -p "$build_dir" "$prefix" "$root/Temp/tool-tmp"
export TMPDIR="$root/Temp/tool-tmp"
cd "$build_dir"
"$source_dir/configure" --toolchain=msvc --arch=x86_64 --target-os=win64 \
  --prefix="$prefix" --disable-autodetect --disable-everything \
  --disable-programs --disable-doc --disable-network --disable-debug \
  --disable-asm --disable-avdevice --disable-avfilter --enable-swscale --disable-swresample \
  --disable-shared --enable-static --enable-small --disable-gpl --disable-nonfree --disable-version3 \
  --enable-avformat --enable-avcodec --enable-avutil --enable-demuxer=mpegts \
  --enable-parser=h264,hevc,mpegvideo,mpeg4video,aac,aac_latm,mpegaudio,ac3 \
  --enable-decoder=h264,hevc,mpeg2video,mpeg4,aac,aac_latm,mp2,mp3,ac3,eac3 \
  --extra-cflags='-MT -Os -Gy -Gw' --extra-ldflags='-OPT:REF -OPT:ICF'
"$root/Temp/deps/make/usr/bin/make.exe" -j4
"$root/Temp/deps/make/usr/bin/make.exe" install
cp config.h config_components.h ffbuild/config.mak "$prefix/"
