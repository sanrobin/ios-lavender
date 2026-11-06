#!/usr/bin/env python3
"""
Generate a ramdisk filled with a position-dependent test pattern:
word[i] = byte_offset_i = i * 4 (little-endian 32-bit integer).
Allows testing memory integrity across bootloader ingestion without
any ambiguity from repeating block patterns.
"""
import argparse
import struct

def generate_pattern_ramdisk(output_path, size_bytes):
    # Process in 1 MB chunks (262,144 uint32s)
    chunk_words = 262144
    
    with open(output_path, "wb") as f:
        offset = 0
        while offset < size_bytes:
            remaining = size_bytes - offset
            words = min(chunk_words, remaining // 4)
            data = struct.pack(f"<{words}I", *[offset + 4 * k for k in range(words)])
            f.write(data)
            offset += words * 4
            
    print(f"Generated {size_bytes} bytes ({size_bytes // (1024*1024)} MB) pattern ramdisk at {output_path}")

def main():
    parser = argparse.ArgumentParser(description="Generate position-dependent pattern ramdisk")
    parser.add_argument("--size-mb", type=int, required=True, help="Size in megabytes")
    parser.add_argument("--output", "-o", required=True, help="Output file path")
    args = parser.parse_args()
    
    size_bytes = args.size_mb * 1024 * 1024
    generate_pattern_ramdisk(args.output, size_bytes)

if __name__ == "__main__":
    main()

