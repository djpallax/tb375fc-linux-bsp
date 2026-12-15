#!/usr/bin/env bash
# Read the active Lineage device tree and capture idle/preview IOMMU diagnostics.
set -euo pipefail
out=${1:?directorio nuevo para los resultados}
mkdir -- "$out"
adb shell 'test "$(getprop ro.boot.slot_suffix)" = _a && test "$(getprop sys.boot_completed)" = 1'
adb exec-out 'cd /proc/device-tree && tar -cf - .' > "$out/live-dt.tar"
snapshot() {
    adb shell sh -s > "$out/$1.txt" <<'ANDROID'
d=/sys/bus/platform/devices
s="$d/1a00e000.seninf-top/status"
id
for p in "$d"/*1440c000* "$d"/*1a002000* "$d"/*1a005000* "$d"/*1e802000* "$d"/*1a100000*; do
    [ -e "$p" ] || continue
    printf '\n%s\n' "$p"
    for entry in driver iommu_group of_node; do
        [ ! -L "$p/$entry" ] || readlink "$p/$entry"
    done
    if [ -r "$p/power/runtime_status" ]; then cat "$p/power/runtime_status"; fi
done
ls -ld /sys/kernel/debug /sys/kernel/iommu_groups /proc/mtk_iommu* /proc/smi* 2>&1
cat "$s"
ANDROID
}
snapshot idle
adb shell 'for group in /sys/kernel/iommu_groups/*; do echo "$group"; ls "$group/devices"; done; ls -ld /sys/kernel/debug/iommu /sys/kernel/debug/smi /sys/kernel/debug/clk 2>&1 || true' > "$out/groups.txt"
adb shell am start -W -a android.media.action.STILL_IMAGE_CAMERA > "$out/launch.txt"
for i in {1..12}; do
    snapshot preview
    if grep -q 'csi2 packet_cnt_status' "$out/preview.txt"; then break; fi
    sleep 1
done
adb shell am force-stop org.lineageos.aperture
sleep 1
snapshot closed
grep -q 'csi2 packet_cnt_status' "$out/preview.txt"
