#!/bin/bash
# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright (C) 2026 the SonicDreamTeam-PS5 contributors
# Builds the Sonic Dream Team title: prospero-win v0.3.0 as a single-program title under its own
# title ID (PPSA99977), data under /data/homebrew/PPSA99977/resources, fixed profile
# sonic-dream-team, no loading spinner, with the Lapy /data helper built for that title ID.
# usage: build-title.sh OUT
#   PW               prospero-win checkout at tag v0.3.0 (commit 404cac6), no local changes
#   LAPY             PS5-Lapy-JB-Daemon checkout (tag v0.3.2-experimental is checked out)
#   PS5_PAYLOAD_SDK  the PS5 payload SDK (default /opt/ps5-payload-sdk)
# Writes OUT/eboot.bin, OUT/lapy.elf, OUT/lapy-manifest.json, OUT/sce_sys/{param.json,icon0.png}.
# prospero-win's checkout is put back as it was afterwards.
set -eo pipefail
D=$(cd "$(dirname "$0")" && pwd)
OUT=$(mkdir -p "$1" && cd "$1" && pwd)
TITLE=PPSA99977
: "${PW:?set PW to a prospero-win v0.3.0 checkout}" "${LAPY:?set LAPY to a PS5-Lapy-JB-Daemon checkout}"
export PS5_PAYLOAD_SDK=${PS5_PAYLOAD_SDK:-/opt/ps5-payload-sdk}
[ "$(git -C "$PW" rev-parse --short=7 HEAD)" = 404cac6 ] || echo "warning: $PW is not at v0.3.0 (404cac6)" >&2

# 1. the /data helper for this title ID
cd "$LAPY"; git checkout -q v0.3.2-experimental
make owned-helper TARGET_TITLE=$TITLE LOGGING_CLIENT="$PW/native/ps5log"
H=$OUT/.lapy; rm -rf "$H"; mkdir -p "$H"
cp build/owned_root_helper-$TITLE/lapy.elf build/owned_root_helper-$TITLE/lapy-manifest.json "$H/"
printf '{"tag_name":"v0.3.2-experimental built for %s","draft":false}\n' $TITLE > "$H/release.json"

# 2. prospero-win with the no-spinner patch, using the local helper instead of downloading one
cd "$PW"
git diff --quiet || { echo "$PW has local changes" >&2; exit 1; }
trap 'cd "$PW"; git checkout -- native/wine64_main.c; rm -f tools/build_native_local.sh' EXIT
git apply "$D/0001-no-loading-spinner.patch"
python3 - <<'PY'
s = open('tools/build_native.sh').read()
old = ('python3 "$root/tools/fetch_lapy_helper.py" \\\n'
       '    --repo mpereiraesaa/PS5-Lapy-JB-Daemon --tag "$lapy_release" \\\n'
       '    --sha256 "$lapy_elf_sha256" --out "$helper_download"\n')
assert s.count(old) == 1, 'fetch step not found in tools/build_native.sh'
open('tools/build_native_local.sh', 'w').write(s.replace(old, 'cp "$PW_LAPY_LOCAL"/* "$helper_download"/\n'))
PY
export PW_TITLE_ID=$TITLE PW_TITLE_NAME="Sonic Dream Team" PW_FIXED_PROFILE=sonic-dream-team \
       PW_DATA_ROOT=/data/homebrew/$TITLE/resources PW_LAPY_RELEASE=local PW_LAPY_LOCAL=$H \
       PW_TITLE_ICON=$D/icon0.png PS5LOG_DEV_CONF=/nonexistent
bash tools/build_native_local.sh
B=$PW/dist/$TITLE
mkdir -p "$OUT/sce_sys"
cp "$B/eboot.bin" "$B/lapy.elf" "$OUT/"
cp "$H/lapy-manifest.json" "$OUT/"
cp "$B/sce_sys/param.json" "$B/sce_sys/icon0.png" "$OUT/sce_sys/"
rm -rf "$H"
ls -la "$OUT" "$OUT/sce_sys"
