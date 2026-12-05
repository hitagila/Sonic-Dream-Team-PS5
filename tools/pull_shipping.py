#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright (C) 2026 the SonicDreamTeam-PS5 contributors
"""Copies the console's resources/ (profiles and the Wine prefix) to a local folder for shipping,
leaving out logs, caches, the game's own Unity logs and Wine's runtime socket folder.
usage: pull_shipping.py HOST PORT OUT_DIR"""
import ftplib, os, sys
host, port, out = sys.argv[1], int(sys.argv[2]), sys.argv[3]
ROOT = '/data/homebrew/PPSA99977/resources'
SKIP = ('/logs', '/cache', '/.wineserver', '/AppData/LocalLow/')
f = ftplib.FTP(); f.connect(host, port, timeout=60); f.login()
n = size = 0
def walk(d):
    global n, size
    lines = []; f.retrlines(f'LIST {d}/', lines.append)
    for l in lines:
        parts = l.split(None, 8)
        if len(parts) < 9 or parts[8] in ('.', '..'): continue
        p = d + '/' + parts[8]
        rel = p[len(ROOT):]
        if any(s in rel + '/' for s in SKIP): continue
        local = os.path.join(out, *rel.strip('/').split('/'))
        if l.startswith('d'):
            os.makedirs(local, exist_ok=True); walk(p)
        else:
            os.makedirs(os.path.dirname(local), exist_ok=True)
            with open(local, 'wb') as o: f.retrbinary(f'RETR {p}', o.write)
            n += 1; size += int(parts[4])
walk(ROOT)
print(n, 'files,', size // 2**20, 'MB ->', out)
