"""Prepare the physical recovery partitions for a TB375FC 16.0.20.091 slot-B trial."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile
import xml.etree.ElementTree as ET

from prc_slot import PARTS

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("archive", type=Path)
p.add_argument("backup", type=Path, help="Original B images and recovery slot-hashes.txt")
p.add_argument("output", type=Path, help="New directory for full-sized raw images")
args = p.parse_args()
# The preloader, shared storage and logical Android partitions are outside this trial.
prefix = "TB375FC_ZUI_16.0.20.091/image/"
with args.archive.open("rb") as file:
    if hashlib.file_digest(file, "sha256").hexdigest() != "ab7c25e4e0c9149b7ea7b7fb9264dc45610bb0834541b4683fff8887ad8e6ca7":
        raise SystemExit("Unexpected factory archive")
records = {row[0]: (int(row[1]), row[2]) for line in
           (args.backup / "slot-hashes.txt").read_text().splitlines() if (row := line.split())}
args.output.mkdir(parents=True, exist_ok=False)
hashes = []
with tempfile.TemporaryDirectory() as tmp:
    files = [prefix + base + ".img" for base in PARTS] + [prefix + "MT6897_Android_scatter.xml"]
    subprocess.run(["7z", "e", "-y", "-o" + tmp, str(args.archive), *files], check=True, stdout=subprocess.DEVNULL)
    table = ET.parse(Path(tmp) / "MT6897_Android_scatter.xml")
    for base in PARTS:
        name = base + "_b"
        size, original = records[name]
        with (args.backup / (name + ".img")).open("rb") as file:
            if file.seek(0, 2) != size:
                raise ValueError(name + " backup size")
            file.seek(0)
            if hashlib.file_digest(file, "sha256").hexdigest() != original:
                raise ValueError(name + " backup checksum")
        entries = [e for e in table.iter() if e.findtext("partition_name") == name]
        if not entries or any(int(e.findtext("partition_size"), 16) != size for e in entries):
            raise ValueError(name + " target size differs from factory layout")
        data = (Path(tmp) / (base + ".img")).read_bytes()
        if not data or len(data) > size or data[:4] == bytes.fromhex("3aff26ed"):
            raise ValueError(name + " invalid raw image")
        if len(data) < size and data[-64:-60] == b"AVBf":
            raise ValueError(name + " AVB footer would move")
        data = data.ljust(size, b"\0")
        (args.output / (name + ".img")).write_bytes(data)
        hashes.append(hashlib.sha256(data).hexdigest() + "  " + name + ".img")
(args.output / "SHA256SUMS").write_text("\n".join(hashes) + "\n")
print(f"Prepared {len(PARTS)} physical B images. Slot activation is separate.")
