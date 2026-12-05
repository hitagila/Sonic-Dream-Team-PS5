#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright (C) 2026 the SonicDreamTeam-PS5 contributors
"""Writes an image as the PS5 home screen's background format: a 3840x2160 BC7 (DXGI 98) DDS
with a DX10 header and one mip, like the pic0.dds/pic1.dds of installed apps. Every block is
BC7 mode 6 (one subset, RGBA endpoints along the block's principal axis, 4-bit indices).
usage: make_bc7_dds.py IN_IMAGE OUT.dds"""
import struct, sys
import numpy as np
from PIL import Image

W, H = 3840, 2160
img = Image.open(sys.argv[1]).convert('RGBA')
if img.size != (W, H):
    img = img.resize((W, H), Image.LANCZOS)
px = np.asarray(img, dtype=np.float64)
blocks = px.reshape(H // 4, 4, W // 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 4)

WEIGHTS = np.array([0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64], dtype=np.int64)

def quantize(e):  # 8-bit endpoints -> 7-bit values + shared p-bit, the p-bit with less error
    best = None
    for p in (0, 1):
        c7 = np.clip(np.round((e - p) / 2), 0, 127).astype(np.int64)
        rec = c7 * 2 + p
        err = np.abs(rec - e).sum(axis=1)
        if best is None:
            best = (c7, np.full(len(e), p), rec, err)
        else:
            take = err < best[3]
            best = (np.where(take[:, None], c7, best[0]), np.where(take, p, best[1]),
                    np.where(take[:, None], rec, best[2]), np.where(take, err, best[3]))
    return best[0], best[1], best[2]

out = bytearray()
CH = 32768
for s in range(0, len(blocks), CH):
    b = blocks[s:s + CH]
    mean = b.mean(axis=1, keepdims=True)
    c = b - mean
    cov = np.einsum('npi,npj->nij', c, c)
    axis = np.ones((len(b), 4))
    for _ in range(8):
        axis = np.einsum('nij,nj->ni', cov, axis)
        axis /= np.linalg.norm(axis, axis=1, keepdims=True) + 1e-12
    t = np.einsum('npi,ni->np', c, axis)
    e0 = np.clip(mean[:, 0] + t.min(axis=1)[:, None] * axis, 0, 255)
    e1 = np.clip(mean[:, 0] + t.max(axis=1)[:, None] * axis, 0, 255)
    q0, p0, r0 = quantize(e0)
    q1, p1, r1 = quantize(e1)
    pal = ((64 - WEIGHTS)[None, :, None] * r0[:, None, :] + WEIGHTS[None, :, None] * r1[:, None, :] + 32) >> 6
    dist = ((b.astype(np.int64)[:, :, None, :] - pal[:, None, :, :]) ** 2).sum(axis=3)
    idx = dist.argmin(axis=2)
    # the first pixel's index is stored in 3 bits: swap the endpoints when it would need 4
    swap = idx[:, 0] >= 8
    q0, q1 = np.where(swap[:, None], q1, q0), np.where(swap[:, None], q0, q1)
    p0, p1 = np.where(swap, p1, p0), np.where(swap, p0, p1)
    idx = np.where(swap[:, None], 15 - idx, idx)
    for k in range(len(b)):
        v = 1 << 6                      # mode 6
        bit = 7
        for ch in range(4):
            v |= int(q0[k, ch]) << bit; bit += 7
            v |= int(q1[k, ch]) << bit; bit += 7
        v |= int(p0[k]) << bit; bit += 1
        v |= int(p1[k]) << bit; bit += 1
        v |= int(idx[k, 0]) << bit; bit += 3
        for i in range(1, 16):
            v |= int(idx[k, i]) << bit; bit += 4
        out += v.to_bytes(16, 'little')

hdr = bytearray(148)
hdr[0:4] = b'DDS '
struct.pack_into('<IIIIIII', hdr, 4, 124, 0xa1007, H, W, W * H, 0, 1)   # as the installed apps' files: linear size, 1 mip
struct.pack_into('<II', hdr, 76, 32, 0x4)          # pixel format: FourCC
hdr[84:88] = b'DX10'
struct.pack_into('<I', hdr, 108, 0x1000)           # caps: texture
struct.pack_into('<IIIII', hdr, 128, 98, 3, 0, 1, 1)  # BC7_UNORM, 2D, array size 1, alpha straight
open(sys.argv[2], 'wb').write(bytes(hdr) + bytes(out))
print('wrote', sys.argv[2], len(hdr) + len(out))
