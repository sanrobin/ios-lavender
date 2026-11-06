#!/bin/bash
set -euo pipefail

CROSS_COMPILE="${CROSS_COMPILE:-aarch64-linux-gnu-}"
READELF="${CROSS_COMPILE}readelf"
NM="${CROSS_COMPILE}nm"

echo "=== AUDIT 1: ABS64 RELOCATIONS (STAGE 1A) ==="
for f in shim/out/start_stage1a.o shim/out/stage1a.o shim/out/console.o shim/out/fdt.o; do
    echo -n "$f: "
    count=$($READELF -r "$f" | grep -c 'R_AARCH64_ABS64' || true)
    echo "$count ABS64 relocations"
done

echo ""
echo "=== AUDIT 1: ABS64 RELOCATIONS (STAGE 1B) ==="
for f in shim/out/start_stage1b.o shim/out/stage1b.o shim/out/console.o shim/out/fdt.o; do
    echo -n "$f: "
    count=$($READELF -r "$f" | grep -c 'R_AARCH64_ABS64' || true)
    echo "$count ABS64 relocations"
done

echo ""
echo "=== AUDIT 2: ATOMIC / EXCLUSIVE INSTRUCTIONS ==="
echo -n "Stage 1a atomics count: "
grep -E -i '\b(ldxr|stxr|ldaxr|stlxr|ldxp|stxp|ldaxp|stlxp|ldadd|ldclr|ldset|ldeor|ldsmax|ldsmin|ldumax|ldumin|swp|cas|stadd|stclr|stset|steor)\b' shim/out/stage1a.dis | wc -l || true
echo -n "Stage 1b atomics count: "
grep -E -i '\b(ldxr|stxr|ldaxr|stlxr|ldxp|stxp|ldaxp|stlxp|ldadd|ldclr|ldset|ldeor|ldsmax|ldsmin|ldumax|ldumin|swp|cas|stadd|stclr|stset|steor)\b' shim/out/stage1b.dis | wc -l || true

echo ""
echo "=== AUDIT 3: SEC_VECTORS 2KB ALIGNMENT ==="
s1a_sec=$($NM shim/out/stage1a.elf | awk '$3=="sec_vectors"{print $1}')
echo "Stage 1a sec_vectors: 0x$s1a_sec (modulo 2048: $((16#$s1a_sec % 2048)))"
s1b_sec=$($NM shim/out/stage1b.elf | awk '$3=="sec_vectors"{print $1}')
echo "Stage 1b sec_vectors: 0x$s1b_sec (modulo 2048: $((16#$s1b_sec % 2048)))"

echo ""
echo "=== AUDIT 4: IMAGE_SIZE VS _END ==="
s1a_end=$($NM shim/out/stage1a.elf | awk '$3=="_end"{print $1}')
s1a_hdr=$(od -j 16 -N 8 -t x8 -An shim/out/Image_1a | tr -d ' ')
echo "Stage 1a _end:              0x$s1a_end ($((16#$s1a_end)) bytes)"
echo "Stage 1a header image_size: 0x$s1a_hdr ($((16#$s1a_hdr)) bytes)"
s1b_end=$($NM shim/out/stage1b.elf | awk '$3=="_end"{print $1}')
s1b_hdr=$(od -j 16 -N 8 -t x8 -An shim/out/Image_1b | tr -d ' ')
echo "Stage 1b _end:              0x$s1b_end ($((16#$s1b_end)) bytes)"
echo "Stage 1b header image_size: 0x$s1b_hdr ($((16#$s1b_hdr)) bytes)"

echo ""
echo "=== AUDIT 5: TABLE POOL (PT_POOL) 16KB ALIGNMENT ==="
s1b_pool=$($NM shim/out/stage1b.elf | awk '$3=="pt_pool"{print $1}')
echo "Stage 1b pt_pool: 0x$s1b_pool (modulo 16384: $((16#$s1b_pool % 16384)))"

echo ""
echo "=== AUDIT 6: SYSREG WRITES & CACHE/TLB OPERATIONS (STAGE 1B) ==="
echo "All sysreg writes (msr) and cache/TLB maintenance operations in Stage 1b:"
grep -E '\b(msr|tlbi|ic|dc)\b' shim/out/stage1b.dis | awk '{$1=$1; print "  " $0}'

echo ""
echo "=== AUDIT 7: EXCEPTION GENERATION INSTRUCTIONS (STAGE 1B) ==="
s1b_smc=$(grep -E -w 'smc' shim/out/stage1b.dis | wc -l || true)
s1b_hvc=$(grep -E -w 'hvc' shim/out/stage1b.dis | wc -l || true)
s1b_svc=$(grep -E -w 'svc' shim/out/stage1b.dis | wc -l || true)
echo "Stage 1b SMC calls: $s1b_smc (expected: 1, psci_call smc only)"
echo "Stage 1b HVC calls: $s1b_hvc (expected: 0)"
echo "Stage 1b SVC calls: $s1b_svc (expected: 0)"


