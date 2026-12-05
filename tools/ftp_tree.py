#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright (C) 2026 the SonicDreamTeam-PS5 contributors
"""Walk a folder on the PS5 over FTP and write 'type size path' lines. usage: ftp_tree.py HOST PORT ROOT OUT"""
import ftplib, sys
h, p, root, out = sys.argv[1], int(sys.argv[2]), sys.argv[3].rstrip('/'), sys.argv[4]
f = ftplib.FTP(); f.connect(h, p, timeout=60); f.login()
rows = []
def walk(d):
    lines = []; f.retrlines(f'LIST {d}/', lines.append)
    for l in lines:
        parts = l.split(None, 8)
        if len(parts) < 9 or parts[8] in ('.', '..'): continue
        path = d + '/' + parts[8]
        if l.startswith('d'):
            rows.append(('d', 0, path)); walk(path)
        else:
            rows.append(('f', int(parts[4]), path))
walk(root)
with open(out, 'w', encoding='utf-8') as o:
    for t, s, pth in rows: o.write(f'{t} {s} {pth}\n')
print(len(rows), 'entries,', sum(s for t, s, _ in rows if t == 'f') // 2**20, 'MB')
