#!/usr/bin/env bash
# Build a small ARM64 kernel to exercise Arch userspace on QEMU virt.
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd)
src=$(realpath "${1:?patched kernel tree without forced builtin DTB}")
out=$(realpath -m "${2:?build directory}")
mkdir -p "$out"
opts=(make -C "$src" O="$out" ARCH=arm64 LLVM=1 LOCALVERSION=)
KCONFIG_ALLCONFIG="$repo/configs/diagnostic.config" "${opts[@]}" allnoconfig
"$src/scripts/config" --file "$out/.config" -e VIRTIO_MENU -e VIRTIO_MMIO -e VIRTIO_BLK -e BLK_DEV \
    -e DEVTMPFS_MOUNT -e TMPFS -e SHMEM -e BINFMT_SCRIPT -e UNIX98_PTYS -d CMDLINE_FORCE --set-str CMDLINE ""
"${opts[@]}" olddefconfig
grep -qx CONFIG_VIRTIO_BLK=y "$out/.config"
"${opts[@]}" -j"${JOBS:-8}" Image
