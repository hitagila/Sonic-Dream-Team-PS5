#!/bin/bash
# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright (C) 2026 the SonicDreamTeam-PS5 contributors
# Builds a minimal LGPL-only FFmpeg n7.1.1 (static, x86_64 Windows, mingw-w64) for mfdecoder:
# MP4/MOV demuxer, H.264, HEVC and AAC decoders, swscale, swresample. HEVC is on because FFmpeg
# 7.1 only builds a helper the H.264 decoder needs when HEVC is enabled too.
# No GPL, no non-free parts. Needs git, make, nasm and x86_64-w64-mingw32-gcc.
#   FFMPEG_SRC  where to clone FFmpeg      (default: ../build/ffmpeg-src)
#   FFMPEG_WIN  where to install it        (default: ../build/ffmpeg-win)
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
TAG=n7.1.1
SRC=${FFMPEG_SRC:-$ROOT/build/ffmpeg-src}
I=${FFMPEG_WIN:-$ROOT/build/ffmpeg-win}
B=$ROOT/build/ffmpeg-obj
command -v nasm >/dev/null || { echo "nasm is missing (apt install nasm)" >&2; exit 1; }
if [ -f "$I/lib/libavcodec.a" ]; then echo "FFmpeg already built in $I"; exit 0; fi
[ -d "$SRC/.git" ] || git clone -q --depth 1 --branch $TAG https://git.ffmpeg.org/ffmpeg.git "$SRC"
git -C "$SRC" log -1 --format='ffmpeg %h %s'
rm -rf "$B"; mkdir -p "$B"; cd "$B"
"$SRC/configure" --prefix="$I" --enable-cross-compile --target-os=mingw32 --arch=x86_64 \
  --cross-prefix=x86_64-w64-mingw32- --pkg-config=false \
  --disable-everything --disable-programs --disable-doc --disable-network --disable-autodetect \
  --disable-avdevice --disable-avfilter --disable-postproc --disable-debug \
  --enable-static --disable-shared --enable-w32threads \
  --enable-demuxer=mov --enable-decoder=h264,hevc,aac,aac_fixed --enable-parser=h264,hevc,aac \
  --enable-bsf=h264_mp4toannexb --enable-protocol=file \
  --enable-swscale --enable-swresample \
  --extra-cflags='-O2' > "$B/configure.log"
grep -E '^License' "$B/configure.log"
make -j"$(nproc)" > "$B/make.log" 2>&1
make install > /dev/null
ls "$I/lib"
