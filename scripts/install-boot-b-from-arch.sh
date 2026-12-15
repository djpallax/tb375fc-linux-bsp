#!/usr/bin/env bash
# Install a previously verified full boot image from a running Arch slot B.
set -euo pipefail

image=$(realpath "${1:?ruta a boot.img ya verificado con avbtool}")
digest=${2:?SHA-256 de la imagen}
backup=${3:?directorio de respaldo nuevo}
[[ $digest =~ ^[0-9a-f]{64}$ ]]
test "$(findmnt -nro PARTLABEL /)" = archroot
tr '\000' '\n' < /proc/device-tree/compatible | grep -Fxq lenovo,tb375fc
part=/dev/disk/by-partlabel/boot_b
profile=/etc/tb375fc/boot-b.sha256
test "$(readlink -f "$part")" = /dev/sdc66
test "$(blockdev --getsize64 "$part")" = 67108864
test "$(stat -c %s "$image")" = 67108864

exec {lock}>/run/tb375fc-boot-b-install.lock
flock -n "$lock"

printf '%s  %s\n' "$digest" "$image" | sha256sum -c
(cd /dev/disk/by-partlabel && sha256sum -c "$profile")
mkdir -m 700 -- "$backup"
backup=$(realpath "$backup")
cp -- "$profile" "$backup/previous-profile.sha256"
dd if="$part" of="$backup/previous-boot.img" bs=4M conv=fsync status=none
old=$(awk '$2=="boot_b" {print $1}' "$backup/previous-profile.sha256")
[[ $old =~ ^[0-9a-f]{64}$ ]]
printf '%s  %s\n' "$old" "$backup/previous-boot.img" | sha256sum -c
awk -v digest="$digest" '$2=="boot_b" {$1=digest} {print}' \
    "$backup/previous-profile.sha256" > "$backup/candidate-profile.sha256"

rollback() {
    echo "Error al instalar. Restaurando boot_b desde $backup" >&2
    dd if="$backup/previous-boot.img" of="$part" bs=4M conv=fsync status=none
    install -m 644 "$backup/previous-profile.sha256" "$profile.tmp"
    mv -- "$profile.tmp" "$profile"
    (cd /dev/disk/by-partlabel && sha256sum -c "$profile")
}
trap rollback ERR
dd if="$image" of="$part" bs=4M conv=fsync status=none
(cd /dev/disk/by-partlabel && sha256sum -c "$backup/candidate-profile.sha256")
install -m 644 "$backup/candidate-profile.sha256" "$profile.tmp"
mv -- "$profile.tmp" "$profile"
sync
trap - ERR
