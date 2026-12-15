#!/usr/bin/env bash
# Static linkage only. Never use this synthetic device tree to boot.
set -euo pipefail
src=$(realpath "${1:?path to the complete patched kernel}")
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
{
  echo '#include "mt6897-lenovo-tb375fc.dts"'
  cat configs/ufs-stage.dtsi
  while read -r name; do cat "bringup/$name.dtsi"; echo; done < profiles/prc-12g.list
} > "$tmp/test.dts"
clang -E -P -x assembler-with-cpp -nostdinc -undef -D__DTS__ -I "$src/arch/arm64/boot/dts/mediatek" -I "$src/scripts/dtc/include-prefixes" "$tmp/test.dts" -o "$tmp/test.pre.dts"
dtc -q -I dts -O dtb -o "$tmp/test.dtb" "$tmp/test.pre.dts"
fdtget "$tmp/test.dtb" / model
