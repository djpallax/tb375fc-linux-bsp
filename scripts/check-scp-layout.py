"""Check whether a TB375FC firmware DTB reserves the observed SCP ranges."""
import argparse
import subprocess

# Captured from LineageOS dmesg on the 12 GiB TB375FC.
SCP_RANGES = (
    ("SCP EMI", 0x8ED00000, 0x20000),
    ("SCP shared", 0x8F000000, 0x898000),
    ("SCP firmware", 0xBF300000, 0xB00000),
)


def fdt(dtb, option, *args):
    return subprocess.check_output(
        ["fdtget", option, dtb, *args], text=True
    ).split()


def reservations(dtb):
    parent = "/reserved-memory"
    for name in fdt(dtb, "-l", parent):
        path = f"{parent}/{name}"
        properties = fdt(dtb, "-p", path)
        if "reg" not in properties:
            continue  # Dynamic reservations have no fixed address.
        cells = tuple(int(cell, 16) for cell in fdt(dtb, "-tx", path, "reg"))
        if not cells or len(cells) % 4:
            raise ValueError(f"{path}: expected two address and two size cells")
        for i in range(0, len(cells), 4):
            ah, al, sh, sl = cells[i:i + 4]
            yield name, (ah << 32) | al, (sh << 32) | sl, "no-map" in properties


def check(dtb):
    entries = list(reservations(dtb))
    ready = True
    print(dtb)
    for label, start, size in SCP_RANGES:
        end = start + size
        hits = [
            (name, base, length, no_map)
            for name, base, length, no_map in entries
            if start < base + length and base < end
        ]
        matched = len(hits) == 1 and hits[0][1:] == (start, size, True)
        matched = matched and "scp" in hits[0][0].lower()
        print(f"  {label} [{start:#x}, {end:#x}):", end=" ")
        if matched:
            print(f"reserved by {hits[0][0]}")
        elif not hits:
            print("missing fixed reservation")
        else:
            print("overlaps " + ", ".join(
                f"{name} [{base:#x}, {base + length:#x})"
                for name, base, length, _ in hits
            ))
        ready &= matched
    return ready


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dtb", nargs="+")
    results = [check(dtb) for dtb in parser.parse_args().dtb]
    raise SystemExit(0 if all(results) else 1)
