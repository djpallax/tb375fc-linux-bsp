#!/usr/bin/env bash
# Install a locally built image in B from OrangeFox fastbootd on the tested unit.
#
# Modes:
#   recovery  flash boot_b, set_active b, verify in the physical bootloader,
#             then reboot into OrangeFox (select Arch from the recovery UI)
#   normal    flash boot_b, set_active b, reboot directly into Arch
#   check     verify image and pre-flash state only; write nothing
set -euo pipefail
serial=${1:?Fastboot serial}
image=$(realpath "${2:?full image produced by sign-boot.sh}")
mode=${3:-recovery}
case "$mode" in recovery|normal|check) ;; *) echo 'Expected recovery, normal or check' >&2; exit 2;; esac
test "$(stat -c %s "$image")" = 67108864
(cd "$(dirname "$image")" && sha256sum -c "$(basename "$image").sha256")
avbtool verify_image --image "$image"
fb=(fastboot -s "$serial")

# All state reads come from one atomic `getvar all` dump per call site.
# Individual `getvar <key>` calls and fast back-to-back dumps have returned
# stale or truncated output on this device, so every dump is staged in a file
# and accepted only when it contains the expected markers. A dump that fails
# coherence or matches none of the expected values retries a bounded number of
# times, then fails loudly with the dump attached.
tmp_dump=$(mktemp)
tmp_err=$(mktemp)
trap 'rm -f "$tmp_dump" "$tmp_err"' EXIT

_dump_once() {
    timeout 75 "${fb[@]}" getvar all 1>"$tmp_err" 2>"$tmp_dump" \
        && grep -qF '(bootloader) is-userspace:' "$tmp_dump"
}

_dump_value() {
    python3 - "$1" "$tmp_dump" <<'PY'
import sys
want = "(bootloader) " + sys.argv[1] + ":"
for line in open(sys.argv[2]):
    line = line.rstrip("\n")
    if line.startswith(want):
        print(line[len(want):])
        break
PY
}

verify_state() {
    # Args: key=value pairs. One dump, all keys, bounded retry with a real
    # condition (coherent dump + all values matching). Hard fail after retries.
    local attempt
    for attempt in 1 2 3 4; do
        if _dump_once; then
            local ok=1
            local kv key val found
            for kv in "$@"; do
                key=${kv%%=*}
                val=${kv#*=}
                found=$(_dump_value "$key")
                if [[ $found != "$val" ]]; then
                    ok=0
                fi
            done
            if [[ $ok -eq 1 ]]; then
                echo "state verified: $*"
                return 0
            fi
            echo "attempt $attempt: expected ($*), got:" >&2
            for kv in "$@"; do
                echo "  ${kv%%=*}: $(_dump_value "${kv%%=*}")" >&2
            done
        else
            tail -5 "$tmp_err" >&2
        fi
        sleep 2
    done
    echo "fastboot state verification failed: $*" >&2
    cat "$tmp_dump" >&2
    return 1
}

verify_state is-userspace=yes current-slot=a snapshot-update-status=none partition-size:boot_b=0x4000000

if [[ $mode == check ]]; then
    echo "check-only: image verified and pre-flash state matches; nothing was flashed or rebooted"
    exit 0
fi

"${fb[@]}" flash boot_b "$image"
"${fb[@]}" set_active b
if [[ $mode == normal ]]; then
    "${fb[@]}" reboot
    exit
fi

"${fb[@]}" reboot bootloader
verify_state is-userspace=no current-slot=b unlocked=yes version-bootloader=P98300DA2_8fd2b0938_202501171227
"${fb[@]}" reboot recovery
