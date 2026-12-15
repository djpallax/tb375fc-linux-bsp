"""Install the checked 64 GiB Android layout from OrangeFox on the 256 GB SKU."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("--serial", required=True)
p.add_argument("--backup", required=True, type=Path, help="Original validated primary and secondary GPT capture")
p.add_argument("--apply", action="store_true")
a = p.parse_args()
adb = ["adb", "-s", a.serial]


def shell(*cmd):
    return subprocess.check_output(adb + ["shell", "-T", *cmd], text=True).strip()


def region(start):
    return subprocess.check_output(adb + ["exec-out", f"dd if=/dev/block/sdc bs=4096 skip={start:d} count=8 2>/dev/null"])


def require(test, message):
    if not test:
        raise SystemExit(message)


require(shell("getprop", "ro.bootmode") == "recovery" and shell("bootctl", "get-current-slot") == "0",
        "Expected recovery on slot A")
require(shell("bootctl", "get-active-boot-slot") == "0"
        and shell("bootctl", "is-slot-marked-successful", "0") == "1", "Expected a successful active A")
require(shell("bootctl", "get-snapshot-merge-status").lower() == "none", "Virtual A/B update active")
require(shell("cat", "/sys/class/block/sdc/queue/logical_block_size") == "4096"
        and shell("cat", "/sys/class/block/sdc/size") == "499843072", "Unexpected UFS geometry")
require(shell("readlink", "-f", "/dev/block/by-name/userdata") == "/dev/block/sdc80", "Unexpected userdata")
require(not shell("ls", "/sys/class/block/sdc80/holders"), "userdata has a live mapping")
mounts = shell("cat", "/proc/self/mountinfo").splitlines()
userdata_id = shell("cat", "/sys/class/block/sdc80/dev")
require(all(line.split()[4] != "/data" and line.split()[2] != userdata_id for line in mounts), "userdata is mounted")
parts = [("secondary", 62480376), ("primary", 0)]
with TemporaryDirectory() as tmp:
    new = Path(tmp) / "gpt"
    subprocess.run([sys.executable, Path(__file__).with_name("layout.py"), a.backup, "--emit", new], check=True)
    for name, start in parts:
        file = name + "-gpt.bin"
        current = region(start)
        require(len(current) == 32768 and current in [(a.backup/file).read_bytes(), (new/file).read_bytes()],
                "Unexpected live " + name + " GPT")
    if not a.apply:
        print("Preflight passed")
        sys.exit(0)
    for name, start in parts:
        file = name + "-gpt.bin"
        desired = (new/file).read_bytes()
        if region(start) == desired:
            continue
        dest = "/tmp/arch-" + file
        subprocess.run(adb + ["push", str(new/file), dest], check=True)
        require(shell("sha256sum", dest).split()[0] == hashlib.sha256(desired).hexdigest(), "Staging mismatch")
        shell("dd", "if="+dest, "of=/dev/block/sdc", "bs=4096", f"seek={start}", "count=8", "conv=notrunc,fsync")
        require(region(start) == desired, name + " readback mismatch")
        print(name + " GPT installed and verified", flush=True)
