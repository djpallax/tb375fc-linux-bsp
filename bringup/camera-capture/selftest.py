"""Check the RAW10 unpacking for both frame sizes. usage: selftest.py [directory of raw10.py]"""
import os
import sys
sys.path.insert(0, sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.abspath(__file__)))
import numpy as np
import raw10

rng = np.random.default_rng(1)
for size, (w, h, stride) in raw10.MODES.items():
    v = rng.integers(0, 1024, (h, w)).astype(np.uint16)
    p = v.reshape(h, -1, 4).astype(np.uint64)
    n = sum(p[..., i] << np.uint64(10 * i) for i in range(4))
    b = np.zeros((h, stride), np.uint8)
    b[:, :w * 10 // 8] = np.stack([n >> np.uint64(8 * i) & np.uint64(255) for i in range(5)], -1).reshape(h, -1)
    assert b.size == size and (raw10.unpack(b.tobytes(), 'lsb') == v).all()
    low = sum((p[..., i:i + 1] & np.uint64(3)) << np.uint64(2 * i) for i in range(4))
    b[:, :w * 10 // 8] = np.concatenate([p >> np.uint64(2), low], -1).astype(np.uint8).reshape(h, -1)
    assert (raw10.unpack(b.tobytes(), 'mipi') == v).all()
print('unpack ok')
