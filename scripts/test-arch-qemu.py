"""Boot the ARM64 userspace read-only on a kernel with virtio, ext4 and PL011."""
import argparse
from pathlib import Path
import subprocess

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("kernel", type=Path)
p.add_argument("filesystem", type=Path)
p.add_argument("log", type=Path)
a = p.parse_args()
# Feed PID 1 a script on the serial console. The marker includes values read by Arch.
script = b'mount -t proc proc /proc; . /usr/lib/os-release; echo "ARCH_ROOT_OK id=$ID arch=$(uname -m) release=$(uname -r)"\n'
cmd = ["qemu-system-aarch64", "-machine", "virt,gic-version=3", "-cpu", "cortex-a57",
       "-m", "1024M", "-nographic", "-nodefaults", "-monitor", "none", "-serial", "stdio",
       "-no-reboot", "-kernel", str(a.kernel),
       "-drive", f"if=none,id=os,file={a.filesystem},format=raw,readonly=on",
       "-device", "virtio-blk-device,drive=os",
       "-append", "console=ttyAMA0 root=/dev/vda rootfstype=ext4 ro rootwait init=/usr/bin/bash panic=-1"]
import time
with a.log.open("wb") as log, subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=log, stderr=log) as proc:
    try:
        for _ in range(120):
            data = a.log.read_bytes()
            if b"Run /usr/bin/bash as init process" in data:
                break
            if proc.poll() is not None:
                break
            time.sleep(.5)
        time.sleep(.8)
        if proc.poll() is None:
            proc.stdin.write(script)
            proc.stdin.flush()
        for _ in range(60):
            if proc.poll() is not None or b"ARCH_ROOT_OK id=archarm arch=aarch64 release=" in a.log.read_bytes():
                break
            time.sleep(.25)
    finally:
        if proc.poll() is None:
            proc.terminate()
            proc.wait(timeout=10)
lines = [line for line in a.log.read_text(errors="replace").splitlines()
         if "ARCH_ROOT_OK id=archarm arch=aarch64 release=" in line]
if not lines:
    raise SystemExit("No Arch userspace marker; inspect " + str(a.log))
print(lines[-1])
