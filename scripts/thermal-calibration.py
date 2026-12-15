"""Generate the private TB375FC devinfo include from the same unit's LK FDT."""
import argparse
import os
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("fdt", type=Path)
parser.add_argument("output", type=Path)
args = parser.parse_args()
encoded = subprocess.check_output(
    ["fdtget", "-t", "bx", args.fdt, "/chosen", "atag,devinfo"], text=True
)
payload = bytes(int(byte, 16) for byte in encoded.split())
size = int.from_bytes(payload[:4], "little") * 4
if not 0x368 <= size <= len(payload) - 4:
    raise SystemExit("Invalid or incomplete LK devinfo")
fd = os.open(args.output, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
with os.fdopen(fd, "w") as output:
    output.write('/ { chosen { atag,devinfo = [' + payload.hex(" ") + ']; }; };\n')
