"""Verify the 256 GB layout and propose 64 GiB of userdata with the rest for Arch."""
from pathlib import Path
from tempfile import TemporaryDirectory
from uuid import UUID, uuid5
import json
import struct
import subprocess
import argparse
import zlib

if not __debug__:
    raise SystemExit("GPT verification requires Python without -O")

sector = 4096
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("base", type=Path, help="Directory with the two 32 KiB GPT captures")
parser.add_argument("--emit", type=Path, help="Save verified GPT regions into a new directory")
args = parser.parse_args()
base = args.base
primary = bytearray((base / "primary-gpt.bin").read_bytes())
secondary = bytearray((base / "secondary-gpt.bin").read_bytes())
disk_end = struct.unpack_from("<Q", primary, sector + 32)[0] + 1
last_block = disk_end - len(secondary) // sector


def read_table(data, header, first):
    size = struct.unpack_from("<I", data, header + 12)[0]
    assert data[header:header+8] == b"EFI PART" and size == 92
    h = bytearray(data[header:header+size])
    crc = struct.unpack_from("<I", h, 16)[0]
    struct.pack_into("<I", h, 16, 0)
    assert zlib.crc32(h) == crc
    lba, count, width, crc = struct.unpack_from("<QIII", h, 72)
    assert (count, width) == (82, 128)
    start = (lba - first) * sector
    table = data[start:start+count*width]
    assert len(table) == count*width and zlib.crc32(table) == crc
    return start, table


first_entries, table = read_table(primary, sector, 0)
backup_header = len(secondary) - sector
last_entries, backup_table = read_table(secondary, backup_header, last_block)
assert backup_table == table
idx = next(i for i in range(0, len(table), 128)
           if table[i+56:i+128].decode("utf-16le").rstrip("\0") == "userdata")
start, end = struct.unpack_from("<QQ", table, idx+32)
if (disk_end, start, end) != (62480384, 2803712, 54087671):
    raise ValueError("Geometry differs from the tested TB375FC 256 GB layout")
arch_start = start + (64 << 30) // sector
assert start < arch_start <= end
struct.pack_into("<Q", table, idx+40, arch_start-1)
record = bytearray(128)
record[:16] = UUID("b921b045-1df0-41c3-af44-4c6f280d3fae").bytes_le
record[16:32] = uuid5(UUID(bytes_le=bytes(table[idx+16:idx+32])), "tb375fc-archroot").bytes_le
struct.pack_into("<QQ", record, 32, arch_start, end)
record[56:72] = "archroot".encode("utf-16le")
table.extend(record)
for data, header, entries, limit in ((primary, sector, first_entries, 8*sector),
                                      (secondary, backup_header, last_entries, backup_header)):
    assert entries + len(table) <= limit
    data[entries:entries+len(table)] = table
    struct.pack_into("<I", data, header+80, 83)
    struct.pack_into("<I", data, header+88, zlib.crc32(table))
    struct.pack_into("<I", data, header+16, 0)
    struct.pack_into("<I", data, header+16, zlib.crc32(data[header:header+92]))

with TemporaryDirectory(dir=base) as tmp:
    path = Path(tmp) / "layout.img"
    with path.open("xb") as f:
        f.write(primary)
        f.seek(last_block*sector)
        f.write(secondary)
    tool = ["sfdisk", "--sector-size", str(sector)]
    subprocess.run(tool + ["--verify", path], check=True)
    parts = json.loads(subprocess.check_output(tool + ["--json", path]))["partitiontable"]["partitions"]
    originals = {row[56:128].decode("utf-16le").rstrip("\0"): struct.unpack_from("<QQ", row, 32)
                 for row in [backup_table[i:i+128] for i in range(0, len(backup_table), 128)]}
    assert len(parts) == 83
    for part in parts:
        actual = (part["start"], part["start"] + part["size"] - 1)
        expected = {"archroot": (arch_start, end), "userdata": (start, arch_start-1)}.get(part["name"])
        assert actual == (expected or originals[part["name"]])
    print(f"83 partitions validated; archroot LBA {arch_start}..{end}, 81 original extents unchanged.")

if args.emit:
    args.emit.mkdir(mode=0o700, exist_ok=False)
    (args.emit / "primary-gpt.bin").write_bytes(primary)
    (args.emit / "secondary-gpt.bin").write_bytes(secondary)
print(f"userdata = 64 GiB, archroot = {(end+1-arch_start)*sector/(1<<30):.4f} GiB")
