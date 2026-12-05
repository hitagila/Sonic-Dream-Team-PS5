#!/bin/bash
# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright (C) 2026 the SonicDreamTeam-PS5 contributors
# Builds the Sonic Dream Team app for the PS5 into out/PPSA99977. See README.md.
# usage: ./build.sh [dlls|prefix|title|all]       (default: all)
#   dlls    mfdecoder.dll and version.dll                  needs: mingw-w64, nasm, git
#   prefix  dlls + out/resources (profile, Wine prefix)     needs also: PW with host Wine built
#   title   out/title (eboot.bin, lapy.elf, sce_sys)       needs: PW, LAPY, PS5_PAYLOAD_SDK
#   all     everything, assembled into out/PPSA99977       needs also: PW_RELEASE
# Environment:
#   PW               prospero-win checkout at tag v0.3.0
#   WINE_HOST        host Wine install (default: $PW/.deps/wine-host/install)
#   LAPY             PS5-Lapy-JB-Daemon checkout
#   PS5_PAYLOAD_SDK  default /opt/ps5-payload-sdk
#   PW_RELEASE       the extracted prospero-win v0.3.0 release folder (PPSA99995)
#   FFMPEG_WIN       an FFmpeg already built by mfdecoder/build-ffmpeg.sh (optional)
set -euo pipefail
ROOT=$(cd "$(dirname "$0")" && pwd)
OUT=$ROOT/out
what=${1:-all}
DXVK_URL=https://github.com/doitsujin/dxvk/releases/download/v2.6.2/dxvk-2.6.2.tar.gz
DXVK_SHA=17761876556afd55736cb895d184f5a1c55d43350f1b1e3b129f8d28706d7992
FFMPEG_TARBALL=https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz

dlls() {
  bash "$ROOT/mfdecoder/build-ffmpeg.sh"
  bash "$ROOT/mfdecoder/build.sh"
  bash "$ROOT/sdtfix/build.sh"
}

dxvk() {
  local d=$ROOT/build/dxvk
  if [ ! -d "$d/dxvk-2.6.2/x64" ]; then
    mkdir -p "$d"
    curl -sSL -o "$d/dxvk-2.6.2.tar.gz" "$DXVK_URL"
    echo "$DXVK_SHA  $d/dxvk-2.6.2.tar.gz" | sha256sum -c -
    tar xzf "$d/dxvk-2.6.2.tar.gz" -C "$d"
  fi
}

prefix() {
  : "${PW:?set PW to a prospero-win v0.3.0 checkout}"
  local wine=${WINE_HOST:-$PW/.deps/wine-host/install}
  [ -d "$wine/usr/lib/wine/x86_64-windows" ] || {
    echo "no host Wine in $wine: run tools/build_host_wine.sh in $PW first" >&2; exit 1; }
  dxvk
  bash "$ROOT/prefix/build-prefix.sh" "$wine" "$ROOT/build/dxvk/dxvk-2.6.2" "$OUT/resources"
}

title() {
  bash "$ROOT/title/build-title.sh" "$OUT/title"
  [ -f "$OUT/title/pic0.dds" ] || python3 "$ROOT/title/make_bc7_dds.py" "$ROOT/title/pic0.png" "$OUT/title/pic0.dds"
}

app() {
  : "${PW_RELEASE:?set PW_RELEASE to the extracted prospero-win v0.3.0 release folder (PPSA99995)}"
  local A=$OUT/PPSA99977
  rm -rf "$A"; cp -a "$PW_RELEASE" "$A"
  # 32-bit Wine: only used for PE32 programs; the game is 64-bit. Antivirus tools also
  # often flag these Wine builds as false positives.
  rm -rf "$A/win/wine/lib/wine/i386-windows"
  cp "$OUT/title/eboot.bin" "$OUT/title/lapy.elf" "$A/"
  cp "$OUT/title/sce_sys/param.json" "$OUT/title/sce_sys/icon0.png" "$A/sce_sys/"
  cp "$OUT/title/pic0.dds" "$A/sce_sys/pic0.dds"; cp "$OUT/title/pic0.dds" "$A/sce_sys/pic1.dds"
  mkdir -p "$A/SONIC-BUILD/source"
  cp "$ROOT/title/0001-no-loading-spinner.patch" "$OUT/title/lapy-manifest.json" "$A/SONIC-BUILD/"
  # the corresponding source travels with the binaries: this project, and the FFmpeg release
  # mfdecoder.dll links statically
  (cd "$ROOT" && tar cf - --exclude=./build --exclude=./out --exclude='*.dll' .) | tar xf - -C "$A/SONIC-BUILD/source"
  mkdir -p "$ROOT/build"; [ -f "$ROOT/build/ffmpeg-7.1.1.tar.xz" ] || curl -sSL -o "$ROOT/build/ffmpeg-7.1.1.tar.xz" "$FFMPEG_TARBALL"
  cp "$ROOT/build/ffmpeg-7.1.1.tar.xz" "$A/SONIC-BUILD/source/"
  cp -r "$ROOT/LICENSES/ffmpeg" "$ROOT/LICENSES/dxvk" "$A/LICENSES/"
  cp "$ROOT/README.md" "$A/SONIC-DREAM-TEAM-README.md"
  cp -a "$OUT/resources" "$A/resources"
  mkdir -p "$A/game"
  printf 'Put the unmodified Project Dream PC files here (ProjectDream.exe, UnityPlayer.dll,\nGameAssembly.dll, ProjectDream_Data/ ...). Leave out MelonLoader: version.dll, MelonLoader/,\nMods/, Plugins/, UserData/, UserLibs/. See SONIC-DREAM-TEAM-README.md.\n' > "$A/game/PUT-GAME-FILES-HERE.txt"
  du -sh "$A"
}

case $what in
  dlls) dlls ;;
  prefix) dlls; prefix ;;
  title) title ;;
  all) dlls; prefix; title; app ;;
  *) sed -n '2,15p' "$0"; exit 1 ;;
esac
