"""Verify the A/B edits on a 4 KiB regular file, including independent CRC32."""
from pathlib import Path
import subprocess
import tempfile
import zlib

script = Path(__file__).resolve().parents[1] / "rootfs/usr/local/libexec/tb375fc-slot-keep"
with tempfile.TemporaryDirectory() as tmp:
    misc = Path(tmp) / "misc"
    for action, a, b, good_crc, expect, rc in (
        ("", 0x9e, 0x5f, True, (0x9e, 0x7f), 0),
        ("", 0x9e, 0x7f, True, (0x9e, 0x7f), 0),
        ("", 0x9f, 0x5e, True, (0x9f, 0x5e), 0),
        ("--android", 0x9e, 0x5f, True, (0x9f, 0x5e), 0),
        ("--android", 0x9f, 0x5e, True, (0x9f, 0x5e), 0),
        ("--android", 0x0e, 0x5f, True, (0x0e, 0x5f), 1),
        ("--android", 0x9e, 0x5f, False, (0x9e, 0x5f), 1),
        ("--trial-b-once", 0x9e, 0x7f, True, (0x9e, 0x1f), 0),
        ("--trial-b-once", 0x9f, 0x7e, True, (0x9f, 0x7e), 1),
        ("--trial-b-once", 0x0e, 0x7f, True, (0x0e, 0x7f), 1),
        ("--trial-b-once", 0x9e, 0xff, True, (0x9e, 0xff), 1),
    ):
        before = bytearray(bytes(range(256)) * 16)
        orig = bytearray(b"_b\0\0BCAB" + bytes([1, 2, 0, 0, a, 0, b, 0]) + bytes(12))
        checksum = zlib.crc32(orig) ^ (not good_crc)
        before[2048:2080] = orig + checksum.to_bytes(4, "little")
        misc.write_bytes(before)
        result = subprocess.run([script, *([action] if action else []), misc], capture_output=True)
        assert result.returncode == rc, result.stderr
        after = misc.read_bytes()
        expected = before[:]
        if rc == 0:
            expected[2060], expected[2062] = expect
            expected[2076:2080] = zlib.crc32(expected[2048:2076]).to_bytes(4, "little")
        assert after == expected
print("Verified A/B transitions and byte-for-byte preservation of surrounding data")
