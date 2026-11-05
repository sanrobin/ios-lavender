#!/bin/bash
# Build Stage 0c diagnostic boot shim for Xiaomi Redmi Note 7 (lavender).
# Tests 20MB large ramdisk ingestion and performs read-only scan for "ANDROID!" magic.
# Outputs:
#   out/stage0c-boot-gz-ramdisk.img (Recommended)
#   out/stage0c-boot-gz.img
#   out/stage0c-boot-ramdisk.img
#   out/stage0c-boot.img
set -euo pipefail
cd "$(dirname "$0")"

CC=${CROSS_COMPILE:-aarch64-linux-gnu-}gcc
OBJCOPY=${CROSS_COMPILE:-aarch64-linux-gnu-}objcopy
READELF=${CROSS_COMPILE:-aarch64-linux-gnu-}readelf
NM=${CROSS_COMPILE:-aarch64-linux-gnu-}nm
OBJDUMP=${CROSS_COMPILE:-aarch64-linux-gnu-}objdump

CFLAGS="-O2 -ffreestanding -nostdlib -fno-pic -mgeneral-regs-only -mstrict-align -fno-stack-protector -Wall -Wextra"
mkdir -p out

echo "[1/7] Compiling Stage 0c sources..."
$CC $CFLAGS -c start_stage0c.S -o out/start_stage0c.o
$CC $CFLAGS -c stage0c.c -o out/stage0c.o
$CC $CFLAGS -c console.c -o out/console.o
$CC $CFLAGS -c fdt.c -o out/fdt.o

echo "[2/7] Checking for absolute relocations in all Stage 0c objects..."
for obj in out/start_stage0c.o out/stage0c.o out/console.o out/fdt.o; do
	abs=$($READELF -r "$obj" | grep -c ABS64 || true)
	if [ "$abs" != 0 ]; then
		echo "error: $abs absolute relocations found in $obj!" >&2
		exit 1
	fi
	echo "  $obj: 0 ABS64 relocations."
done
echo "  Passed: 0 ABS64 relocations across all objects (link-agnostic & PC-relative)."

echo "[3/7] Linking Stage 0c ELF..."
$CC $CFLAGS -static -T shim.ld -Wl,--build-id=none -Wl,--no-warn-rwx-segments -Wl,-N \
	out/start_stage0c.o out/stage0c.o out/console.o out/fdt.o -o out/stage0c.elf

$OBJCOPY -O binary out/stage0c.elf out/Image_0c

# Align and pad Image to _end
size=$((16#$($NM out/stage0c.elf | awk '$3=="_end"{print $1}')))
truncate -s "$size" out/Image_0c
echo "  Raw Stage 0c Image size: $size bytes"

# Disassembly write audit & instruction verification
echo "  Auditing instructions in stage0c.elf..."
$OBJDUMP -d out/stage0c.elf > out/stage0c.dis

# Check broadened exclusive/atomic instructions without filter
excl_count=$(grep -E "ldxr|stxr|ldaxr|stlxr|ldxp|stxp|ldaxp|stlxp|ldadd|ldclr|ldset|ldeor|ldsmax|ldsmin|ldumax|ldumin|swp|cas|stadd|stclr|stset|steor" out/stage0c.dis | wc -l || true)
echo "  Exclusive/atomic instructions in binary: $excl_count (must be 0)"
if [ "$excl_count" -ne 0 ]; then
	echo "error: exclusive / atomic instructions detected in Stage 0c binary!" >&2
	exit 1
fi

# Check SMC / HVC / SVC instructions (Stage 0c does not use any SMC/HVC/SVC)
smc_count=$(grep -E "\ssmc\s" out/stage0c.dis | wc -l || true)
hvc_count=$(grep -E "\shvc\s" out/stage0c.dis | wc -l || true)
svc_count=$(grep -E "\ssvc\s" out/stage0c.dis | wc -l || true)
echo "  SMC calls: $smc_count (must be 0)"
echo "  HVC calls: $hvc_count (must be 0)"
echo "  SVC calls: $svc_count (must be 0)"
if [ "$smc_count" -ne 0 ] || [ "$hvc_count" -ne 0 ] || [ "$svc_count" -ne 0 ]; then
	echo "error: unexpected SMC/HVC/SVC calls found in Stage 0c binary!" >&2
	exit 1
fi

echo "[4/7] Generating position-dependent pattern ramdisks (20 MB, 64 MB, 160 MB)..."
python3 ../tools/gen_pattern_ramdisk.py --size-mb 20 -o out/ramdisk_20m.img
python3 ../tools/gen_pattern_ramdisk.py --size-mb 64 -o out/ramdisk_64m.img
python3 ../tools/gen_pattern_ramdisk.py --size-mb 160 -o out/ramdisk_160m.img

echo "[5/7] Preparing lavender DTB & image streams..."
python3 ../tools/extract_dtb.py out/lavender.dtb

# Prepare raw and gzip streams
cat out/Image_0c out/lavender.dtb > out/Image-dtb_0c
gzip -n -9 -c out/Image_0c > out/Image_0c.gz
cat out/Image_0c.gz out/lavender.dtb > out/Image.gz-dtb_0c

echo "[6/7] Packaging boot image variants..."
# Variant 1a: Gzip + 20MB Pattern Ramdisk (Baseline)
python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image.gz-dtb_0c \
	--ramdisk out/ramdisk_20m.img \
	--output out/stage0c-boot-gz-20m.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

cp out/stage0c-boot-gz-20m.img out/stage0c-boot-gz-ramdisk.img

# Variant 1b: Gzip + 64MB Pattern Ramdisk (Upper Bound Test 1)
python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image.gz-dtb_0c \
	--ramdisk out/ramdisk_64m.img \
	--output out/stage0c-boot-gz-64m.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

# Variant 1c: Gzip + 160MB Pattern Ramdisk (Upper Bound Test 2)
python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image.gz-dtb_0c \
	--ramdisk out/ramdisk_160m.img \
	--output out/stage0c-boot-gz-160m.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

# Variant 2: Gzip + No Ramdisk
python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image.gz-dtb_0c \
	--output out/stage0c-boot-gz.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

# Variant 3: Raw Image + 20MB Ramdisk
python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image-dtb_0c \
	--ramdisk out/ramdisk_20m.img \
	--output out/stage0c-boot-ramdisk.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

# Variant 4: Raw Image + No Ramdisk
python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image-dtb_0c \
	--output out/stage0c-boot.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

echo "[7/7] Computing SHA-256 and size report..."
for img in out/stage0c-boot-gz-20m.img out/stage0c-boot-gz-64m.img out/stage0c-boot-gz-160m.img out/stage0c-boot-gz.img out/stage0c-boot-ramdisk.img out/stage0c-boot.img; do
	size=$(wc -c < "$img")
	sha=$(sha256sum "$img" | cut -d' ' -f1)
	echo "  $img: $size bytes | SHA-256: $sha"
done
echo "Stage 0c build complete."
