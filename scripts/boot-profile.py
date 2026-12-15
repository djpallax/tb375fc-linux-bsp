"""Print the six expected boot hashes for the OrangeFox selector."""
import argparse
import hashlib
from pathlib import Path
import subprocess

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("boot", type=Path, help="AVB-signed full boot.img that booted Arch")
p.add_argument("prc", type=Path, help="Output of prepare-prc-slot.py")
p.add_argument("backup", type=Path, help="Verified OrangeFox A images used in B")
a = p.parse_args()
if a.boot.name != "boot.img" or a.boot.stat().st_size != 67108864:
    raise SystemExit("Expected a full boot.img")
subprocess.run(["avbtool", "verify_image", "--image", a.boot], check=True,
               stdout=subprocess.DEVNULL)
for name in ("boot", "dtbo", "init_boot", "lk", "vbmeta", "vendor_boot"):
    if name == "boot":
        source = a.boot
    elif name in ("lk", "vbmeta"):
        source = a.prc / (name + "_b.img")
    else:
        source = a.backup / (name + "_a.img")
    with source.open("rb") as f:
        print(hashlib.file_digest(f, "sha256").hexdigest(), name + "_b")
