#!/usr/bin/env bash
# Install the board console on the existing Arch ext4 from OrangeFox A.
set -euo pipefail
lab=$(cd "$(dirname "$0")/.." && pwd)
dev=(adb -s "${1:?ADB serial}")
work=$("${dev[@]}" shell 'mktemp -d /tmp/tb-arch.XXXXXX' | tr -d '\r')
[[ $work =~ ^/tmp/tb-arch\.[[:alnum:]]+$ ]]
tar --owner=0 --group=0 --numeric-owner -C "$lab/rootfs" -cf - . | "${dev[@]}" shell -T "cat > '$work/overlay.tar'"
if [[ -n ${2:-} ]]; then
    "${dev[@]}" push "$2" "$work/boot-b.sha256" >/dev/null
fi
"${dev[@]}" shell -T sh -s "$work" <<'SH'
set -eu
work=$1
root=$work/root
test "$(getprop ro.boot.slot_suffix)" = _a
test "$(getprop ro.bootmode)" = recovery
test "$(bootctl get-snapshot-merge-status)" = none
part=/dev/block/by-name/archroot
test "$(readlink -f "$part")" = /dev/block/sdc83
test "$(blockdev --getsize64 "$part")" = 141339623424
mkdir "$root"
mount -t ext4 "$part" "$root"
trap 'umount "$root"' EXIT
grep -q '^ID=archarm$' "$root/usr/lib/os-release"
if [ -f "$work/boot-b.sha256" ]; then
    [ "$(wc -l < "$work/boot-b.sha256")" -eq 6 ]
    for name in boot_b dtbo_b init_boot_b lk_b vbmeta_b vendor_boot_b; do
        digest=$(awk -v n="$name" '$2==n && NF==2 {print $1}' "$work/boot-b.sha256")
        actual=$(sha256sum "/dev/block/by-name/$name")
        test "${actual%% *}" = "$digest"
    done
    mkdir -p "$root/etc/tb375fc"
    cp "$work/boot-b.sha256" "$root/etc/tb375fc/boot-b.sha256.tmp"
    chmod 644 "$root/etc/tb375fc/boot-b.sha256.tmp"
    mv "$root/etc/tb375fc/boot-b.sha256.tmp" "$root/etc/tb375fc/boot-b.sha256"
    rm "$work/boot-b.sha256"
fi
tar -xf "$work/overlay.tar" -C "$root"
chmod 755 "$root/usr/local/sbin/tb375fc-usb-console"
chmod 755 "$root/usr/local/libexec/tb375fc-slot-keep"
chroot "$root" /usr/bin/systemctl --root=/ enable tb375fc-usb-console.service tb375fc-slot-keep.service
test -L "$root/etc/systemd/system/multi-user.target.wants/tb375fc-usb-console.service"
sync
umount "$root"
trap - EXIT
rm "$work/overlay.tar"
rmdir "$root" "$work"
SH
