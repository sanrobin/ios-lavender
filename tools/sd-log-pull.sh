#!/bin/sh
# Read the lavender console log (kernel patch 0156) from the microSD in a
# phone booted to recovery (adb root shell). Only reads: 4 MiB + 4 KiB of
# unpartitioned card space right after the iosroot partition.
#   tools/sd-log-pull.sh OUT.txt [CARD_DEV]
set -eu
out=${1:?usage: sd-log-pull.sh OUT.txt [CARD_DEV]}
dev=${2:-/dev/block/mmcblk1}
# iosroot = sectors 2048..50333695; the log starts at the next 1 MiB boundary
lba=50333696
adb exec-out "dd if=$dev bs=512 skip=$lba count=8200 2>/dev/null" > "$out.bin"
echo "$dev: read sectors $lba.. ($(stat -c %s "$out.bin") bytes)" >&2
python3 "$(dirname "$0")/sweet-log.py" "$out.bin" "$out"
