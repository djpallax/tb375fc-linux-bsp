"""On the PC: build int8 matrix products for the MDLA and their expected results.

usage: gemm_gen.py OUTPUT_DIR
"""
import ctypes, json, random, sys
L = ctypes.CDLL("./libmdla5.so")
class G(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint32) for n in "h w k n mult shift".split()] + \
               [(n, ctypes.c_uint64) for n in "iova_w iova_in iova_out".split()]
D = 0x41000000 - 0x20000000
jobs = []
for i, (h, w, k, n, mult, shift) in enumerate([
        (4, 16, 64, 64, 1 << 30, 8), (4, 16, 64, 64, 3 << 29, 9), (8, 16, 64, 128, 1234567890, 9),
        (16, 16, 128, 256, 1 << 30, 9), (32, 16, 256, 512, 1 << 30, 10), (64, 16, 512, 512, 1 << 30, 10)]):
    random.seed(i); m = h * w
    A = random.randbytes(m * k); B = random.randbytes(n * k)
    b = (ctypes.c_int8 * (n * k)).from_buffer_copy(B); p = (ctypes.c_int8 * (n * k))()
    a = (ctypes.c_int8 * (m * k)).from_buffer_copy(A); o = (ctypes.c_int8 * (m * n))()
    g = G(h, w, k, n, mult, shift, D + 0x200000, D + 0x100000, D + 0x300000)
    code = (ctypes.c_uint32 * 92)(); r = L.mdla5_emit_gemm_i8(code, ctypes.byref(g))
    if r < 0: print("size refused", h, w, k, n); continue
    L.mdla5_pack_weights_i8(b, p, n, k); L.ref(a, b, o, m, n, k, mult, shift)
    for name, d in (("in", A), ("wt", bytes(p)), ("exp", bytes(o)), ("code", bytes(code))):
        open(f"{sys.argv[1]}/{i}.{name}", "wb").write(d)
    jobs.append([i, m, k, n]); print(f"{m}x{k}x{n}: range {min(o)}..{max(o)}, {len(set(o))} values")
json.dump(jobs, open(f"{sys.argv[1]}/jobs.json", "w"))
