"""Assemble a sparse 4 KiB-sector QEMU disk from the proposed GPT and Arch ext4."""
import argparse
import errno
import os
from pathlib import Path
import struct
from uuid import UUID

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("gpt", type=Path, help="Verified output directory of layout.py --emit")
parser.add_argument("root", type=Path)
parser.add_argument("output", type=Path, help="New sparse regular file")
args = parser.parse_args()
primary = (args.gpt / "primary-gpt.bin").read_bytes()
secondary = (args.gpt / "secondary-gpt.bin").read_bytes()
sector = 4096
size = (struct.unpack_from("<Q", primary, sector + 32)[0] + 1) * sector
lba, count, width = struct.unpack_from("<QII", primary, sector + 72)
matches = [at for at in range(lba * sector, lba * sector + count * width, width)
           if primary[at+56:at+128].decode("utf-16le").rstrip("\0") == "archroot"]
if len(matches) != 1:
    raise ValueError("Expected one archroot")
at = matches[0]
first, last = struct.unpack_from("<QQ", primary, at+32)
length = args.root.stat().st_size
if length != (last + 1 - first) * sector:
    raise ValueError("Root image size differs from the GPT")
with args.root.open("rb", buffering=0) as src, args.output.open("xb", buffering=0) as dst:
    dst.truncate(size)
    dst.write(primary)
    dst.seek(size - len(secondary))
    dst.write(secondary)
    pos = 0
    while pos < length:
        try:
            pos = os.lseek(src.fileno(), pos, os.SEEK_DATA)
        except OSError as e:
            if e.errno == errno.ENXIO:
                break
            raise
        end = os.lseek(src.fileno(), pos, os.SEEK_HOLE)
        src.seek(pos)
        dst.seek(first * sector + pos)
        while pos < end:
            data = src.read(min(end - pos, 4 << 20))
            if not data:
                raise EOFError("Short read in allocated extent")
            dst.write(data)
            pos += len(data)
print(UUID(bytes_le=primary[at+16:at+32]))
