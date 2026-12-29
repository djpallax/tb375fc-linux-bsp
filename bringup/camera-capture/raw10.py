#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Turn a packed RAW10 frame of a TB375FC camera into a PNG.

usage: raw10.py frame.raw out.png [bayer] [lsb|mipi]
bayer is the order of the first two rows, such as BGGR.
"""
import struct, sys, zlib
import numpy as np

# Rear and front, told apart by the size of the file
MODES = {5264 * 3120: (4208, 3120, 5264), 4080 * 2448: (3264, 2448, 4080)}


def unpack(data, layout):
    W, H, STRIDE = MODES[len(data)]
    b = np.frombuffer(data, np.uint8).reshape(H, STRIDE)[:, :W * 10 // 8]
    b = b.reshape(H, -1, 5).astype(np.uint16)
    out = np.empty((H, W // 4, 4), np.uint16)
    for i in range(4):
        if layout == 'lsb':
            out[..., i] = (b[..., i] | b[..., i + 1] << 8) >> 2 * i & 1023
        else:
            out[..., i] = b[..., i] << 2 | b[..., 4] >> 2 * i & 3
    return out.reshape(H, W)


def png(path, rgb):
    h, w, _ = rgb.shape
    rows = np.concatenate([np.zeros((h, 1), np.uint8), rgb.reshape(h, -1)], 1)
    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>2I5B', w, h, 8, 2, 0, 0, 0))
                + chunk(b'IDAT', zlib.compress(rows.tobytes(), 6)) + chunk(b'IEND', b''))


def main():
    src, dst = sys.argv[1:3]
    bayer = sys.argv[3] if len(sys.argv) > 3 else 'BGGR'
    layout = sys.argv[4] if len(sys.argv) > 4 else 'lsb'
    raw = unpack(open(src, 'rb').read(), layout)
    # Neighbours of one color should be alike; a wrong layout looks like noise
    d = np.abs(np.diff(raw[::2, ::2].astype(int), axis=1)).mean()
    print(f'{layout}: min {raw.min()} max {raw.max()} mean {raw.mean():.1f} step {d:.1f}')
    p = {(0, 0): raw[::2, ::2], (0, 1): raw[::2, 1::2],
         (1, 0): raw[1::2, ::2], (1, 1): raw[1::2, 1::2]}
    acc = {'R': [], 'G': [], 'B': []}
    for i, c in enumerate(bayer):
        acc[c].append(p[divmod(i, 2)].astype(np.float32))
    rgb = np.stack([sum(acc[c]) / len(acc[c]) for c in 'RGB'], -1)
    print('means R G B', rgb.mean((0, 1)).round(1))
    rgb = np.clip(rgb - 64, 0, None)            # black level
    rgb *= rgb.mean() / np.maximum(rgb.mean((0, 1)), 1e-3)
    top = np.percentile(rgb, 99.5) or 1
    png(dst, (np.clip(rgb / top, 0, 1) ** (1 / 2.2) * 255).astype(np.uint8))


if __name__ == '__main__':
    main()
