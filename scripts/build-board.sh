#!/usr/bin/env bash
# Build the distribution kernel and install its loadable modules into a staging directory.
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd)
src=$(realpath "${1:?kernel tree with the board patches}")
out=$(realpath -m "${2:?build directory}")
modules=$(realpath -m "${3:?module staging directory}")
mkdir -p "$out" "$modules"
kmake=(make -C "$src" O="$out" ARCH=arm64 LLVM=1 LOCALVERSION=)
"${kmake[@]}" defconfig
(cd "$out" && "$src/scripts/kconfig/merge_config.sh" -m -O "$out" "$out/.config" "$repo/configs/board.config")
"${kmake[@]}" olddefconfig
"${kmake[@]}" -j"${JOBS:-8}" Image modules mediatek/mt6897-lenovo-tb375fc.dtb
"${kmake[@]}" -j"${JOBS:-8}" INSTALL_MOD_PATH="$modules" INSTALL_MOD_STRIP=1 modules_install
