#!/usr/bin/env bash
# Build the MT6897 handheld kernel for the installed Arch ext4 by PARTUUID.
set -euo pipefail
lab=$(cd "$(dirname "$0")/.." && pwd)
src=$(realpath "${1:?native kernel source with builtin DTB patch}")
fdt=$(realpath "${2:?captured FDT}")
uuid=${3:?archroot PARTUUID}
[[ $uuid =~ ^[[:xdigit:]]{8}-[[:xdigit:]]{4}-[[:xdigit:]]{4}-[[:xdigit:]]{4}-[[:xdigit:]]{12}$ ]]
out=$(realpath -m "${4:?build directory}")
mkdir -p "$out"
export LC_ALL=C KBUILD_BUILD_TIMESTAMP="2026-11-18 00:00:00 +0000" KBUILD_BUILD_USER=tb375fc KBUILD_BUILD_HOST=local KBUILD_BUILD_VERSION=1
python3 "$lab/scripts/early-dts.py" "$fdt" "$out/native.dts"
cat "$lab/configs/ufs-stage.dtsi" >> "$out/native.dts"
for overlay in "${@:5}"; do
    printf '\n' >> "$out/native.dts"
    cat "$overlay" >> "$out/native.dts"
done
clang -E -P -x assembler-with-cpp -nostdinc -undef -D__DTS__ \
    -I "$src/arch/arm64/boot/dts/mediatek" -I "$src/scripts/dtc/include-prefixes" \
    "$out/native.dts" -o "$out/native.pre.dts"
dtc -I dts -O dtb -o "$out/tb375fc-diagnostic.dtb" "$out/native.pre.dts"
# An internal archive with no /init lets the kernel mount root= and execute /sbin/init.
cp "$src/usr/default_cpio_list" "$out/root.list"
kmake=(make -C "$src" O="$out" ARCH=arm64 LLVM=1 LOCALVERSION=)
"${kmake[@]}" defconfig
(cd "$out" && "$src/scripts/kconfig/merge_config.sh" -m -O "$out" "$out/.config" "$lab/configs/board.config")
cmdline="root=PARTUUID=$uuid rootfstype=ext4 rootwait=40 ro console=tty0 loglevel=7 panic=25 clk_ignore_unused pd_ignore_unused regulator_ignore_unused arm64.nomte systemd.show_status=yes"
if [[ ${TB375FC_EARLYCON:-0} == 1 ]]; then cmdline+=" earlycon=tb375fb"; fi
"$src/scripts/config" --file "$out/.config" --set-str INITRAMFS_SOURCE "$out/root.list" -e INITRAMFS_FORCE -e CMDLINE_FORCE --set-str CMDLINE "$cmdline"
"${kmake[@]}" olddefconfig
for key in INITRAMFS_FORCE CMDLINE_FORCE SCSI_UFS_MEDIATEK PHY_MTK_UFS EXT4_FS DRM_SIMPLEDRM DRM_FBDEV_EMULATION FRAMEBUFFER_CONSOLE EFI_PARTITION; do
    grep -qx "CONFIG_${key}=y" "$out/.config"
done
if [[ -e "$out/arch/arm64/kernel/tb375fc-dtb.o" ]]; then unlink "$out/arch/arm64/kernel/tb375fc-dtb.o"; fi
"${kmake[@]}" -j"${JOBS:-8}" Image
case "$(cat "$out/include/config/kernel.release")" in 7.3.[56]-tb375fc) ;; *) echo "Unexpected kernel release" >&2; exit 1 ;; esac
python3 - "$out" <<'PY'
from pathlib import Path
import struct
import sys

out = Path(sys.argv[1])
image = (out / "arch/arm64/boot/Image").read_bytes()
if image[56:60] != b"ARM\x64" or not 0 < struct.unpack_from("<Q", image, 16)[0] < 0x7c80000:
    sys.exit("Unexpected arm64 image header or LK load size")
if (out / "tb375fc-diagnostic.dtb").read_bytes() not in image:
    sys.exit("Firmware-specific DTB missing from kernel")
PY
lz4 -l -9 -fq "$out/arch/arm64/boot/Image" "$out/Image.lz4"
mkbootimg --header_version 4 --kernel "$out/Image.lz4" --cmdline '' -o "$out/boot-arch.img"
test "$(stat -c %s "$out/boot-arch.img")" -le 67108864
(cd "$out" && sha256sum boot-arch.img arch/arm64/boot/Image tb375fc-diagnostic.dtb > ARCH.sha256)
