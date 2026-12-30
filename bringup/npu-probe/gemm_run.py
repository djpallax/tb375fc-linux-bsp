"""On the tablet: run the products and compare them. usage: gemm_run.py DIR"""
import json, sys
from apu import *
a = Apu(); J = sys.argv[1] + "/"
print("contexts to skip:", a.calibrate(sys.argv[1]))
rd = lambda i, n: open(f"{J}{i}.{n}", "rb").read()
def go(code): return a.run(MDLA, mdla_job(code))[0]
for i, m, k, n in json.load(open(J + "jobs.json")):
    data, exp, code = rd(i, "in"), rd(i, "exp"), rd(i, "code")
    a.write(0x100000, data); a.write(0x200000, rd(i, "wt")); a.write(0x300000, b"\x55" * (m * n))
    r = go(code); out = a.read(0x300000, m * n); same = sum(map(int.__eq__, out, exp))
    t, wrong = [], []
    for q in range(100):
        a.write(0x300000, b"\x55" * (m * n))
        t.append(go(code))
        if a.read(0x300000, m * n) != exp:    # a job can fail and still report success
            wrong.append(q)
    ip = sorted(x["ip_us"] for x in t); w = sorted(x["wall_us"] for x in t)
    print(f"{m}x{k}x{n}: equal {same}/{m*n}, ret {r['ret']}/{r['sc_ret']}, cores {set(x['cores'] for x in t)}, "
          f"ip min/med {ip[0]}/{ip[50]} us, wall {w[0]}/{w[50]} us, {m*k*n/max(ip[50],1)/1000:.0f} GMAC/s ip, "
          f"reported ok {sum(x['sc_ret']==0 and x['ret']==0 for x in t)}/100, wrong outputs at {wrong}", flush=True)
    if i == 0:
        a.write(0x100000, bytes(x ^ 0x40 for x in data[:k]) + data[k:]); go(code)
        o = a.read(0x300000, m * n); d = [p for p in range(m * n) if o[p] != exp[p]]
        print(f"  control: first row altered -> {len(d)} differ, all in row 0: {all(p < n for p in d)}")
