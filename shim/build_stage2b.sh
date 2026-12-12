#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
prefix=${CROSS_COMPILE:-aarch64-linux-gnu-}
out=out/stage2b
mkdir -p "$out"
flags=(-O2 -Wall -Wextra -Werror -march=armv8-a -mgeneral-regs-only -mstrict-align
       -ffreestanding -fno-builtin -fno-pic -fno-pie -fno-stack-protector
       -fno-unwind-tables -fno-asynchronous-unwind-tables)
objs=()
for src in start_stage2b.S stage2b.c console.c fdt.c; do
    obj="$out/${src%.*}.o"
    "${prefix}gcc" "${flags[@]}" -c "$src" -o "$obj"
    objs+=("$obj")
done
"${prefix}readelf" -r "${objs[@]}" > "$out/relocations.txt"
if grep -q R_AARCH64_ABS64 "$out/relocations.txt"; then exit 1; fi
"${prefix}gcc" -nostdlib -static -T shim.ld -Wl,--build-id=none,-N,--no-warn-rwx-segments "${objs[@]}" -o "$out/probe.elf"
"${prefix}objdump" -d "$out/probe.elf" > "$out/probe.dis"
"${prefix}readelf" -SW "$out/probe.elf" > "$out/sections.txt"
"${prefix}objcopy" -O binary "$out/probe.elf" "$out/Image"
end=$("${prefix}nm" "$out/probe.elf" | awk '$3=="_end"{print $1}')
truncate -s "$((16#$end))" "$out/Image"
python3 ../tools/extract_dtb.py "$out/lavender.dtb"
gzip -9nc "$out/Image" > "$out/kernel.gz-dtb"
cat "$out/lavender.dtb" >> "$out/kernel.gz-dtb"
python3 ../tools/mkbootimg_v0.py --kernel "$out/kernel.gz-dtb" --dummy_ramdisk \
    --output "$out/stage2b-boot-gz-ramdisk.img" --cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"
sha256sum "$out/stage2b-boot-gz-ramdisk.img"
