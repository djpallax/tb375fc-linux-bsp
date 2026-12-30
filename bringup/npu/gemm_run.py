"""On the tablet: run the products and compare them. usage: gemm_run.py DIR"""
import json, sys
from apu import *
a = Apu(); J = sys.argv[1] + "/"
mem = a.alloc(4 << 20)
rd = lambda i, n: open(f"{J}{i}.{n}", "rb").read()
def go(code): return a.run(MDLA, mdla_job(relocate(code, mem)))[0]
for i, m, k, n in json.load(open(J + "jobs.json")):
    data, exp, code = rd(i, "in"), rd(i, "exp"), rd(i, "code")
    mem.write(0x100000, data); mem.write(0x200000, rd(i, "wt")); mem.write(0x300000, b"\x55" * (m * n))
    r = go(code); out = mem.read(0x300000, m * n); same = sum(map(int.__eq__, out, exp))
    t, wrong = [], []
    for q in range(100):
        mem.write(0x300000, b"\x55" * (m * n))
        t.append(go(code))
        if mem.read(0x300000, m * n) != exp:    # a job can fail and still report success
            wrong.append(q)
    ip = sorted(x["ip_us"] for x in t); w = sorted(x["us"] for x in t)
    print(f"{m}x{k}x{n}: equal {same}/{m*n}, status {r['status']}, "
          f"ip min/med {ip[0]}/{ip[50]} us, answer {w[0]}/{w[50]} us, {m*k*n/max(ip[50],1)/1000:.0f} GMAC/s ip, "
          f"reported ok {sum(x['status'] == 0 for x in t)}/100, wrong outputs at {wrong}", flush=True)
    if i == 0:
        mem.write(0x100000, bytes(x ^ 0x40 for x in data[:k]) + data[k:]); go(code)
        o = mem.read(0x300000, m * n); d = [p for p in range(m * n) if o[p] != exp[p]]
        print(f"  control: first row altered -> {len(d)} differ, all in row 0: {all(p < n for p in d)}")
