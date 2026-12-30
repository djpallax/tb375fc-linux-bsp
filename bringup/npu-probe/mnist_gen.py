"""On the PC: train a small digit classifier, quantise it to int8, write MDLA jobs.

usage: mnist_gen.py MNIST_DIR OUTPUT_DIR
"""
import ctypes, gzip, json, sys, time
import numpy as np
d, o = sys.argv[1], sys.argv[2]
L = ctypes.CDLL("./libmdla5.so")
def mm(a, b):
    a, b = np.ascontiguousarray(a, np.float32), np.ascontiguousarray(b, np.float32)
    o = np.empty((a.shape[0], b.shape[1]), np.float32)
    L.mm(*(ctypes.c_void_p(q.ctypes.data) for q in (a, b, o)), *a.shape, b.shape[1])
    return o
idx = lambda n, h: np.frombuffer(gzip.open(f"{d}/{n}-ubyte.gz").read(), np.uint8, offset=h)
X, y = idx("train-images-idx3", 16).reshape(-1, 784), idx("train-labels-idx1", 8)
T, ty = idx("t10k-images-idx3", 16).reshape(-1, 784), idx("t10k-labels-idx1", 8)
prep = lambda x: (x >> 1).astype(np.float32) / 127
dims = [784, 256, 128, 32]          # the last layer has 32 outputs, 10 are used
rng = np.random.default_rng(1); t0 = time.time()
W = [rng.normal(0, np.sqrt(2 / a), (b, a)).astype(np.float32) for a, b in zip(dims, dims[1:])]
m = [np.zeros_like(w) for w in W]; v = [np.zeros_like(w) for w in W]; s = 0
F = prep(X); E = 6; N = len(F) // 128
for e in range(E):
    p = rng.permutation(len(F))
    for i in range(N):
        b = p[i * 128:i * 128 + 128]; h = [F[b]]
        for w in W[:-1]: h.append(np.maximum(mm(h[-1], w.T), 0))
        z = mm(h[-1], W[-1].T); z[:, 10:] = -1e9; z -= z.max(1, keepdims=True)
        g = np.exp(z); g /= g.sum(1, keepdims=True); g[np.arange(128), y[b]] -= 1; g /= 128
        s += 1; lr = 1e-3 * (1 - s / (E * N)) + 1e-5
        for l in (2, 1, 0):
            G = mm(g.T, h[l])
            if l: g = mm(g, W[l]) * (h[l] > 0)
            m[l] += .1 * (G - m[l]); v[l] += .001 * (G * G - v[l])
            W[l] -= lr * (m[l] / (1 - .9 ** s)) / (np.sqrt(v[l] / (1 - .999 ** s)) + 1e-8)
W[-1][10:] = 0
def fl(x):
    for w in W[:-1]: x = np.maximum(mm(x, w.T), 0)
    return mm(x, W[-1].T)[:, :10].argmax(1)
print(f"trained in {time.time()-t0:.0f} s, float accuracy {(fl(prep(T)) == ty).mean():.4f}")
def layer(x, q, mult, sh):          # exact int8 reference, in C
    x, o = np.ascontiguousarray(x, np.int8), np.empty((len(x), len(q)), np.int8)
    L.ref(*(ctypes.c_void_p(p.ctypes.data) for p in (x, q, o)), len(x), *q.shape, mult, sh)
    return o
class C(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint32) for n in "h w k n mult shift".split()] + \
               [(n, ctypes.c_uint64) for n in "iova_w iova_in iova_out".split()]
D = 0x41000000 - 0x20000000; at = [0x200000, 0x240000, 0x260000]
c, x, meta = (X[:4096] >> 1).astype(np.int8), (T >> 1).astype(np.int8), []
for l, w in enumerate(W):
    q = np.clip(np.round(w * 127 / np.abs(w).max()), -127, 127).astype(np.int8)
    acc = mm(c, q.T); top = np.percentile(np.abs(acc) if l == 2 else acc, 99.95)
    r = 127 / top; sh = 0
    while r < .5: r *= 2; sh += 1
    mult = min(int(round(r * 2 ** 31)), 2 ** 31 - 1)
    c, raw = layer(c, q, mult, sh), layer(x, q, mult, sh); x = raw
    if l < 2: c, x = np.maximum(c, 0), np.maximum(x, 0)
    n, k = q.shape; code = (ctypes.c_uint32 * 92)()
    assert L.mdla5_emit_gemm_i8(code, ctypes.byref(C(8, 16, k, n, mult, sh, D + at[l], D + 0x100000, D + 0x300000))) >= 0
    b = (ctypes.c_int8 * (n * k)).from_buffer_copy(q.tobytes()); pk = (ctypes.c_int8 * (n * k))()
    L.mdla5_pack_weights_i8(b, pk, n, k)
    open(f"{o}/{l}.wt", "wb").write(bytes(pk)); open(f"{o}/{l}.code", "wb").write(bytes(code)); meta.append([at[l], k, n])
open(f"{o}/exp", "wb").write(raw.tobytes()); json.dump(meta, open(f"{o}/net.json", "w"))
print(f"int8 on the CPU: accuracy {(raw[:, :10].argmax(1) == ty).mean():.4f}")
