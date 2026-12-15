"""Expand the signed-archive-based rootfs for this device and produce an Android sparse image."""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
from uuid import UUID

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("image", type=Path, help="archroot.ext4 with adjacent image.sha256")
p.add_argument("backup", type=Path, help="Original GPT captures")
p.add_argument("output", type=Path, help="New output directory")
a = p.parse_args()
source = a.image.resolve()
with source.open("rb") as f:
    digest = hashlib.file_digest(f, "sha256").hexdigest()
if (source.parent / "image.sha256").read_text().split() != [digest, source.name]:
    sys.exit("Source image hash mismatch")
a.output.mkdir(parents=True, exist_ok=False)
image = (a.output / "archroot-device.ext4").resolve()
with TemporaryDirectory() as tmp:
    work = Path(tmp)
    subprocess.run([sys.executable, Path(__file__).with_name("layout.py"), a.backup, "--emit", work / "gpt"], check=True)
    gpt = (work / "gpt/primary-gpt.bin").read_bytes()
    lba, entries, stride = struct.unpack_from("<QII", gpt, 4096 + 72)
    matches = []
    for i in range(entries):
        at = lba * 4096 + i * stride
        if gpt[at + 56:at + 128].decode("utf-16le").rstrip("\0") == "archroot":
            matches.append(at)
    if len(matches) != 1:
        sys.exit("Expected exactly one archroot")
    at = matches[0]
    first, last = struct.unpack_from("<QQ", gpt, at + 32)
    partuuid = UUID(bytes_le=gpt[at + 16:at + 32])
    subprocess.run(["cp", "--sparse=always", "--reflink=auto", source, image], check=True)
    with image.open("r+b") as f:
        f.truncate((last + 1 - first) * 4096)
    subprocess.run(["e2fsck", "-fn", image], check=True)
    # OrangeFox ships e2fsck 1.46.6, which cannot check orphan_file.
    subprocess.run(["tune2fs", "-O", "^orphan_file", image], check=True)
    subprocess.run(["resize2fs", image], check=True)
    fstab = subprocess.check_output(["debugfs", "-R", "cat /etc/fstab", image], text=True)
    if any(line.strip() and not line.lstrip().startswith("#") for line in fstab.splitlines()):
        sys.exit("Expected the unconfigured Arch Linux ARM fstab")
    fstab += f"PARTUUID={partuuid} / ext4 defaults 0 1\n"
    (work / "fstab").write_text(fstab)
    for cmd in ("rm /etc/fstab", f"write {work}/fstab /etc/fstab",
                "set_inode_field /etc/fstab mode 0100644",
                "set_inode_field /etc/fstab uid 0", "set_inode_field /etc/fstab gid 0"):
        subprocess.run(["debugfs", "-w", "-R", cmd, image], check=True)
    if subprocess.check_output(["debugfs", "-R", "cat /etc/fstab", image], text=True) != fstab:
        sys.exit("fstab readback mismatch")
subprocess.run(["e2fsck", "-fn", image], check=True)
sparse = a.output / "archroot-device.sparse.img"
subprocess.run(["img2simg", "-s", image, sparse], check=True)
with sparse.open("rb") as f:
    digest = hashlib.file_digest(f, "sha256").hexdigest()
(a.output / "device-sparse.sha256").write_text(f"{digest}  {sparse.name}\n")
print(f"{sparse}: {digest}")
