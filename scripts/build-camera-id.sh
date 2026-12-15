#!/usr/bin/env bash
set -euo pipefail

repo=$(cd "$(dirname "$0")/.." && pwd)
src=$(realpath "${1:?árbol de kernel nativo}")
out=$(realpath "${2:?build completo y configurado de Arch}")
base=$(realpath "${3:?DTS preprocesado de camera-rails-v2}")
key=$(realpath "${4:?clave local de desarrollo AVB}")
dest=$(realpath -m "${5:?directorio para la nueva imagen y el módulo}")
mkdir -p "$dest/module"
test ! -e "$dest/boot.img"
test -s "$out/Module.symvers"
test -s "$out/tb375fc-diagnostic.dtb"

probe="$repo/bringup/camera-probe"
cat "$base" "$probe/camera-id.dtsi" > "$dest/camera-id.dts"
dtc -I dts -O dtb -o "$dest/camera-id.dtb" "$dest/camera-id.dts"
cp "$probe"/{Makefile,tb375fc-camera-id.c,tb375fc-camera-power.c,tb375fc-camsv-dma.c} "$dest/module/"

saved=$(mktemp "$out/camera-id-dtb.XXXXXX")
cp "$out/tb375fc-diagnostic.dtb" "$saved"
object="$out/arch/arm64/kernel/tb375fc-dtb.o"
trap 'mv "$saved" "$out/tb375fc-diagnostic.dtb"; rm -f "$object"' EXIT
cp "$dest/camera-id.dtb" "$out/tb375fc-diagnostic.dtb"
rm -f "$object"

export LC_ALL=C KBUILD_BUILD_TIMESTAMP="2026-11-18 00:00:00 +0000"
export KBUILD_BUILD_USER=tb375fc KBUILD_BUILD_HOST=local KBUILD_BUILD_VERSION=1
kmake=(make -C "$src" O="$out" ARCH=arm64 LLVM=1 LOCALVERSION=)
"${kmake[@]}" -j"${JOBS:-8}" Image
"${kmake[@]}" M="$dest/module" modules
case "$(cat "$out/include/config/kernel.release")" in 7.3.[56]-tb375fc) ;; *) echo "Unexpected kernel release" >&2; exit 1 ;; esac
python3 - "$dest/camera-id.dtb" "$out/arch/arm64/boot/Image" <<'PY'
from pathlib import Path
import sys

if Path(sys.argv[1]).read_bytes() not in Path(sys.argv[2]).read_bytes():
    sys.exit("DTB de identificación ausente en Image")
PY
lz4 -l -9 -fq "$out/arch/arm64/boot/Image" "$dest/Image.lz4"
mkbootimg --header_version 4 --kernel "$dest/Image.lz4" --cmdline '' -o "$dest/boot-unsigned.img"
"$repo/scripts/sign-boot.sh" "$dest/boot-unsigned.img" "$key" "$dest/boot.img"
