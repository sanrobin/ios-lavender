#!/usr/bin/env python3
"""
Lightweight Android Boot Image v0 generator.
Mirrors the exact header structure and layout of inputs/recovery_test.img.
Supports building both ramdisk-less and dummy-ramdisk image variants.
"""
import argparse
import os
import struct
import hashlib
import gzip

def page_align(size, page):
    return (size + page - 1) & ~(page - 1)

def create_dummy_cpio_gz():
    """Build a minimal empty newc cpio archive containing only TRAILER!!!."""
    # newc header format: 110 bytes
    # magic 070701, all fields 0, namesize 11 (len("TRAILER!!!\0")), filesize 0
    header = b"070701" + b"0" * 8 * 11 + b"0000000b" + b"00000000" + b"TRAILER!!!\x00"
    # Pad to 4 bytes
    pad_len = (4 - (len(header) % 4)) % 4
    cpio = header + b"\x00" * pad_len
    return gzip.compress(cpio)

def build_boot_img(kernel_path, ramdisk_path, out_path,
                   base=0x0, kernel_offset=0x8000, ramdisk_offset=0x01000000,
                   second_offset=0x00f00000, tags_offset=0x00000100,
                   page_size=4096, cmdline="", dummy_ramdisk=False):
    with open(kernel_path, 'rb') as f:
        kernel_data = f.read()

    ramdisk_data = b""
    if dummy_ramdisk:
        ramdisk_data = create_dummy_cpio_gz()
    elif ramdisk_path and os.path.exists(ramdisk_path):
        with open(ramdisk_path, 'rb') as f:
            ramdisk_data = f.read()

    k_size = len(kernel_data)
    r_size = len(ramdisk_data)
    s_size = 0

    k_addr = base + kernel_offset
    r_addr = base + ramdisk_offset
    s_addr = base + second_offset
    t_addr = base + tags_offset

    header_version = 0
    os_version = 0x2004063c

    # Build SHA hash of (kernel + ramdisk)
    sha = hashlib.sha1()
    sha.update(kernel_data)
    sha.update(ramdisk_data)
    id_bytes = sha.digest() + b'\x00' * (32 - len(sha.digest()))

    cmdline_bytes = cmdline.encode('latin1')[:511] + b'\x00' * (512 - len(cmdline.encode('latin1')[:511]))
    extra_cmdline = b'\x00' * 1024
    name_bytes = b'\x00' * 16

    header = struct.pack(
        '<8s10I16s512s32s1024s',
        b'ANDROID!',
        k_size, k_addr,
        r_size, r_addr,
        s_size, s_addr,
        t_addr, page_size,
        header_version, os_version,
        name_bytes,
        cmdline_bytes,
        id_bytes,
        extra_cmdline
    )

    pad_hdr = b'\x00' * (page_align(len(header), page_size) - len(header))
    pad_k = b'\x00' * (page_align(k_size, page_size) - k_size)
    pad_r = b'\x00' * (page_align(r_size, page_size) - r_size)

    with open(out_path, 'wb') as f:
        f.write(header + pad_hdr)
        f.write(kernel_data + pad_k)
        if r_size > 0:
            f.write(ramdisk_data + pad_r)

    print(f"Created Android Boot Image v0 -> {out_path}")
    print(f"  Kernel: {k_size} bytes at 0x{k_addr:08x}")
    print(f"  Ramdisk: {r_size} bytes at 0x{r_addr:08x} (dummy={dummy_ramdisk})")
    print(f"  Tags: 0x{t_addr:08x}, Page Size: {page_size}")

def main():
    parser = argparse.ArgumentParser(description="Create Android Boot Image v0")
    parser.add_argument("--kernel", required=True, help="Path to kernel image (Image or Image-dtb)")
    parser.add_argument("--ramdisk", help="Path to ramdisk image (optional)")
    parser.add_argument("--dummy_ramdisk", action="store_true", help="Generate and include dummy empty cpio ramdisk")
    parser.add_argument("--output", "-o", required=True, help="Output boot.img path")
    parser.add_argument("--base", type=lambda x: int(x, 0), default=0x0, help="Base address")
    parser.add_argument("--kernel_offset", type=lambda x: int(x, 0), default=0x8000, help="Kernel offset")
    parser.add_argument("--ramdisk_offset", type=lambda x: int(x, 0), default=0x01000000, help="Ramdisk offset")
    parser.add_argument("--tags_offset", type=lambda x: int(x, 0), default=0x00000100, help="Tags offset")
    parser.add_argument("--page_size", type=int, default=4096, help="Page size")
    parser.add_argument("--cmdline", default="console=ttyMSM0,115200,n8 androidboot.hardware=qcom", help="Command line")

    args = parser.parse_args()
    build_boot_img(
        args.kernel, args.ramdisk, args.output,
        base=args.base, kernel_offset=args.kernel_offset,
        ramdisk_offset=args.ramdisk_offset, tags_offset=args.tags_offset,
        page_size=args.page_size, cmdline=args.cmdline,
        dummy_ramdisk=args.dummy_ramdisk
    )

if __name__ == '__main__':
    main()
