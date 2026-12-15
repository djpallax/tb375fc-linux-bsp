"""Boot the board kernel and Arch through systemd with a disposable disk overlay."""
import argparse
from pathlib import Path
import subprocess
import time
from uuid import UUID
from tempfile import TemporaryDirectory

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("kernel", type=Path)
parser.add_argument("filesystem", type=Path)
parser.add_argument("log", type=Path)
parser.add_argument("--root-partuuid", type=UUID, help="Use the tablet's 4096-byte GPT disk geometry")
args = parser.parse_args()
root = f"PARTUUID={args.root_partuuid}" if args.root_partuuid else "/dev/vda"
geometry = ",logical_block_size=4096,physical_block_size=4096" if args.root_partuuid else ""
cmd = [
    "qemu-system-aarch64", "-machine", "virt,gic-version=3", "-cpu", "max",
    "-m", "2048", "-smp", "4", "-nographic", "-nodefaults", "-monitor", "none",
    "-serial", "stdio", "-no-reboot", "-kernel", str(args.kernel.resolve()),
    "-drive", "if=none,id=os,file=os.qcow2,format=qcow2",
    "-device", "virtio-blk-device,drive=os" + geometry, "-device", "virtio-rng-device",
    "-append", f"console=ttyAMA0 root={root} rw rootfstype=ext4 rootwait "
               "systemd.unit=multi-user.target systemd.show_status=yes",
]
with TemporaryDirectory() as tmp:
    subprocess.run(["qemu-img", "create", "-q", "-f", "qcow2", "-F", "raw",
                    "-b", args.filesystem.resolve(), "os.qcow2"], cwd=tmp, check=True)
    with args.log.open("wb") as log, subprocess.Popen(
            cmd, cwd=tmp, stdin=subprocess.DEVNULL, stdout=log, stderr=log) as proc:
        try:
            for _ in range(240):
                data = args.log.read_bytes()
                if b"login:" in data and b"systemd[1]" in data:
                    print("Arch reached the serial login prompt via systemd")
                    break
                if proc.poll() is not None or b"Kernel panic" in data:
                    raise SystemExit(f"Boot terminated. See {args.log}")
                time.sleep(1)
            else:
                raise SystemExit(f"Timed out before login. See {args.log}")
        finally:
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=10)
