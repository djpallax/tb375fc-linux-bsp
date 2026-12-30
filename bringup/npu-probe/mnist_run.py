"""On the tablet: classify the 10000 MNIST test images on the NPU.

usage: mnist_run.py DIR GEMM_DIR, with the output of mnist_gen.py and the t10k
files in DIR, and that of gemm_gen.py in GEMM_DIR
"""
import gzip, json, sys, time
from apu import *
J = sys.argv[1] + "/"; B = 128
gz = lambda n, h: gzip.open(J + n).read()[h:]
half, relu = bytes(i >> 1 for i in range(256)), bytes(i if i < 128 else 0 for i in range(256))
img = gz("t10k-images-idx3-ubyte.gz", 16).translate(half); lab = gz("t10k-labels-idx1-ubyte.gz", 8)
exp = open(J + "exp", "rb").read(); net = json.load(open(J + "net.json")); a = Apu()
print("contexts to skip:", a.calibrate(sys.argv[2]))
codes = [open(f"{J}{l}.code", "rb").read() for l in range(3)]
for l, (at, k, n) in enumerate(net): a.write(at, open(f"{J}{l}.wt", "rb").read())
res, ip, bad, t0 = b"", 0, 0, time.time()
for i in range(0, len(lab), B):
    x = img[i * 784:(i + B) * 784].ljust(B * 784, b"\0")
    for l, (at, k, n) in enumerate(net):
        a.write(0x100000, x); a.write(0x300000, b"\x55" * (B * n))
        r = a.run(MDLA, mdla_job(codes[l]))[0]
        ip += r["ip_us"]; bad += bool(r["ret"] or r["sc_ret"]); x = a.read(0x300000, B * n)
        if l < 2: x = x.translate(relu)
    res += x
N = len(lab); res = res[:N * 32]
sg = lambda v: v - 256 if v > 127 else v
ok = sum(max(range(10), key=lambda c: sg(res[i * 32 + c])) == lab[i] for i in range(N))
print(f"NPU: {ok}/{N} right ({ok/N:.2%}), {sum(map(int.__eq__, res, exp))}/{len(exp)} outputs equal to the CPU, "
      f"job errors {bad}, NPU time {ip/1000:.1f} ms ({ip/N:.2f} us/image), total {time.time()-t0:.1f} s")
for i in range(3): print(f"  image {i}: NPU says {max(range(10), key=lambda c: sg(res[i*32+c]))}, label {lab[i]}")
