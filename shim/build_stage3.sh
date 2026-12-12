#!/bin/bash
# Stage 3 fake-kernel handoff image (docs/lavender/STAGE3_PLAN.md). Same boot.img v0
# packaging as Stage 2b: gzip Image + appended lavender DTB, dummy ramdisk.
set -euo pipefail
cd "$(dirname "$0")"
prefix=${CROSS_COMPILE:-aarch64-linux-gnu-}
out=out/stage3
mkdir -p "$out"
flags=(-O2 -Wall -Wextra -Werror -march=armv8-a -mgeneral-regs-only -mstrict-align
       -ffreestanding -fno-builtin -fno-pic -fno-pie -fno-stack-protector
       -fno-unwind-tables -fno-asynchronous-unwind-tables)
# Fake kernel: position independent, flat binary, entered at offset 0.
"${prefix}gcc" -c -x assembler-with-cpp stage3_kernel.S -o "$out/kernel.o"
"${prefix}ld" -Ttext=0 --build-id=none "$out/kernel.o" -o "$out/kernel.elf"
"${prefix}objcopy" -O binary -j .text "$out/kernel.elf" "$out/kernel.bin"
"${prefix}objdump" -d "$out/kernel.elf" > "$out/kernel.dis"
objs=()
for src in start_stage3.S stage3.c console.c fdt.c; do
    obj="$out/${src%.*}.o"
    "${prefix}gcc" "${flags[@]}" -c "$src" -o "$obj"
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
python3 ../tools/mkbootimg_v0.py --kernel "$out/kernel.gz-dtb" --dummy_ramdisk \
    --output "$out/stage3-boot-gz-ramdisk.img" --cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"
ls -l "$out/kernel.bin" "$out/Image" "$out/stage3-boot-gz-ramdisk.img"
sha256sum "$out/kernel.bin" "$out/stage3-boot-gz-ramdisk.img"
