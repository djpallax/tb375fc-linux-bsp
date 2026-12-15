#!/usr/bin/env bash
# Run Arch binaries with their own libc on the physical CPU inside the recovery ramdisk.
set -euo pipefail
archive=$(realpath "${1:?verified Arch Linux ARM rootfs.tar.gz}")
serial=${2:?ADB serial}
adbdev=(adb -s "$serial")
test "$("${adbdev[@]}" shell getprop ro.bootmode | tr -d '\r')" = recovery
stage=$(mktemp -d)
trap 'rm -rf -- "$stage"' EXIT
bsdtar -xf "$archive" -C "$stage" './lib' './usr/bin/bash' './usr/bin/uname' \
    './usr/lib/ld-linux-aarch64.so.1' './usr/lib/libc.so.6' './usr/lib/libreadline.so.8*' \
    './usr/lib/libncursesw.so.6*' './usr/lib/os-release'
dst=$("${adbdev[@]}" shell 'mktemp -d /tmp/arch-smoke.XXXXXX' | tr -d '\r')
[[ $dst =~ ^/tmp/arch-smoke\.[[:alnum:]]+$ ]]
cleanup() {
    "${adbdev[@]}" shell rm -r "$dst"
    rm -rf -- "$stage"
}
trap cleanup EXIT
bsdtar -C "$stage" -cf - . | "${adbdev[@]}" shell -T "cd '$dst' && tar -xf -"
"${adbdev[@]}" shell -T "chroot '$dst' /usr/bin/bash --noprofile --norc -s" <<'SH'
set -eu
. /usr/lib/os-release
test "$ID" = archarm
test "$(/usr/bin/uname -m)" = aarch64
printf 'ARCH_RECOVERY_OK id=%s arch=%s kernel=%s bash=%s\n' "$ID" "$(/usr/bin/uname -m)" "$(/usr/bin/uname -r)" "$BASH_VERSION"
SH
