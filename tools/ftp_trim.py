#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright (C) 2026 the SonicDreamTeam-PS5 contributors
"""Moves the paths in a trim_plan.py list out of the prefix into a backup folder on the PS5,
or back again, or deletes the backup.

usage: ftp_trim.py HOST PORT LIST move|restore|purge
Backup: /data/sdt-backup/drive_c-trim/<path below drive_c> (outside /data/homebrew, so the
installer doesn't pick it up). Moves are renames on the same disk, so they are instant."""
import ftplib, sys

host, port, listfile, mode = sys.argv[1], int(sys.argv[2]), sys.argv[3], sys.argv[4]
BASE = '/data/homebrew/PPSA99977/resources/prefixes/sonic-dream-team/drive_c/'
BACKUP = '/data/sdt-backup/drive_c-trim/'
items = [l.rstrip('\n').split(' ', 1) for l in open(listfile, encoding='utf-8') if l.strip()]
files = [p for t, p in items if t == 'f']
dirs = [p for t, p in items if t == 'd']          # deepest first

ftp = ftplib.FTP(); ftp.connect(host, port, timeout=60); ftp.login()

def ok(cmd):
    try:
        r = ftp.sendcmd(cmd)
    except ftplib.error_reply as e:              # this server answers some commands with 226
        r = str(e)
    except ftplib.error_perm as e:
        return str(e)
    return r if r[:1] in '23' else 'ERR ' + r

made = set()
def mkdirs(path):
    cur = ''
    for part in path.strip('/').split('/'):
        cur += '/' + part
        if cur in made: continue
        ok('MKD ' + cur); made.add(cur)

def rename(a, b):
    r = ok('RNFR ' + a)
    if r.startswith(('ERR', '5')): return r
    return ok('RNTO ' + b)

errors = 0
if mode == 'move':
    for i, p in enumerate(files):
        dst = BACKUP + p[len(BASE):]
        mkdirs(dst.rsplit('/', 1)[0])
        r = rename(p, dst)
        if r.startswith(('ERR', '5')): errors += 1; print('move failed', p, r)
        if i % 200 == 0: print('moved', i, 'of', len(files), flush=True)
    for d in dirs:
        r = ok('RMD ' + d)
        if r.startswith(('ERR', '5')): errors += 1; print('rmdir failed', d, r)
elif mode == 'restore':
    for d in reversed(dirs): mkdirs(d)
    for p in files:
        mkdirs(p.rsplit('/', 1)[0])
        r = rename(BACKUP + p[len(BASE):], p)
        if r.startswith(('ERR', '5')): errors += 1; print('restore failed', p, r)
elif mode == 'purge':
    for p in files:
        r = ok('DELE ' + BACKUP + p[len(BASE):])
        if r.startswith(('ERR', '5')): errors += 1; print('delete failed', p, r)
    # remove the backup's folders, deepest first
    bdirs = sorted({(BACKUP + p[len(BASE):]).rsplit('/', 1)[0] for p in files}, key=lambda d: -d.count('/'))
    allb = set()
    for d in bdirs:
        while d.startswith(BACKUP.rstrip('/')) and len(d) >= len(BACKUP.rstrip('/')):
            allb.add(d); d = d.rsplit('/', 1)[0]
    for d in sorted(allb, key=lambda d: -d.count('/')): ok('RMD ' + d)
print(mode, 'done:', len(files), 'files,', len(dirs), 'folders,', errors, 'errors')
ftp.quit()
