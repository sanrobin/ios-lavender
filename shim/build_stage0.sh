#!/bin/bash
# Build Stage 0 diagnostic boot shim for Xiaomi Redmi Note 7 (lavender).
# Outputs:
#   out/stage0-boot.img         (Android boot image v0, no ramdisk)
#   out/stage0-boot-ramdisk.img (Android boot image v0, with dummy empty ramdisk)
set -euo pipefail
cd "$(dirname "$0")"

CC=${CROSS_COMPILE:-aarch64-linux-gnu-}gcc
OBJCOPY=${CROSS_COMPILE:-aarch64-linux-gnu-}objcopy
READELF=${CROSS_COMPILE:-aarch64-linux-gnu-}readelf
NM=${CROSS_COMPILE:-aarch64-linux-gnu-}nm

CFLAGS="-O2 -ffreestanding -nostdlib -fno-pic -mgeneral-regs-only -mstrict-align -fno-stack-protector -Wall -Wextra"
mkdir -p out

echo "[1/6] Compiling Stage 0 sources..."
for f in start.S stage0.c console.c fdt.c; do
	$CC $CFLAGS -c $f -o out/${f%.*}.o
done

echo "[2/6] Checking for absolute relocations in C objects..."
abs=$($READELF -r out/stage0.o out/console.o out/fdt.o | grep -c ABS64 || true)
if [ "$abs" != 0 ]; then
	echo "error: $abs absolute relocations found in Stage 0 objects!" >&2
	exit 1
fi
echo "  Passed: 0 ABS64 relocations (code is link-agnostic & PC-relative)."

echo "[3/6] Linking Stage 0 ELF..."
$CC $CFLAGS -static -T shim.ld -Wl,--build-id=none -Wl,--no-warn-rwx-segments -Wl,-N \
	out/start.o out/stage0.o out/console.o out/fdt.o -o out/stage0.elf

$OBJCOPY -O binary out/stage0.elf out/Image

# Align and pad Image to _end
size=$((16#$($NM out/stage0.elf | awk '$3=="_end"{print $1}')))
truncate -s "$size" out/Image
echo "  Raw Stage 0 Image size: $size bytes"

echo "[4/7] Extracting lavender DTB..."
python3 ../tools/extract_dtb.py out/lavender.dtb

# Prepare uncompressed Image-dtb
cat out/Image out/lavender.dtb > out/Image-dtb
image_dtb_size=$(wc -c < out/Image-dtb)
echo "  Raw Image + Appended DTB size: $image_dtb_size bytes"

# Prepare gzip-compressed Image.gz-dtb
gzip -n -9 -c out/Image > out/Image.gz
cat out/Image.gz out/lavender.dtb > out/Image.gz-dtb
image_gz_dtb_size=$(wc -c < out/Image.gz-dtb)
echo "  Gzip Image.gz + Appended DTB size: $image_gz_dtb_size bytes"

echo "[5/7] Packaging gzip variants (Recommended)..."
# Variant 1: Gzip + Dummy Ramdisk (Recommended #1: closest to working recovery template)
python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image.gz-dtb \
	--dummy_ramdisk \
	--output out/stage0-boot-gz-ramdisk.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

# Variant 2: Gzip + No Ramdisk
python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image.gz-dtb \
	--output out/stage0-boot-gz.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

echo "[6/7] Packaging raw Image variants..."
# Variant 3: Raw Image + Dummy Ramdisk
python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image-dtb \
	--dummy_ramdisk \
	--output out/stage0-boot-ramdisk.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

# Variant 4: Raw Image + No Ramdisk
python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image-dtb \
	--output out/stage0-boot.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

echo "[7/7] Verifying built artifacts..."
echo "=== STAGE 0 BUILD SUCCESSFUL ==="
ls -lh out/Image out/Image.gz out/Image-dtb out/Image.gz-dtb \
	out/stage0-boot-gz-ramdisk.img out/stage0-boot-gz.img \
	out/stage0-boot-ramdisk.img out/stage0-boot.img
