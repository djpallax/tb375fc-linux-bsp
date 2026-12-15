#!/usr/bin/env bash
# Construct a native Arch image in a new private output directory.
set -euo pipefail
umask 077
cd_root=$(cd "$(dirname "$0")/.." && pwd)
src=$(realpath "${1:?kernel tree}")
fdt=$(realpath "${2:?private LK FDT}")
uuid=${3:?archroot PARTUUID}
out=$(realpath -m "${4:?new output directory outside the repository}")
case "$out/" in "$cd_root/"*) echo "Choose a private directory outside this repository." >&2; exit 2;; esac
mkdir -m 700 "$out"
python3 "$cd_root/scripts/thermal-calibration.py" "$fdt" "$out/thermal-calibration.dtsi"
fragments=()
while read -r name; do
    fragments+=("$cd_root/bringup/$name.dtsi")
done < "$cd_root/profiles/prc-12g.list"
exec "$cd_root/scripts/build-native-arch.sh" "$src" "$fdt" "$uuid" "$out" "${fragments[@]}" "$out/thermal-calibration.dtsi"
