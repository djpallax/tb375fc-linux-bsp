# Build and validation

## Sources

Use a case-sensitive Linux filesystem, GNU Make, Git, tar, xz, curl,
SHA-256 tools, Clang/LLVM/LLD, flex, bison, bc, libelf, OpenSSL, kmod,
Python 3, dtc/fdtget, xxd, lz4 and mkbootimg. The lab used LLVM 23.1.5.
Run from main. The preparation script accepts an optional third argument
pointing at an existing linux-VERSION.tar.xz. It checks the archive, base
tree and patched tree. Use a new destination. The manifest columns are
version, archive SHA-256, base Git tree and final Git tree.

```sh
mkdir -p build
scripts/prepare-kernel.sh 7.3.6 build/linux
tests/profile.sh build/linux
```

Alternatively use [the workspace helper](WORKSPACE.md) to clone the matching kernel branch into build/linux. The patches
are already applied there. The optional EFI patch is outside the series and
should only be applied for the corresponding EFI boot path.

## Native board profile

The bootloader provides reserved RAM, the display handoff and normal-boot
radio and GPUEB resources. Recovery may report a different layout. Use the
private FDT from the target device and validate the handoff against that
firmware and slot. A mismatched profile can boot without touch or radios.
Check the [recovery investigation](history/RESTORE.md).

LK A and LK B reserve different addresses. If the image is started by the
other slot, add the missing ranges to its embedded DTB with
[merge-lk-reservations.py](../scripts/merge-lk-reservations.py) and relink.

Keep the output outside the repository. Set LK_FDT, ARCHROOT_PARTUUID and
OUT to local values, with OUT a new directory. This builds an unsigned boot
container and matching modules. It does not install them.

```sh
umask 077
scripts/profile.sh "$PWD/build/linux" "$LK_FDT" "$ARCHROOT_PARTUUID" "$OUT"
make -C "$PWD/build/linux" O="$OUT" ARCH=arm64 LLVM=1 LOCALVERSION= -j8 modules
make -C "$PWD/build/linux" O="$OUT" ARCH=arm64 LLVM=1 LOCALVERSION= INSTALL_MOD_PATH="$OUT/stage" modules_install
```

The [profile](../profiles/prc-12g.list) reconstructs the lab sequence for
display, radios, power, DP, pogo and video. The wrapper adds the private
LVTS include. The base build adds UFS, merges board.config into arm64
defconfig and embeds the resulting DTB. The USB 2.0 restriction is intentional.
Treat this order as experimental. The [reference config](../kernel/configs/7.3.6.config)
has its forced command line and initramfs path cleared. Never use that file
unchanged for boot. Historical build-board and QEMU scripts expect a kernel
without forced DT embedding. For their 7.3.5 board-only variant apply just
patches 0001, 0003, 0004 and 0006 to a fresh vanilla tree.

## External modules

Use the exact matching configured build, including Module.symvers. Copy
sources to a fresh directory to keep generated data private.

```sh
for name in camera-probe video-overlay; do
    cp -R "bringup/$name" "$OUT/$name"
    make -C "$PWD/build/linux" O="$OUT" ARCH=arm64 LLVM=1 LOCALVERSION= M="$OUT/$name" modules
done
```

The camera probes require separate test DTs. Do not autoload them. For video,
follow the [late-load recipe](../bringup/VIDEO-Y-ESTABILIDAD.md). Never mix old
modules with a new build under the same release string. Stage fresh and run
depmod for the target installation.

## Inputs needed on each device

| Function | Input, integration and constraints |
|---|---|
| Touch | Own panel firmware novatek_ts_fw_boe.bin and novatek_ts_fw_tm.bin under /usr/lib/firmware/lenovo/tb375fc/. See [display startup](../bringup/README.md). |
| Wi-Fi and Bluetooth | Normal LK boot, own wifi-nvram.bin with mode 0600, then Wi-Fi before Bluetooth. Generate a local address per install. |
| GPU and thermals | LK GPUEB memory, devinfo generated privately by thermal-calibration.py, appropriate Mali CSF firmware from a licensed distribution. |
| Speakers | Matching ACF and the unit's aw_cali.bin. Keep protection limits in place. See [audio validation](../bringup/PERIFERICOS.md). |
| Charging | Verify connector temperature, regulator and charger ordering on the target hardware before enabling the PD service. Keep direct charging disabled. |
| Video | VCP, DVFSRC and VDEC, the overlay module and the linked VA-API source. |
| Camera | Private sensor mode table for the stream test only. Read the [handoff](research/CAMERA.md). |

Each bringup/*-userspace directory mirrors the filesystem root. Inspect its
systemd units, module rules and scripts individually before porting. Review
the distribution's existing services to avoid conflicting device managers.
The [Arch archive](history/ARCH.md) documents prior layout and boot tests.
Never apply its partition changes as a generic install procedure.
