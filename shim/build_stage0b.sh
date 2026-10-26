#!/bin/bash
# Build Stage 0b diagnostic boot shim for Xiaomi Redmi Note 7 (lavender).
# Tests boot core registers, FDT/PSCI probe, and wakes Gold core via CPU_ON_64.
# Outputs:
#   out/stage0b-boot-gz-ramdisk.img (Recommended)
#   out/stage0b-boot-gz.img
#   out/stage0b-boot-ramdisk.img
#   out/stage0b-boot.img
set -euo pipefail
cd "$(dirname "$0")"

CC=${CROSS_COMPILE:-aarch64-linux-gnu-}gcc
OBJCOPY=${CROSS_COMPILE:-aarch64-linux-gnu-}objcopy
READELF=${CROSS_COMPILE:-aarch64-linux-gnu-}readelf
NM=${CROSS_COMPILE:-aarch64-linux-gnu-}nm
OBJDUMP=${CROSS_COMPILE:-aarch64-linux-gnu-}objdump

CFLAGS="-O2 -ffreestanding -nostdlib -fno-pic -mgeneral-regs-only -mstrict-align -fno-stack-protector -Wall -Wextra"
mkdir -p out

echo "[1/7] Compiling Stage 0b sources..."
$CC $CFLAGS -c start_stage0b.S -o out/start_stage0b.o
$CC $CFLAGS -c stage0b.c -o out/stage0b.o
$CC $CFLAGS -c console.c -o out/console.o
$CC $CFLAGS -c fdt.c -o out/fdt.o

echo "[2/7] Checking for absolute relocations in all Stage 0b objects..."
for obj in out/start_stage0b.o out/stage0b.o out/console.o out/fdt.o; do
	abs=$($READELF -r "$obj" | grep -c ABS64 || true)
	if [ "$abs" != 0 ]; then
		echo "error: $abs absolute relocations found in $obj!" >&2
		exit 1
	fi
	echo "  $obj: 0 ABS64 relocations."
done
echo "  Passed: 0 ABS64 relocations across all objects (link-agnostic & PC-relative)."

echo "[3/7] Linking Stage 0b ELF..."
$CC $CFLAGS -static -T shim.ld -Wl,--build-id=none -Wl,--no-warn-rwx-segments -Wl,-N \
	out/start_stage0b.o out/stage0b.o out/console.o out/fdt.o -o out/stage0b.elf

$OBJCOPY -O binary out/stage0b.elf out/Image_0b

# Align and pad Image to _end
size=$((16#$($NM out/stage0b.elf | awk '$3=="_end"{print $1}')))
truncate -s "$size" out/Image_0b
echo "  Raw Stage 0b Image size: $size bytes"

# Disassembly write audit & instruction verification
echo "  Auditing instructions and system registers in stage0b.elf..."
$OBJDUMP -d out/stage0b.elf > out/stage0b.dis

# Check broadened exclusive/atomic instructions without filter
excl_count=$(grep -E "ldxr|stxr|ldaxr|stlxr|ldxp|stxp|ldaxp|stlxp|ldadd|ldclr|ldset|ldeor|ldsmax|ldsmin|ldumax|ldumin|swp|cas|stadd|stclr|stset|steor" out/stage0b.dis | wc -l || true)
echo "  Exclusive/atomic instructions in binary: $excl_count (must be 0)"
if [ "$excl_count" -ne 0 ]; then
	echo "error: exclusive / atomic instructions detected in Stage 0b binary!" >&2
	exit 1
fi

# Check sec_vectors alignment (must be 2048 / 0x800 byte aligned)
sec_vec_addr=$($NM out/stage0b.elf | awk '$3=="sec_vectors"{print $1}')
sec_vec_dec=$((16#$sec_vec_addr))
if [ $((sec_vec_dec % 2048)) -ne 0 ]; then
	echo "error: sec_vectors address $sec_vec_addr is NOT 2 KB aligned!" >&2
	exit 1
fi
echo "  sec_vectors address: 0x$sec_vec_addr (2 KB aligned confirmed)."

# Check SMC / HVC instructions
smc_count=$(grep -E "\ssmc\s" out/stage0b.dis | wc -l || true)
hvc_count=$(grep -E "\shvc\s" out/stage0b.dis | wc -l || true)
svc_count=$(grep -E "\ssvc\s" out/stage0b.dis | wc -l || true)
echo "  SMC calls: $smc_count (allowed: psci_call smc only)"
echo "  HVC calls: $hvc_count (must be 0 - smc only)"
echo "  SVC calls: $svc_count (must be 0)"
if [ "$hvc_count" -ne 0 ]; then
	echo "error: unexpected HVC hypervisor call found in Stage 0b binary (conduit must be SMC only)!" >&2
	exit 1
fi
if [ "$svc_count" -ne 0 ]; then
	echo "error: unexpected SVC supervisor call found in binary!" >&2
	exit 1
fi

echo "[4/7] Preparing lavender DTB & image streams..."
python3 ../tools/extract_dtb.py out/lavender.dtb

# Prepare raw and gzip streams
cat out/Image_0b out/lavender.dtb > out/Image-dtb_0b
gzip -n -9 -c out/Image_0b > out/Image_0b.gz
cat out/Image_0b.gz out/lavender.dtb > out/Image.gz-dtb_0b

echo "[5/7] Packaging gzip variants (Recommended)..."
# Variant 1: Gzip + Dummy Ramdisk
python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image.gz-dtb_0b \
	--dummy_ramdisk \
	--output out/stage0b-boot-gz-ramdisk.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

# Variant 2: Gzip + No Ramdisk
python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image.gz-dtb_0b \
	--output out/stage0b-boot-gz.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

echo "[6/7] Packaging raw Image variants..."
# Variant 3: Raw Image + Dummy Ramdisk
python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image-dtb_0b \
	--dummy_ramdisk \
	--output out/stage0b-boot-ramdisk.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

# Variant 4: Raw Image + No Ramdisk
python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image-dtb_0b \
	--output out/stage0b-boot.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

echo "[7/7] Computing SHA-256 and size report..."
for img in out/stage0b-boot-gz-ramdisk.img out/stage0b-boot-gz.img out/stage0b-boot-ramdisk.img out/stage0b-boot.img; do
	size=$(wc -c < "$img")
	sha=$(sha256sum "$img" | cut -d' ' -f1)
	echo "  $img: $size bytes | SHA-256: $sha"
done
echo "Stage 0b build complete."
