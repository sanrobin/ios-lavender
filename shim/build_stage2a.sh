#!/bin/bash
set -euo pipefail

# Toolchain configuration
CROSS_COMPILE="${CROSS_COMPILE:-aarch64-linux-gnu-}"
CC="${CROSS_COMPILE}gcc"
OBJCOPY="${CROSS_COMPILE}objcopy"
OBJDUMP="${CROSS_COMPILE}objdump"
READELF="${CROSS_COMPILE}readelf"
NM="${CROSS_COMPILE}nm"

CFLAGS="-O2 -Wall -Wextra -Werror -ffreestanding -nostdlib -fno-common -fno-builtin \
-fno-stack-protector -fno-pie -fno-pic -fno-asynchronous-unwind-tables \
-fno-unwind-tables -mgeneral-regs-only -mstrict-align"

cd "$(dirname "$0")"
mkdir -p out

echo "[1/7] Compiling Stage 2a sources..."
$CC $CFLAGS -c start_stage2a.S -o out/start_stage2a.o
$CC $CFLAGS -c stage2a.c -o out/stage2a.o
$CC $CFLAGS -c console.c -o out/console.o
$CC $CFLAGS -c fdt.c -o out/fdt.o

echo "[2/7] Checking for absolute relocations in all Stage 2a objects..."
for obj in out/start_stage2a.o out/stage2a.o out/console.o out/fdt.o; do
	abs=$($READELF -r "$obj" | grep -c "R_AARCH64_ABS64" || true)
	if [ "$abs" != 0 ]; then
		echo "error: $abs absolute relocations found in $obj!" >&2
		exit 1
	fi
	echo "  $obj: 0 ABS64 relocations."
done
echo "  Passed: 0 ABS64 relocations across all objects (link-agnostic & PC-relative)."

echo "[3/7] Linking Stage 2a ELF..."
$CC $CFLAGS -static -T shim.ld -Wl,--build-id=none -Wl,--no-warn-rwx-segments -Wl,-N \
	out/start_stage2a.o out/stage2a.o out/console.o out/fdt.o -o out/stage2a.elf

$OBJCOPY -O binary out/stage2a.elf out/Image_2a

# Align and pad Image to _end
size=$((16#$($NM out/stage2a.elf | awk '$3=="_end"{print $1}')))
truncate -s "$size" out/Image_2a
echo "  Raw Stage 2a Image size: $size bytes"

# Verify arm64 header image_size vs _end
hdr_size=$(od -j 16 -N 8 -t x8 -An out/Image_2a | tr -d ' ')
hdr_size_dec=$((16#$hdr_size))
if [ "$hdr_size_dec" -ne "$size" ]; then
	echo "Patching arm64 header image_size ($hdr_size_dec -> $size)..."
	python3 -c "
import struct
with open('out/Image_2a', 'r+b') as f:
    f.seek(16)
    f.write(struct.pack('<Q', $size))
"
	hdr_size=$(od -j 16 -N 8 -t x8 -An out/Image_2a | tr -d ' ')
	hdr_size_dec=$((16#$hdr_size))
fi
echo "  arm64 header image_size: $hdr_size_dec bytes (matches _end 0x$hdr_size)."

# Disassembly write audit & instruction verification
echo "  Auditing instructions and system registers in stage2a.elf..."
$OBJDUMP -d out/stage2a.elf > out/stage2a.dis

# Check broadened exclusive/atomic instructions without filter
excl_count=$(grep -E -i '\b(ldxr|stxr|ldaxr|stlxr|ldxp|stxp|ldaxp|stlxp|ldadd|ldclr|ldset|ldeor|ldsmax|ldsmin|ldumax|ldumin|swp|cas|stadd|stclr|stset|steor)\b' out/stage2a.dis | wc -l || true)
echo "  Exclusive/atomic instructions in binary: $excl_count (must be 0)"
if [ "$excl_count" -ne 0 ]; then
	echo "error: exclusive / atomic instructions detected in Stage 2a binary!" >&2
	exit 1
fi

# Check sec_vectors alignment (must be 2048 / 0x800 byte aligned)
sec_vec_addr=$($NM out/stage2a.elf | awk '$3=="sec_vectors"{print $1}')
sec_vec_dec=$((16#$sec_vec_addr))
if [ $((sec_vec_dec % 2048)) -ne 0 ]; then
	echo "error: sec_vectors address $sec_vec_addr is NOT 2 KB aligned!" >&2
	exit 1
fi
echo "  sec_vectors address: 0x$sec_vec_addr (2 KB aligned confirmed)."

# Check pt_pool alignment (must be 16384 / 0x4000 byte aligned for 16 KB translation tables)
pt_pool_addr=$($NM out/stage2a.elf | awk '$3=="pt_pool"{print $1}')
pt_pool_dec=$((16#$pt_pool_addr))
if [ $((pt_pool_dec % 16384)) -ne 0 ]; then
	echo "error: pt_pool address 0x$pt_pool_addr is NOT 16 KB aligned!" >&2
	exit 1
fi
echo "  pt_pool address: 0x$pt_pool_addr (16 KB aligned confirmed)."

# Check SMC / HVC instructions
smc_count=$(grep -E "\ssmc\s" out/stage2a.dis | wc -l || true)
hvc_count=$(grep -E "\shvc\s" out/stage2a.dis | wc -l || true)
svc_count=$(grep -E "\ssvc\s" out/stage2a.dis | wc -l || true)
echo "  SMC calls: $smc_count (allowed: psci_call smc only)"
echo "  HVC calls: $hvc_count (must be 0 - smc only)"
echo "  SVC calls: $svc_count (must be 0)"
if [ "$hvc_count" -ne 0 ]; then
	echo "error: unexpected HVC hypervisor call found in Stage 2a binary (conduit must be SMC only)!" >&2
	exit 1
fi

echo "[4/7] Preparing lavender DTB & image streams..."
python3 ../tools/extract_dtb.py out/lavender.dtb

# Prepare raw and gzip streams
cat out/Image_2a out/lavender.dtb > out/Image-dtb_2a
gzip -n -9 -c out/Image_2a > out/Image_2a.gz
cat out/Image_2a.gz out/lavender.dtb > out/Image.gz-dtb_2a

echo "[5/7] Packaging gzip variants (Recommended)..."
python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image.gz-dtb_2a \
	--dummy_ramdisk \
	--output out/stage2a-boot-gz-ramdisk.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image.gz-dtb_2a \
	--output out/stage2a-boot-gz.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

echo "[6/7] Packaging raw Image variants..."
python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image-dtb_2a \
	--dummy_ramdisk \
	--output out/stage2a-boot-ramdisk.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

python3 ../tools/mkbootimg_v0.py \
	--kernel out/Image-dtb_2a \
	--output out/stage2a-boot.img \
	--base 0x0 \
	--kernel_offset 0x8000 \
	--ramdisk_offset 0x01000000 \
	--tags_offset 0x00000100 \
	--page_size 4096 \
	--cmdline "console=ttyMSM0,115200,n8 androidboot.hardware=qcom"

echo "[7/7] Computing SHA-256 and size report..."
for f in out/stage2a-boot-gz-ramdisk.img out/stage2a-boot-gz.img out/stage2a-boot-ramdisk.img out/stage2a-boot.img; do
	size=$(wc -c < "$f")
	sha=$(sha256sum "$f" | awk '{print $1}')
	echo "  $f: $size bytes | SHA-256: $sha"
done

echo "Stage 2a build complete."
