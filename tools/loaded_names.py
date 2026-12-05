# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright (C) 2026 the SonicDreamTeam-PS5 contributors
"""Compares DLL load lists (Wine +loaddll paths, one per line). usage: loaded_names.py PS5_LIST PC_LIST"""
import sys

def names(path):
    out = set()
    for line in open(path, encoding='utf-8'):
        p = line.strip().replace('\\\\', '\\').lower()
        if '\\windows\\system32\\' in p:
            out.add(p.split('\\windows\\system32\\', 1)[1])
    return out

ps5, pc = names(sys.argv[1]), names(sys.argv[2])
print('ps5', len(ps5), 'pc', len(pc), 'union', len(ps5 | pc))
print('PS5 only:', ' '.join(sorted(ps5 - pc)))
print('PC only:', ' '.join(sorted(pc - ps5)))
print('PS5:', ' '.join(sorted(ps5)))
