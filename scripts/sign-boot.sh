#!/usr/bin/env bash
# Build a full 64 MiB boot partition with a locally signed Android Verified Boot footer.
set -euo pipefail
raw=$(realpath "${1:?boot image from build-native-arch or build-diagnostic}")
key=$(realpath "${2:?local RSA-2048 AVB development key}")
out=$(realpath -m "${3:?new signed image path}")
test ! -e "$out"
test "$(basename "$out")" = boot.img
test -s "$raw"
test "$(head -c 8 "$raw")" = 'ANDROID!'
stage=$(mktemp -d "$(dirname "$out")/.sign-boot.XXXXXXXX")
tmp="$stage/boot.img"
trap 'rm -f -- "$tmp"; rmdir "$stage"' EXIT
cp -- "$raw" "$tmp"
salt=$(sha256sum "$raw" | cut -d ' ' -f1)
avbtool add_hash_footer --image "$tmp" --partition_name boot --partition_size 67108864 \
    --algorithm SHA256_RSA2048 --key "$key" --salt "$salt" --hash_algorithm sha256
avbtool verify_image --image "$tmp" --key "$key"
test "$(stat -c %s "$tmp")" = 67108864
mv "$tmp" "$out"
(cd "$(dirname "$out")" && sha256sum "$(basename "$out")" > "$(basename "$out").sha256")
