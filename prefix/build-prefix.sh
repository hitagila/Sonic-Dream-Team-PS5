#!/bin/bash
# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright (C) 2026 the SonicDreamTeam-PS5 contributors
# Builds the app's resources/ folder: the profile and the trimmed Wine prefix.
# usage: build-prefix.sh WINE_HOST DXVK_DIR OUT
#   WINE_HOST  prospero-win's host Wine install (tools/build_host_wine.sh in a v0.3.0 checkout
#              puts it in .deps/wine-host/install)
#   DXVK_DIR   the extracted DXVK 2.6.2 release (the folder holding x64/)
#   OUT        the resources folder to write; it is replaced
# manifest.tsv lists every file of drive_c: its path, where it comes from (wine:, dxvk:, build:
# or template) and the SHA-256 of the file that was tested on the console. A different hash only
# gives a warning: it means your Wine or DLL build differs from the tested one.
set -euo pipefail
D=$(cd "$(dirname "$0")" && pwd); ROOT=$(dirname "$D")
WINE=$1; DXVK=$2; OUT=$3
P=$OUT/prefixes/sonic-dream-team
rm -rf "$OUT"; mkdir -p "$OUT/profiles" "$P"
cp "$D/profiles/"* "$OUT/profiles/"
cp -a "$D/template/." "$P/"
mkdir -p "$P/drive_c"
n=0; warn=0
while IFS=$'\t' read -r rel src sha; do
  case $src in
    wine:*) f=$WINE/${src#wine:} ;;
    dxvk:*) f=$DXVK/${src#dxvk:} ;;
    build:mfdecoder) f=$ROOT/mfdecoder/mfdecoder.dll ;;
    build:sdtfix) f=$ROOT/sdtfix/version.dll ;;
    template) f=$D/template/drive_c/$rel ;;
    *) echo "unknown source $src" >&2; exit 1 ;;
  esac
  [ -f "$f" ] || { echo "missing: $f (for $rel)" >&2; exit 1; }
  mkdir -p "$P/drive_c/$(dirname "$rel")"
  [ "$src" = template ] || cp "$f" "$P/drive_c/$rel"
  got=$(sha256sum "$P/drive_c/$rel" | cut -d' ' -f1)
  [ "$got" = "$sha" ] || { echo "warning: $rel differs from the tested build"; warn=$((warn+1)); }
  n=$((n+1))
done < "$D/manifest.tsv"
echo "prefix: $n files in drive_c, $warn differ from the tested build"
du -sh "$OUT"
