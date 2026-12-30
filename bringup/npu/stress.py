"""On the tablet: look for wrong outputs and leaks. usage: stress.py GEMM_DIR [SECONDS]

Several programs at once, some of them killed half way, with and without
pauses that let the APU power itself off.
"""
import errno, multiprocessing, os, random, signal, sys, time
from apu import *

mp = multiprocessing.get_context("fork")    # the default since 3.14 imports this file again
G, T = sys.argv[1] + "/0.", float(sys.argv[2]) if len(sys.argv) > 2 else 10
code, data, weights, want = (open(G + n, "rb").read() for n in ("code", "in", "wt", "exp"))
rd = lambda n: open(STATE + n).read().strip()


def worker(seed, keep, pause, end, out):
    rnd, a = random.Random(seed), Apu()
    jobs = wrong = failed = 0
    while time.time() < end:
        mem = a.alloc(4 << 20)
        c = mdla_job(relocate(code, mem))
        mem.write(1 << 20, data); mem.write(2 << 20, weights)
        for _ in range(rnd.randrange(5, 60)):
            mem.write(3 << 20, b"\x55" * len(want))
            failed += a.run(MDLA, c, keep_ms=keep)[0]["status"] != 0
            wrong += mem.read(3 << 20, len(want)) != want
            jobs += 1
            if pause: time.sleep(rnd.random() * pause)
        a.free(mem)
    out.put((jobs, wrong, failed))


def refused(what, f, err):
    try: f()
    except OSError as e: ok = e.errno == err
    else: ok = False
    print(f"  {what}: {'refused' if ok else 'WRONG'}")


print("bad arguments"); a = Apu()
refused("no buffers", lambda: a.run(MDLA, []), errno.EINVAL)
refused("too large a buffer", lambda: a.run(MDLA, [bytes(40000)]), errno.EINVAL)
refused("too much in total", lambda: a.run(MDLA, [bytes(32768)] * 2), errno.E2BIG)
refused("boost 101", lambda: a.run(MDLA, mdla_job(code), boost=101), errno.EINVAL)
refused("empty allocation", lambda: a.alloc(0), errno.EINVAL)
refused("33 MiB at once", lambda: a.alloc(33 << 20), errno.EINVAL)
refused("another file's memory", lambda: Apu().map(a.alloc(4096)), errno.EINVAL)
a.close()

for name, n, keep, pause in (("one program", 1, 20, 0), ("no waiting between power offs", 1, 0, .01),
                             ("four programs", 4, 20, .005), ("four, APU off in between", 4, 0, .03)):
    on, q, end = int(rd("power_ons")), mp.Queue(), time.time() + T
    p = [mp.Process(target=worker, args=(i, keep, pause, end, q)) for i in range(n)]
    for x in p: x.start()
    r = [q.get() for x in p]
    for x in p: x.join()
    print(f"{name}: {sum(x[0] for x in r)} jobs, {sum(x[1] for x in r)} wrong, {sum(x[2] for x in r)} "
          f"with an error, {int(rd('power_ons')) - on} power ons", flush=True)

kills = 0; end = time.time() + T; q = mp.Queue()
while time.time() < end:
    x = mp.Process(target=worker, args=(kills, 5, 0, end + 9, q)); x.start()
    time.sleep(.03 + random.random() * .1); os.kill(x.pid, signal.SIGKILL); x.join(); kills += 1
time.sleep(.5)
b = Apu(); held = []    # 112 MiB: as much as there is, if nothing leaked
try:
    while True: held.append(b.alloc(4 << 20))
except OSError as e: print(f"{kills} programs killed; then {len(held) * 4} MiB of addresses free, {errno.errorcode[e.errno]}")
b.close(); time.sleep(1.5); print("state", rd("state"))
