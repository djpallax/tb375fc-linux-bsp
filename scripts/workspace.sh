#!/usr/bin/env bash
# Clone and verify the kernel for the checked-out BSP. Never reset local work.
set -euo pipefail
cd "$(dirname "$0")/.."
v=${1:-7.3.6}
case "$v" in 7.3.5|7.3.6) ;; *) echo 'Expected 7.3.5 or 7.3.6' >&2; exit 2;; esac
dest=${2:-build/linux}
if [[ -e $dest || -L $dest ]]; then
    echo "Already exists: $dest. Choose a new directory as argument 2." >&2
    exit 1
fi
expected=$(awk -v v="$v" '$1==v {print $4}' kernel/sources.tsv)
git clone --single-branch --depth=16 --no-tags --branch "tb375fc-$v" \
  https://github.com/djpallax/linux-tb375fc.git "$dest"
git -C "$dest" remote add upstream https://github.com/gregkh/linux.git
if [[ $(git -C "$dest" rev-parse 'HEAD^{tree}') != "$expected" ]]; then
    echo "Tree mismatch. Check BSP and kernel revisions. Kept $dest untouched after cloning." >&2
    exit 1
fi
tests/profile.sh "$dest"
python3 tests/slot-control.py
echo "Verified TB375FC $v in $dest"
