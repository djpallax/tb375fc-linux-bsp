"""Stage and read back the stock PRC recovery trial on inactive B of this tablet."""
import argparse
import hashlib
from pathlib import Path
import subprocess

from prc_slot import PARTS

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("serial")
p.add_argument("directory", type=Path)
p.add_argument("mode", choices=("flash", "verify"))
args = p.parse_args()
images = {line.split()[1]:line.split()[0] for line in (args.directory / "SHA256SUMS").read_text().splitlines()}
if set(images) != {base + "_b.img" for base in PARTS}:
    raise SystemExit("Unexpected B partition set")
fb = ["fastboot", "-s", args.serial]
adb = ["adb", "-s", args.serial]
def var(key):
    data = subprocess.check_output(fb + ["getvar", key], stderr=subprocess.STDOUT, text=True, timeout=20)
    return next(row.removeprefix(key + ": ").strip() for row in data.splitlines() if row.startswith(key + ": "))

if args.mode == "flash":
    if var("is-userspace") != "yes" or var("current-slot") != "a" or var("snapshot-update-status") != "none":
        raise SystemExit("Expected fastbootd in A with no OTA snapshot")
    for base in PARTS:
        name = base + "_b"
        image = args.directory / (name + ".img")
        with image.open("rb") as file:
            if int(var("partition-size:" + name), 16) != image.stat().st_size or hashlib.file_digest(file, "sha256").hexdigest() != images[image.name]:
                raise SystemExit("Image mismatch: " + name)
    for base in PARTS:
        name = base + "_b"
        subprocess.run(fb + ["flash", name, args.directory / (name + ".img")], check=True, timeout=120)
else:
    slot = subprocess.check_output(adb + ["shell", "getprop ro.boot.slot_suffix"], text=True).strip()
    if slot != "_a":
        raise SystemExit("Expected recovery running on A")
    for base in PARTS:
        name = base + "_b"
        digest = subprocess.check_output(adb + ["shell", "sha256sum /dev/block/by-name/" + name], text=True).split()[0]
        if digest != images[name + ".img"]:
            raise SystemExit("Readback mismatch: " + name)
        print(name, "OK")
