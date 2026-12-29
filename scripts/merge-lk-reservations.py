"""Add the fixed memory reservations of an LK FDT to an existing board DTB.

The Arch image embeds its DTB, so its reservations are those of the slot whose
FDT was used at build time. LK A and LK B place the coprocessor firmware at
different addresses. Use this when the image is started by the other slot.
"""
import argparse
import re
import struct
import subprocess
from pathlib import Path


def fdt(dtb, option, *args):
    return subprocess.check_output(["fdtget", option, dtb, *args], text=True).split()


def fixed(dtb):
    """Return {name: (start, end, no_map)} for reservations with an address."""
    found = {}
    for name in fdt(dtb, "-l", "/reserved-memory"):
        if not re.fullmatch(r"[a-zA-Z0-9_@,.-]+", name):
            raise SystemExit("Invalid node name")
        node = "/reserved-memory/" + name
        props = fdt(dtb, "-p", node)
        if "reg" not in props:
            continue
        reg = [int(cell, 16) for cell in fdt(dtb, "-tx", node, "reg")]
        if len(reg) != 4:
            raise SystemExit(f"{name}: expected one range")
        start = reg[0] << 32 | reg[1]
        found[name] = (start, start + (reg[2] << 32 | reg[3]), "no-map" in props)
    return found


def slack(raw):
    head = struct.unpack_from(">10I", raw)
    return head[1] - max(head[2] + head[9], head[3] + head[8])


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("board", type=Path, help="DTB embedded in the image")
parser.add_argument("lk", type=Path, help="private FDT of the slot that boots it")
parser.add_argument("output", type=Path)
parser.add_argument("--drop", action="append", default=[], metavar="NAME",
                    help="reservation of the board DTB to replace")
args = parser.parse_args()

board = fixed(args.board)
for name in args.drop:
    del board[name]
added = []
for name, (start, end, no_map) in sorted(fixed(args.lk).items(), key=lambda r: r[1]):
    hits = [(n, s, e) for n, (s, e, _) in board.items() if s < end and start < e]
    if any(s <= start and end <= e for _, s, e in hits):
        continue
    if hits:
        raise SystemExit(f"{name} overlaps {hits[0][0]}. Compare both, then use --drop")
    if not no_map:
        raise SystemExit(f"{name}: review this mapped reservation by hand")
    added.append((re.sub(r"^mblock-\d+-", "lk-", name).split("@")[0], start, end - start))

dts = subprocess.check_output(["dtc", "-q", "-I", "dtb", "-O", "dts", args.board], text=True)
for name in args.drop:
    dts, count = re.subn(r"\n\t\t" + re.escape(name) + r" \{\n[^{}]*\n\t\t\};\n", "\n", dts)
    if count != 1:
        raise SystemExit(f"Could not remove {name}")
opening = "\n\treserved-memory {\n"
if dts.count(opening) != 1:
    raise SystemExit("Expected one /reserved-memory node")
start = dts.index(opening)
end = dts.index("\n\t};\n", start)
nodes = "".join(
    f"\n\n\t\t{name}@{base:x} {{\n\t\t\treg = <{base >> 32:#x} {base & 0xffffffff:#x} "
    f"{size >> 32:#x} {size & 0xffffffff:#x}>;\n\t\t\tno-map;\n\t\t}};"
    for name, base, size in added)
dts = dts[:end] + nodes + dts[end:]
# The early boot code adds properties to the embedded tree, so keep its free space.
room = max(slack(args.board.read_bytes()), 4096)
subprocess.run(["dtc", "-q", "-I", "dts", "-O", "dtb", "-p", str(room), "-o", args.output, "-"],
               input=dts, text=True, check=True)
for name, base, size in added:
    print(f"added {name} [{base:#x}, {base + size:#x})")
