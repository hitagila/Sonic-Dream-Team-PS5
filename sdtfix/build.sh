#!/bin/bash
# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright (C) 2026 the SonicDreamTeam-PS5 contributors
# Builds sdtfix's version.dll (x86_64 Windows).
# Fixed image base, so a rebuild is byte-identical to the tested DLL.
set -euo pipefail
D=$(cd "$(dirname "$0")" && pwd)
x86_64-w64-mingw32-gcc -O2 -Wall -shared -o "$D/version.dll" "$D/version.c" "$D/version.def" \
  -static-libgcc -Wl,--no-insert-timestamp,--image-base=0x2ff6f0000 -s
ls -la "$D/version.dll"
