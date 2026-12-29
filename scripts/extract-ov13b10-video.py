#!/usr/bin/env python3
"""Extract the 24 MHz init and full-resolution capture tables from Aphelion.

The rear sensor is the default; pass --sensor sc820cs for the front one.
"""
import argparse
from pathlib import Path
import struct
import subprocess
import tempfile


TABLES = {
    "ov13b10": ("ov13b10_init_setting", "ov13b10_capture_setting"),
    "sc820cs": ("sc820cs_init_setting", "sc820cs_cap_setting"),
}


def extract(module, sensor="ov13b10"):
    tables = TABLES[sensor]
    symbols = {}
    for line in subprocess.check_output(
        ["llvm-nm", "--print-size", str(module)], text=True
    ).splitlines():
        fields = line.split()
        if len(fields) == 4 and fields[3] in tables and fields[2] == "d":
            offset, size = (int(field, 16) for field in fields[:2])
            symbols[fields[3]] = (offset, size)

    with tempfile.TemporaryDirectory() as temporary:
        data_path = Path(temporary) / "data"
        subprocess.run(
            ["llvm-objcopy", "--dump-section", f".data={data_path}", str(module)],
            check=True,
        )
        data = data_path.read_bytes()

    output = bytearray()
    for name in tables:
        if name not in symbols:
            raise ValueError(f"Missing .data symbol {name}")
        offset, size = symbols[name]
        if not size or size % 4 or offset + size > len(data):
            raise ValueError(f"Invalid register table {name}")
        for address, value in struct.iter_unpack("<HH", data[offset:offset + size]):
            if value > 0xff or address == 0x0100:
                raise ValueError(f"Unexpected register entry in {name}: {address:#x}")
            output.extend(struct.pack(">HB", address, value))
    if sensor == "ov13b10" and output[:3] != b"\x01\x03\x01":
        raise ValueError("OV13B10 software reset missing from init table")
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sensor", choices=TABLES, default="ov13b10")
    parser.add_argument("module", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_bytes(extract(args.module, args.sensor))


if __name__ == "__main__":
    main()
