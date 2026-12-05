#!/bin/bash
# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright (C) 2026 the SonicDreamTeam-PS5 contributors
# Builds mfdecoder.dll (x86_64 Windows) against the static FFmpeg from build-ffmpeg.sh.
# The image base is fixed (the linker would otherwise derive it from the output path), so a
# rebuild is byte-identical to the tested DLL.
#   FFMPEG_WIN  FFmpeg install folder (default: ../build/ffmpeg-win)
set -euo pipefail
D=$(cd "$(dirname "$0")" && pwd)
I=${FFMPEG_WIN:-$(dirname "$D")/build/ffmpeg-win}
[ -f "$I/lib/libavcodec.a" ] || { echo "FFmpeg not found in $I: run build-ffmpeg.sh first" >&2; exit 1; }
x86_64-w64-mingw32-gcc -O2 -Wall -Wno-unused-function -shared -o "$D/mfdecoder.dll" \
  "$D/mfdecoder.c" "$D/mfdecoder.def" -I"$I/include" -L"$I/lib" \
  -lavformat -lavcodec -lswscale -lswresample -lavutil \
  -lmfplat -lmfuuid -lole32 -luuid -lbcrypt -static-libgcc -Wl,--no-insert-timestamp,--image-base=0x3286c0000 -s
ls -la "$D/mfdecoder.dll"
