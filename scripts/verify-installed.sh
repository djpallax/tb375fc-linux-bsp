#!/usr/bin/env bash
# Verify an installed ext4 from recovery without changing its contents.
set -euo pipefail
serial=${1:?ADB serial}
manifest=$(realpath "${2:?manifest from arch-file-hashes.py}")
test -s "$manifest"
adbdev=(adb -s "$serial")
tmp=$("${adbdev[@]}" shell 'mktemp -d /tmp/arch-verify.XXXXXX' | tr -d '\r')
[[ $tmp =~ ^/tmp/arch-verify\.[[:alnum:]]+$ ]]
"${adbdev[@]}" push "$manifest" "$tmp/files.sha256" >/dev/null
"${adbdev[@]}" shell -T sh -s "$tmp" <<'SH'
set -eu
base=$1
root="$base/root"
dev=/dev/block/by-name/archroot
test "$(getprop ro.bootmode)" = recovery
test "$(getprop ro.boot.slot_suffix)" = _a
test "$(readlink -f "$dev")" = /dev/block/sdc83
test "$(blockdev --getsize64 "$dev")" = 141339623424
mkdir "$root"
e2fsck -fn "$dev"
mount -t ext4 -o ro,noload "$dev" "$root"
trap 'umount "$root"' EXIT
df -h "$root"
chroot "$root" /usr/bin/bash --noprofile --norc -c '
    set -eu
    . /usr/lib/os-release
    test "$ID" = archarm
    test "$(/usr/bin/uname -m)" = aarch64
    test -s /usr/lib/modules/7.3.5-tb375fc/modules.dep
    printf "ARCH_INTERNAL_OK id=%s arch=%s kernel=%s\n" "$ID" "$(/usr/bin/uname -m)" "$(/usr/bin/uname -r)"
    /usr/bin/cat /etc/fstab
    /usr/bin/pacman -Q systemd bash'
chroot "$root" /usr/bin/sha256sum --quiet --strict -c - < "$base/files.sha256"
count=$(wc -l < "$base/files.sha256")
echo "Verified $count regular-file checksums"
umount "$root"
trap - EXIT
rm "$base/files.sha256"
rmdir "$root" "$base"
SH
