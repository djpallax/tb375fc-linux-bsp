"""Run jobs on the MT6897 APU through /dev/apu."""
import ctypes, fcntl, mmap, os, struct

MDLA = 2
_IOC = lambda d, n, size: d << 30 | size << 16 | ord("A") << 8 | n
ALLOC, FREE, RUN = _IOC(3, 0x50, 8), _IOC(1, 0x51, 4), _IOC(3, 0x52, 160)
STATE = "/sys/class/misc/apu/"


def mdla_job(code):
    """Command buffers of a MDLA job: header, output, instructions, metadata"""
    return [struct.pack("<8I", 0, 0x59414c50, 0, 0, 0, 3, 0, 0), bytes(16), code, bytes(0x264)]


def relocate(code, mem):
    """The generators place their data at the first address of the driver"""
    w = list(struct.unpack("<92I", code))
    for i in (30, 38, 68):    # weights, input, output, in units of 16 bytes
        w[i] += (mem.iova - 0x41000000) >> 4
    return struct.pack("<92I", *w)


class Memory:
    def __init__(self, fd, size):
        b = bytearray(struct.pack("<2I", size, 0))
        fcntl.ioctl(fd, ALLOC, b)
        self.size, self.iova = struct.unpack("<2I", b)
        self.map = mmap.mmap(fd, self.size, offset=self.iova)

    def write(self, off, data):
        data = bytes(data) + bytes(-len(data) % 8)
        for i in range(0, len(data), 8):    # uncached: whole words only
            self.map[off + i:off + i + 8] = data[i:i + 8]

    def read(self, off, size):
        return b"".join(self.map[off + i:off + i + 8] for i in range(0, size, 8))[:size]


class Apu:
    def __init__(self):
        self.fd = os.open("/dev/apu", os.O_RDWR)

    def alloc(self, size):
        return Memory(self.fd, size)

    def map(self, mem):
        return mmap.mmap(self.fd, mem.size, offset=mem.iova)

    def free(self, mem):
        mem.map.close()
        fcntl.ioctl(self.fd, FREE, struct.pack("<I", mem.iova))

    def close(self):
        os.close(self.fd)

    def run(self, kind, bufs, boost=100, keep_ms=20):
        keep = [ctypes.create_string_buffer(bytes(b), len(b)) for b in bufs]
        b = struct.pack("<4I", kind, boost, len(bufs), keep_ms)
        for k in keep:
            b += struct.pack("<Q2I", ctypes.addressof(k), len(k), 0)
        b = bytearray(b.ljust(160, b"\0"))
        fcntl.ioctl(self.fd, RUN, b)
        status, ip_us, us, ons = struct.unpack_from("<i3I", b, 144)
        return dict(status=status, ip_us=ip_us, us=us, power_ons=ons), [k.raw for k in keep]
