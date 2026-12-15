#!/usr/bin/env bash
# Create a portable ext4 userspace image. Operate on new regular files only.
set -euo pipefail
dist=$(realpath "${1:?directory containing rootfs.tar.gz, rootfs.sig and arch-builder.asc}")
out=$(realpath -m "${2:?new output directory}")
modules=${3:-}
test ! -e "$out"
mkdir -p "$out"
work=$(mktemp -d "$out/.build.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
export GNUPGHOME="$work/gpg" LC_ALL=C
mkdir -m 700 "$GNUPGHOME"
fpr=68B3537F39A313B3E574D06777193F152BDBE6A6
gpg --batch --dearmor < "$dist/arch-builder.asc" > "$work/build-key.gpg"
gpgv --status-fd=1 --keyring "$work/build-key.gpg" "$dist/rootfs.sig" "$dist/rootfs.tar.gz" > "$out/rootfs-signature.txt"
grep -q "^\[GNUPG:\] VALIDSIG $fpr " "$out/rootfs-signature.txt"
(cd "$dist" && sha256sum rootfs.tar.gz rootfs.sig) > "$out/source.sha256"
input="$dist/rootfs.tar.gz"
if [[ -n "$modules" ]]; then
    modules=$(realpath "$modules")
    test -f "$modules/modules.dep"
    release=$(basename "$modules")
    mkdir -p "$work/tree/usr/lib/modules/$release"
    cp -a "$modules/." "$work/tree/usr/lib/modules/$release/"
    for link in build source; do
        if [[ -L "$work/tree/usr/lib/modules/$release/$link" ]]; then
            unlink "$work/tree/usr/lib/modules/$release/$link"
        fi
    done
    # Preserve the owners, modes, hardlinks and xattrs from the signed root archive.
    bsdtar --format pax -cf "$work/root.tar" "@$input"
    bsdtar --uid 0 --gid 0 --uname root --gname root -rf "$work/root.tar" \
        -C "$work/tree" "usr/lib/modules/$release"
    input="$work/root.tar"
fi
truncate -s 6G "$work/root.ext4"
mke2fs -q -F -t ext4 -b 4096 -m 0 -L archroot -d "$input" "$work/root.ext4"
e2fsck -fn "$work/root.ext4"
debugfs -R 'cat /usr/lib/os-release' "$work/root.ext4" > "$out/os-release"
grep -qi 'arch linux arm' "$out/os-release"
mv "$work/root.ext4" "$out/archroot.ext4"
(cd "$out" && sha256sum archroot.ext4 > image.sha256)
