#!/bin/bash
# Lavender XNU boot image (first XNU boot). Loader = start_xnu.S + xnu_lavender.c +
# loader.c, packaged like Stage 3 (gzip Image + appended lavender DTB, boot.img v0).
# The SWEETXNU payload (tools/mkpayload.py) is the boot.img ramdisk: ABL reports it
# in /chosen linux,initrd-start/end and loader.c finds it there.
#   build_xnu.sh PAYLOAD
set -euo pipefail
cd "$(dirname "$0")"
payload=$(readlink -f "$1")
prefix=${CROSS_COMPILE:-aarch64-linux-gnu-}
out=out/xnu
mkdir -p "$out"
flags=(-O2 -Wall -Wextra -Werror -march=armv8-a -mgeneral-regs-only -mstrict-align
       -ffreestanding -fno-builtin -fno-pic -fno-pie -fno-stack-protector
       -fno-unwind-tables -fno-asynchronous-unwind-tables)
objs=()
for src in start_xnu.S xnu_lavender.c silver_helper.c sdhc_probe.c loader.c console.c fdt.c; do
    obj="$out/${src%.*}.o"
    "${prefix}gcc" "${flags[@]}" ${LOADER_DEFS:-} -c "$src" -o "$obj"
    objs+=("$obj")
done
"${prefix}readelf" -r "${objs[@]}" > "$out/relocations.txt"
if grep -q R_AARCH64_ABS64 "$out/relocations.txt"; then echo "error: absolute relocations" >&2; exit 1; fi
"${prefix}gcc" -nostdlib -static -T shim.ld -Wl,--build-id=none,-N,--no-warn-rwx-segments "${objs[@]}" -o "$out/shim.elf"
"${prefix}objdump" -d "$out/shim.elf" > "$out/shim.dis"
"${prefix}objcopy" -O binary "$out/shim.elf" "$out/Image"
end=$("${prefix}nm" "$out/shim.elf" | awk '$3=="_end"{print $1}')
truncate -s "$((16#$end))" "$out/Image"
python3 ../tools/extract_dtb.py "$out/lavender.dtb"
gzip -9nc "$out/Image" > "$out/kernel.gz-dtb"
cat "$out/lavender.dtb" >> "$out/kernel.gz-dtb"
python3 ../tools/mkbootimg_v0.py --kernel "$out/kernel.gz-dtb" --ramdisk "$payload" \
    --output "$out/xnu-boot.img" --cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"
ls -l "$out/Image" "$out/xnu-boot.img"
sha256sum "$out/xnu-boot.img"
