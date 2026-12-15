#!/usr/bin/env bash
# Build the RAM-only native diagnostic from the patched v7.3.5 tree.
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd)
src=$(realpath "${1:?kernel tree}")
fdt=$(realpath "${2:?live FDT of the target firmware}")
out=$(realpath -m "${3:?output directory}")
mode=${4:-screen}
case "$mode" in screen|storage|storage-fw) ;; *) echo 'Expected screen, storage, or storage-fw' >&2; exit 2;; esac
mkdir -p "$out"
export LC_ALL=C SOURCE_DATE_EPOCH=1794950400 KBUILD_BUILD_USER=tb375fc KBUILD_BUILD_HOST=local
export KBUILD_BUILD_TIMESTAMP="2026-11-18 00:00:00 +0000" KBUILD_BUILD_VERSION=1
cc=${AARCH64_CC:-aarch64-linux-gnu-gcc}
python3 "$repo/scripts/early-dts.py" "$fdt" "$out/diag.dts"
sources=("$repo/scripts/diagnostic-init.c" "$repo/scripts/diagnostic-screen.c")
if [[ $mode != screen ]]; then
    overlay=ufs-stage
    if [[ $mode == storage-fw ]]; then overlay=ufs-firmware; fi
    cat "$repo/configs/$overlay.dtsi" >> "$out/diag.dts"
    sources=(-DTB375FC_STORAGE_PROBE "${sources[@]}" "$repo/scripts/diagnostic-storage.c")
fi
clang -E -P -x assembler-with-cpp -nostdinc -undef -D__DTS__ \
    -I "$src/arch/arm64/boot/dts/mediatek" -I "$src/scripts/dtc/include-prefixes" \
    "$out/diag.dts" -o "$out/diag.pre.dts"
dtc -I dts -O dtb -o "$out/tb375fc-diagnostic.dtb" "$out/diag.pre.dts"
"$cc" -static -Os -s -Wl,--build-id=none "${sources[@]}" -o "$out/diag-init"
touch -d "@$SOURCE_DATE_EPOCH" "$out/diag-init"
cat > "$out/diag.list" <<LIST
dir /dev 0755 0 0
dir /proc 0555 0 0
dir /sys 0555 0 0
dir /arch 0755 0 0
nod /dev/console 0600 0 0 c 5 1
file /init $out/diag-init 0755 0 0
LIST
kmake=(make -C "$src" O="$out" ARCH=arm64 LLVM=1 LOCALVERSION=)
KCONFIG_ALLCONFIG="$repo/configs/diagnostic.config" "${kmake[@]}" allnoconfig
"$src/scripts/config" --file "$out/.config" --set-str INITRAMFS_SOURCE "$out/diag.list" -e INITRAMFS_FORCE
"${kmake[@]}" olddefconfig
for key in INITRAMFS_FORCE FB_SIMPLE FB_DEVICE FRAMEBUFFER_CONSOLE PSTORE_RAM PSTORE_CONSOLE PSTORE_PMSG; do
    grep -qx "CONFIG_${key}=y" "$out/.config" || { echo "Missing $key" >&2; exit 1; }
done
# Kbuild cannot discover the .incbin dependency in an existing assembler object.
touch "$out/tb375fc-diagnostic.dtb"
if [[ -f "$out/arch/arm64/kernel/tb375fc-dtb.o" ]]; then
    unlink "$out/arch/arm64/kernel/tb375fc-dtb.o"
fi
"${kmake[@]}" -j"${JOBS:-8}" Image
kernel="$out/arch/arm64/boot/Image"
python3 - "$kernel" "$out/tb375fc-diagnostic.dtb" <<'PY'
import sys,struct
from pathlib import Path
image=Path(sys.argv[1]).read_bytes()
assert image[56:60]==b'ARM\x64' and 0 < struct.unpack_from('<Q',image,16)[0] < 0x7c80000
assert Path(sys.argv[2]).read_bytes() in image
PY
lz4 -l -9 -fq "$kernel" "$out/Image.lz4"
mkbootimg --header_version 4 --kernel "$out/Image.lz4" --cmdline '' -o "$out/boot-diagnostic.img"
test "$(stat -c %s "$out/boot-diagnostic.img")" -le 67108864
(cd "$out" && sha256sum boot-diagnostic.img tb375fc-diagnostic.dtb arch/arm64/boot/Image > DIAGNOSTIC.sha256)
