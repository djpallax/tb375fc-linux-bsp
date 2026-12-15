#!/usr/bin/env bash
# Reproduce the kernel branch from a pinned source archive, in a fresh directory.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
v=${1:?kernel version}
case "$v" in 7.3.5|7.3.6) ;; *) exit 2 ;; esac
dest=$(realpath -m "${2:?new directory}")
read -r version checksum base final < <(awk -v v="$v" '$1==v' "$root/kernel/sources.tsv")
mkdir -- "$dest"
if [[ $# == 3 ]]; then
    archive=$(realpath "$3")
else
    archive=$(mktemp)
    trap 'rm -f -- "$archive"' EXIT
    curl -fL --retry 3 "https://cdn.kernel.org/pub/linux/kernel/v7.x/linux-$v.tar.xz" -o "$archive"
fi
echo "$checksum  $archive" | sha256sum -c -
tar --no-same-owner -xJf "$archive" -C "$dest" --strip-components=1
cd "$dest"
git init -q --object-format=sha1 -b "linux-$v-tb375fc"
git -c core.autocrlf=false add -f .
test "$(git write-tree)" = "$base"
patches="$root/kernel/patches/$v"
while read -r patch; do git apply --index "$patches/$patch"; done < "$patches/series"
test "$(git write-tree)" = "$final"
git -c user.name='TB375FC contributors' -c user.email=tb375fc@users.noreply.github.com commit --no-gpg-sign -qm "Reconstruct TB375FC $v"
echo "Verified $v tree $final"
