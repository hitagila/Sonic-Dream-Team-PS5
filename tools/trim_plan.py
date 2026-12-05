# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright (C) 2026 the SonicDreamTeam-PS5 contributors
"""Decides what to keep in the prefix's drive_c for Sonic Dream Team on the PS5.

usage: trim_plan.py TREE PS5_LOADDLL PC_LOADDLL OUT_REMOVE
TREE: ftp_tree.py output for drive_c. Writes the paths to remove (files first, then folders,
deepest first) and prints a summary. Keeps:
- every system32 DLL either run loaded (PS5 +loaddll, PC +loaddll), plus a safety set
- system32 data files (*.nls, *.tlb, *.json, ...) and the wbem/spool folders
- DXVK, mfdecoder.dll, version.dll (+ Wine's own as version.dll.wine)
- windows/win.ini, system.ini, globalization/, resources/themes/ (theme in use)
- winsxs: the 64-bit common controls the game loads, and its manifest
- users/*/AppData/LocalLow (the game's Unity logs)
Removes everything else, including syswow64 (32-bit; the game is 64-bit) and empty folders.
"""
import sys

tree, ps5_list, pc_list, out = sys.argv[1:5]
BASE = '/data/homebrew/PPSA99977/resources/prefixes/sonic-dream-team/drive_c/'

def loaded(path):
    out = set()
    for line in open(path, encoding='utf-8'):
        p = line.strip().replace('\\\\', '\\').lower()
        if '\\windows\\system32\\' in p:
            out.add(p.split('\\windows\\system32\\', 1)[1].replace('\\', '/'))
    return out

SAFETY = {
    # ours and DXVK
    'mfdecoder.dll', 'version.dll', 'version.dll.wine', 'd3d8.dll', 'd3d9.dll', 'd3d10core.dll', 'd3d11.dll', 'dxgi.dll',
    # loaded on demand: crash reports, controllers, audio, dialogs, shaders, codecs
    'dbghelp.dll', 'psapi.dll', 'dinput.dll', 'dinput8.dll', 'xinput1_1.dll', 'xinput1_2.dll', 'xinput1_3.dll',
    'xinput1_4.dll', 'xinput9_1_0.dll', 'hid.dll', 'winmm.dll', 'msacm32.dll', 'mmdevapi.dll', 'dsound.dll',
    'audioses.dll', 'comctl32.dll', 'comdlg32.dll', 'd3dcompiler_47.dll', 'd3dcompiler_43.dll', 'dxcore.dll',
    'mfplat.dll', 'mf.dll', 'mfreadwrite.dll', 'mfmediaengine.dll', 'msmpeg2vdec.dll', 'msauddecmft.dll',
    'resampledmo.dll', 'colorcnv.dll', 'msvproc.dll', 'rtworkq.dll', 'winedmo.dll', 'mfmp4srcsnk.dll', 'mfsrcsnk.dll',
    'windowscodecs.dll', 'userenv.dll', 'profapi.dll', 'powrprof.dll', 'wtsapi32.dll', 'netapi32.dll', 'secur32.dll',
    'sspicli.dll', 'wintrust.dll', 'imagehlp.dll', 'ntdll.dll', 'kernel32.dll', 'kernelbase.dll', 'win32u.dll',
    'user32.dll', 'gdi32.dll', 'ucrtbase.dll', 'msvcrt.dll', 'vulkan-1.dll', 'winevulkan.dll', 'opengl32.dll',
    'dwrite.dll', 'd2d1.dll', 'usp10.dll', 'msimg32.dll', 'shell32.dll', 'shlwapi.dll', 'ole32.dll', 'oleaut32.dll',
    'combase.dll', 'rpcrt4.dll', 'sechost.dll', 'advapi32.dll', 'bcrypt.dll', 'bcryptprimitives.dll', 'ncrypt.dll',
    'crypt32.dll', 'cryptbase.dll', 'rsaenh.dll', 'iphlpapi.dll', 'ws2_32.dll', 'nsi.dll', 'dnsapi.dll',
    'winhttp.dll', 'wininet.dll', 'urlmon.dll', 'setupapi.dll', 'cfgmgr32.dll', 'devobj.dll', 'imm32.dll',
    'uxtheme.dll', 'dwmapi.dll', 'propsys.dll', 'shcore.dll', 'avrt.dll', 'winspool.drv', 'compstui.dll',
    'mpr.dll', 'actxprxy.dll', 'coml2.dll', 'jsproxy.dll', 'xaudio2_7.dll', 'xaudio2_8.dll', 'xaudio2_9.dll',
    'x3daudio1_7.dll', 'msctf.dll', 'textinputframework.dll', 'apphelp.dll', 'wldp.dll',
}
DATA_EXT = ('.nls', '.tlb', '.json', '.wine', '.drv', '.acm')
keep_s32 = {n.lower() for n in SAFETY} | loaded(ps5_list) | loaded(pc_list)

rows = [l.rstrip('\n').split(' ', 2) for l in open(tree, encoding='utf-8')]
files = [(int(s), p[len(BASE):]) for t, s, p in rows if t == 'f']
dirs = [p[len(BASE):] for t, s, p in rows if t == 'd']

def keep(rel):
    r = rel.lower()
    if r.startswith('windows/system32/'):
        n = r[len('windows/system32/'):]
        if n.startswith(('wbem/', 'spool/')): return True
        if '/' in n: return False                      # drivers/, mui/, catroot/, tasks/ ...
        return n in keep_s32 or n.endswith(DATA_EXT)
    if r in ('windows/win.ini', 'windows/system.ini'): return True
    if r.startswith(('windows/globalization/', 'windows/resources/themes/')): return True
    if r.startswith('windows/winsxs/'):
        return 'amd64_microsoft.windows.common-controls_6595b64144ccf1df_6.0.2600.2982' in r
    if r.startswith('users/') and '/appdata/locallow/' in r: return True
    return False

kept = [(s, f) for s, f in files if keep(f)]
gone = [(s, f) for s, f in files if not keep(f)]
kept_dirs = set()
for s, f in kept:
    parts = f.split('/')
    for i in range(1, len(parts)): kept_dirs.add('/'.join(parts[:i]))
gone_dirs = sorted((d for d in dirs if d not in kept_dirs), key=lambda d: -d.count('/'))
with open(out, 'w', encoding='utf-8') as o:
    for s, f in gone: o.write('f ' + BASE + f + '\n')
    for d in gone_dirs: o.write('d ' + BASE + d + '\n')

mb = lambda x: sum(s for s, _ in x) / 2**20
print(f'keep   {len(kept):5} files {mb(kept):6.1f} MB, {len(kept_dirs)} folders')
print(f'remove {len(gone):5} files {mb(gone):6.1f} MB, {len(gone_dirs)} folders')
from collections import defaultdict
g = defaultdict(lambda: [0, 0])
for s, f in gone:
    k = '/'.join(f.split('/')[:2]); g[k][0] += 1; g[k][1] += s
for k, (n, s) in sorted(g.items(), key=lambda x: -x[1][1]): print(f'   remove {n:4} files {s/2**20:6.1f} MB  {k}')
g = defaultdict(lambda: [0, 0])
for s, f in kept:
    k = '/'.join(f.split('/')[:2]); g[k][0] += 1; g[k][1] += s
for k, (n, s) in sorted(g.items(), key=lambda x: -x[1][1]): print(f'   keep   {n:4} files {s/2**20:6.1f} MB  {k}')
missing = sorted(n for n in keep_s32 if not any(f.lower() == 'windows/system32/' + n for _, f in files))
print('kept names not present (fine):', len(missing))
