"""Submit jobs to the MT6897 APU through the bring-up device."""
import fcntl, mmap, struct, time

BUF, SIZE = 0x41000000, 4 << 20
XFER = 3 << 30 | 272 << 16 | ord("A") << 8 | 0x40
SAMPLE, MDLA, EDMA, MVPU = 1, 2, 4, 6
ROUND = 30


def mdla_job(code):
    return [struct.pack("<8I", 0, 0x59414c50, 0, 0, 0, 3, 0, 0), bytes(16), code, bytes(0x264)]


class Apu:
    def __init__(self):
        self.f = open("/dev/apu0", "r+b", buffering=0)
        self.m = mmap.mmap(self.f.fileno(), SIZE)
        self.slot, self.bad = 0, set()
        self.id = time.time_ns() // 1000 & 0xffffff

    def write(self, off, data):
        data = bytes(data) + bytes(-len(data) % 8)
        for i in range(0, len(data), 8):    # uncached: whole words only
            self.m[off + i:off + i + 8] = data[i:i + 8]

    def read(self, off, size):
        return b"".join(self.m[off + i:off + i + 8] for i in range(0, size, 8))[:size]

    def xfer(self, ipi, data, ms):
        b = bytearray(struct.pack("<4I", ipi, len(data), ms, 0) + data.ljust(256, b"\0"))
        fcntl.ioctl(self.f, XFER, b)
        return struct.unpack_from("<I", b, 12)[0], bytes(b[16:])

    def handshake(self):
        """Needed once per boot, before the first job"""
        sync = 0x7000
        msg = struct.pack("<QIiIIQIIQQQII", sync, 2, 0, 0, 0, 0, 0, 0, 0, 0, BUF + 0x3f0000, 1024, 0)
        ipi, r = self.xfer(4, msg, 1000)
        while ipi != 4 or struct.unpack_from("<Q", r)[0] != sync:
            ipi, r = self.xfer(0, b"", 1000)
        ret, _, _, _, version, _, devices, memories = struct.unpack_from("<iIIQIIQQ", r, 12)
        return dict(ret=ret, version=version, devices=hex(devices), memories=hex(memories))

    def mdla_set(self, what, value):
        return self.xfer(8, struct.pack("<IHHQ", 7, what, 1, value), 200)

    def calibrate(self, gemm):
        """Find the contexts that do nothing, so that run() can skip them.

        The firmware goes through 30 contexts (32 in the first round). On some
        boots one or two of them end their jobs at once, without an error.
        Uses the first product of gemm_gen.py and overwrites 1 to 4 MiB.
        """
        code, data, weights, want = (open(f"{gemm}/0.{n}", "rb").read()
                                     for n in ("code", "in", "wt", "exp"))
        self.write(0x100000, data)
        self.write(0x200000, weights)
        self.bad, wrong = set(), []
        for i in range(32 + 2 * ROUND):
            self.write(0x300000, b"\x55" * len(want))
            self.run(MDLA, mdla_job(code))
            wrong.append(self.read(0x300000, len(want)) != want)
        first, second = wrong[32:32 + ROUND], wrong[32 + ROUND:]
        if first != second or all(first):
            raise RuntimeError("the failures do not follow the known pattern")
        self.slot, self.bad = 0, {i for i in range(ROUND) if first[i]}
        return sorted(self.bad)

    def run(self, kind, bufs, ms=3000, boost=100):
        while self.slot in self.bad:    # nothing answers to SAMPLE: a no-op
            self._run(SAMPLE, [bytes(64)], ms, boost)
        return self._run(kind, bufs, ms, boost)

    def _run(self, kind, bufs, ms, boost):
        """bufs: contents of each command buffer; returns (info, buffers)"""
        al = lambda n, a=16: (n + a - 1) // a * a
        n = len(bufs)
        adj = 112; sc = al(adj + 1); cb = al(sc + 76); ammu = al(cb + 12 * n)
        ex = ammu + 12
        data, place = al(ex + 76, 0x100), []
        for b in bufs:
            place.append(data)
            self.write(data, b)
            data = al(data + len(b), 0x100)
        # memory from 1 GiB on, in steps of 128 MiB: the first one is enough
        self.write(data, struct.pack("<I2I2B3B3x", 0, 1, 0, 1, 0, 1, 0, 0))
        self.id += 1
        self.slot = (self.slot + 1) % ROUND
        c = struct.pack("<3Q2I8I9I3I", 0x5000, self.id, 0, 1, 1,
                        20, 0, 0, 0, 0, 0, 0, 0,
                        1, sc, n, cb, ammu, adj, ex, 0, 0, 0, 0, 0)
        c = c.ljust(sc, b"\0")
        c += struct.pack("<19I", kind, 0, 0, 0, 0, boost, 0, 0, 100, 0, 0, 0, 0, 0, 0, 0,
                         0, n, 0)
        c = c.ljust(cb, b"\0")
        for p, b in zip(place, bufs):
            c += struct.pack("<QI", BUF + p, len(b))
        c = c.ljust(ammu, b"\0") + struct.pack("<3I", BUF, BUF + data, 20)
        self.write(0, c + bytes(76))
        msg = struct.pack("<QIi", 0x7000 + self.id, 1, 0) + struct.pack("<QQI", 0, BUF, ex + 76)
        sync, self.skipped, t0 = 0x7000 + self.id, [], time.perf_counter()
        ipi, r = self.xfer(4, msg.ljust(72, b"\0"), ms)
        while ipi != 4 or struct.unpack_from("<Q", r)[0] != sync:
            self.skipped.append((ipi, r[:16].hex()))
            ipi, r = self.xfer(0, b"", ms)
        wall = time.perf_counter() - t0
        ret = struct.unpack_from("<i", r, 12)[0]
        e = self.read(0, al(ex + 76, 8))[ex:]
        rets, cret, us, _ = struct.unpack_from("<QqQQ", e)
        s = struct.unpack_from("<7IiIII", e, 32)
        return dict(ipi=ipi, status=ret, sc_rets=rets, ret=cret, us=us, ip_us=s[1],
                    sc_ret=s[7], cores=s[9], drv_us=s[0],
                    wall_us=round(wall * 1e6),
                    done=struct.unpack("<I", self.read(104, 8)[4:])[0]), \
            [self.read(p, len(b)) for p, b in zip(place, bufs)]


if __name__ == "__main__":
    print(Apu().handshake())
