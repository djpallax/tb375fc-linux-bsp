"""Create a sha256sum manifest to verify files after sparse flashing."""
import argparse
import hashlib
from pathlib import Path, PurePosixPath
import subprocess
import tarfile

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("archive", type=Path, help="Verified Arch Linux ARM source tarball")
p.add_argument("modules", type=Path, help="Directory for the exact module release")
p.add_argument("device_image", type=Path, help="Expanded ext4 containing the final fstab")
a = p.parse_args()
entries = {}
hardlinks = {}
with tarfile.open(a.archive, "r|gz") as archive:
    for entry in archive:
        name = str(PurePosixPath(entry.name))
        if name.startswith("/") or ".." in PurePosixPath(name).parts or any(c in name for c in "\n\r"):
            raise ValueError(name)
        if entry.isfile():
            with archive.extractfile(entry) as file:
                entries[name] = hashlib.file_digest(file, "sha256").hexdigest()
        elif entry.islnk():
            hardlinks[name] = str(PurePosixPath(entry.linkname))
for name, target in hardlinks.items():
    while target in hardlinks:
        target = hardlinks[target]
    entries[name] = entries[target]
for path in a.modules.rglob("*"):
    if path.is_symlink() or not path.is_file():
        continue
    name = "usr/lib/modules/" + a.modules.name + "/" + str(path.relative_to(a.modules))
    with path.open("rb") as file:
        entries[name] = hashlib.file_digest(file, "sha256").hexdigest()
fstab = subprocess.check_output(["debugfs", "-R", "cat /etc/fstab", a.device_image])
entries["etc/fstab"] = hashlib.sha256(fstab).hexdigest()
for name, digest in sorted(entries.items()):
    if "\\" in name:
        name = name.replace("\\", "\\\\")
        digest = "\\" + digest
    print(f"{digest}  {name}")
