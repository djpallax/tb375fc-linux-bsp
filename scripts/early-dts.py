"""Generate a RAM-only bring-up DTS for the observed TB375FC firmware layout."""
import argparse
import re
import struct
import subprocess
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("live", type=Path)
parser.add_argument("output", type=Path)
args = parser.parse_args()


def fdt(*options):
    return subprocess.check_output(["fdtget", options[0], args.live, *options[1:]], text=True).split()


def cells(node, prop):
    return [int(value, 16) for value in fdt("-tx", node, prop)]


def field(node, prop):
    return prop + " = <" + " ".join(hex(c) for c in cells(node, prop)) + ">;"


raw = args.live.read_bytes()
memreserve = struct.unpack_from(">I", raw, 16)[0]
if raw[:4] != b"\xd0\x0d\xfe\xed" or struct.unpack_from(">QQ", raw, memreserve) != (0, 0):
    raise SystemExit("FDT header or memreserve map differs from the tested layout")

ram = cells("/memory", "reg")
if ram != [0, 0x40000000, 3, 0]:
    raise SystemExit("Expected the captured 12 GiB SKU memory bank")
lines = [
    '#include "mt6897-lenovo-tb375fc.dts"',
    '/ {',
    '    memory@40000000 { ' + field("/memory", "reg") + ' };',
    '    chosen {',
    '        /delete-property/ stdout-path;',
    '        bootargs = "console=tty0 rdinit=/init ignore_loglevel clk_ignore_unused pd_ignore_unused regulator_ignore_unused panic=30";',
    '    };',
    '};',
    '&framebuffer0 { /delete-property/ panel; };',
    '&uart0 { status = "disabled"; };',
    '&consys { status = "disabled"; };',
    '&wifi { status = "disabled"; };',
    '&gpueb { status = "disabled"; };',
    '&reserved_memory {',
]
reserved = {"framebuffer": [0, 0xfc16f000, 0, 0x3e90000],
            "pstore": [0, 0x48090000, 0, 0xe0000]}
matched = set()
for name in fdt("-l", "/reserved-memory"):
    if not re.fullmatch(r"[a-zA-Z0-9_@,.-]+", name):
        raise ValueError("Invalid DT node name")
    node = "/reserved-memory/" + name
    props = fdt("-p", node)
    # The base DTS already describes these two consumers and their mappings.
    match = re.fullmatch(r"mblock-\d+-(framebuffer|pstore)", name)
    if match:
        kind = match[1]
        if kind in matched or cells(node, "reg") != reserved[kind]:
            raise ValueError("Unexpected " + kind + " region")
        matched.add(kind)
        continue
    if "reg" in props:
        reg = cells(node, "reg")
        if len(reg) != 4:
            raise ValueError("Unexpected reg size in " + name)
        name = f"{name}@{(reg[0] << 32) + reg[1]:x}"
    elif "size" not in props:
        raise ValueError("Unknown reservation in " + name)
    lines.append("    " + name + " {")
    for prop in ("reg", "size", "alignment", "alloc-ranges"):
        if prop in props:
            lines.append("        " + field(node, prop))
    for prop in ("no-map", "reusable"):
        if prop in props:
            lines.append("        " + prop + ";")
    lines.append("    };")
if matched != {"framebuffer", "pstore"}:
    raise ValueError("Missing framebuffer or pstore")
lines.append("};")
args.output.write_text("\n".join(lines) + "\n")
