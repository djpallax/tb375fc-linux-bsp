#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Take a photo with automatic exposure. usage: shot.py rear|front out.raw

Needs the capture module loaded with arm_only=N. Only the standard library is
used, because it runs on the tablet.
"""
import sys
import time

PARAMS = '/sys/module/tb375fc_camera_capture/parameters/'
DEBUG = '/sys/kernel/debug/tb375fc-camera/'
BLACK, TARGET, CLIP = 64, 180, 1000
# number, stride, height, longest exposure of the mode in the sensor's units
CAMERAS = {'rear': (0, 5264, 3120, 3180), 'front': (1, 4080, 2448, 4992)}


def param(name, value):
    with open(PARAMS + name, 'w') as f:
        f.write(str(value))


def capture():
    with open(DEBUG + 'capture', 'w') as f:
        f.write('1')
    with open(DEBUG + 'frame', 'rb') as f:
        return f.read()


def measure(data, stride, height):
    """Mean over black, and the share of clipped pixels, on a sparse grid."""
    v = []
    for y in range(0, height, 24):
        for dy in (0, 1):               # both rows of the color pattern
            row = data[(y + dy) * stride:(y + dy) * stride + stride - 4]
            for x in range(0, len(row) - 4, 120):
                b = int.from_bytes(row[x:x + 5], 'little')
                v += [b & 1023, b >> 10 & 1023]
    return max(sum(v) / len(v) - BLACK, 0.5), sum(p > CLIP for p in v) / len(v)


def main():
    number, stride, height, longest = CAMERAS[sys.argv[1]]
    param('sensor', number)
    total = longest                     # exposure times gain
    for turn in range(6):
        exposure = round(min(total, longest))
        gain = round(min(max(total / exposure, 1), 15.5) * 1024)
        param('exposure', exposure)
        param('gain', gain)
        start = time.time()
        data = capture()
        mean, clipped = measure(data, stride, height)
        print(f'{sys.argv[1]} {turn}: exposure {exposure} gain {gain / 1024:.2f} '
              f'mean {mean:.1f} clipped {clipped:.1%} ({time.time() - start:.1f} s)')
        want = TARGET / mean if clipped < 0.02 else min(TARGET / mean, 0.6)
        new = min(max(total * min(max(want, 1 / 8), 8), 4), longest * 15.5)
        if abs(new / total - 1) < 0.1:
            break
        total = new
    with open(sys.argv[2], 'wb') as f:
        f.write(data)


if __name__ == '__main__':
    main()
