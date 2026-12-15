#!/usr/bin/env bash
# Recover the TB375FC host controller after "HC died" with no USB children left.
set -euo pipefail

controller=11200000.usb
driver=/sys/bus/platform/drivers/xhci-mtk
role=/sys/class/usb_role/11201000.usb-role-switch/role

test "$(id -u)" -eq 0
grep -azFxq lenovo,tb375fc /sys/firmware/devicetree/base/compatible
test "$(cat "$role")" = host
test -L "$driver/$controller"

shopt -s nullglob
root_hubs=("$driver/$controller"/usb[0-9]*)
test "${#root_hubs[@]}" -gt 0
for root_hub in "${root_hubs[@]}"; do
    bus=$(cat "$root_hub/busnum")
    children=("$root_hub/$bus-"[1-9]*)
    if (( ${#children[@]} )); then
        printf 'El controlador todavía tiene dispositivos USB. Se cancela el reinicio.\n' >&2
        exit 1
    fi
done

printf '%s\n' "$controller" > "$driver/unbind"
printf '%s\n' "$controller" > "$driver/bind"
