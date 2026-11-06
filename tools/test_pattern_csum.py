#!/usr/bin/env python3
"""
Host-side verification test for position-dependent ramdisk checksum formula.
Verifies that for each 4 KB block at byte offset O in a position-dependent ramdisk:
  word[i] = byte_offset = O + 4*i  (for i = 0..1023)
  sum_{i=0..1023} (O + 4*i) = 1024*O + 4*(1023*1024/2) = (O << 10) + 2095104
                            = (O << 10) + 0x1FF800

Tests first, middle, and last 4 KB blocks for 20 MB, 64 MB, and 160 MB ramdisks.
Checks both mathematical derivation and actual on-disk binary data when available.
"""
import os
import struct
import sys

def calc_formula_csum(offset):
    n = 1024
    sum_i = (n - 1) * n // 2  # 1023 * 512 = 523776
    return (n * offset + 4 * sum_i) & 0xFFFFFFFF

def test_pattern_block(offset):
    # Generate actual 1024 words
    words = [(offset + 4 * i) & 0xFFFFFFFF for i in range(1024)]
    actual_sum = sum(words) & 0xFFFFFFFF
    formula_sum = calc_formula_csum(offset)
    assert actual_sum == formula_sum, f"Mismatch at offset {hex(offset)}: actual {hex(actual_sum)} != formula {hex(formula_sum)}"
    return actual_sum, formula_sum

def test_file_block(filepath, offset):
    with open(filepath, "rb") as f:
        f.seek(offset)
        data = f.read(4096)
    assert len(data) == 4096, f"Short read at offset {hex(offset)}"
    words = struct.unpack("<1024I", data)
    disk_sum = sum(words) & 0xFFFFFFFF
    formula_sum = calc_formula_csum(offset)
    assert disk_sum == formula_sum, f"File {filepath} mismatch at {hex(offset)}: disk {hex(disk_sum)} != formula {hex(formula_sum)}"
    return disk_sum

def main():
    sizes_mb = [20, 64, 160]
    all_passed = True

    print("=== PATTERN RAMDISK CHECKSUM FORMULA VERIFICATION ===")
    print(f"Zero-offset formula test: calc_formula_csum(0) = {hex(calc_formula_csum(0))} (expected 0x1ff800 = 2095104)")
    assert calc_formula_csum(0) == 0x1FF800, "Base offset 0 formula failed!"
    print("PASS: Base offset 0 matches 0x1FF800\n")

    for sz in sizes_mb:
        size_bytes = sz * 1024 * 1024
        off_first = 0
        off_mid = (size_bytes // 2) & ~4095
        off_last = size_bytes - 4096

        print(f"--- Testing {sz} MB ({size_bytes} bytes) ---")
        for label, off in [("First 4KB ", off_first), ("Middle 4KB", off_mid), ("Last 4KB  ", off_last)]:
            actual, formula = test_pattern_block(off)
            print(f"  {label} (offset 0x{off:08x}): formula=0x{formula:08x}, actual=0x{actual:08x} [OK]")

        # Check binary file if present in shim/out/
        path = os.path.join("shim", "out", f"ramdisk_{sz}m.img")
        if os.path.exists(path):
            file_size = os.path.getsize(path)
            assert file_size == size_bytes, f"File size mismatch: {file_size} != {size_bytes}"
            for label, off in [("First 4KB ", off_first), ("Middle 4KB", off_mid), ("Last 4KB  ", off_last)]:
                disk_sum = test_file_block(path, off)
                print(f"  [DISK] {label} in {path}: disk_sum=0x{disk_sum:08x} [OK]")
        print()

    print("=== ALL PATTERN CHECKSUM TESTS PASSED ===")

if __name__ == "__main__":
    main()
