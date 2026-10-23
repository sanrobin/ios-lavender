#!/usr/bin/env python3
"""
Extract the lavender DTB (qcom,msm-id = <0x13d 0x0>, qcom,board-id = <0x20008 0x0>)
from inputs/recovery_test.img or backup/boot.img without committing binary DTBs to git.
"""
import os
import sys
import struct

def find_lavender_dtb(image_path):
    with open(image_path, 'rb') as f:
        data = f.read()

    fdt_magic = b'\xd0\x0d\xfe\xed'
    pos = 0
    dtbs = []
    while True:
        idx = data.find(fdt_magic, pos)
        if idx == -1:
            break
        if idx + 40 <= len(data):
            totalsize, = struct.unpack('>I', data[idx+4:idx+8])
            if idx + totalsize <= len(data):
                dtb_blob = data[idx:idx+totalsize]
                # Check for lavender board identifiers
                # msm-id 0x13d (317 = SDM660), board-id 0x20008 (131080)
                msm_id = struct.pack('>2I', 0x13d, 0x0)
                board_id = struct.pack('>2I', 0x20008, 0x0)
                if msm_id in dtb_blob and board_id in dtb_blob:
                    return dtb_blob
        pos = idx + 4
    return None

def main():
    out_path = sys.argv[1] if len(sys.argv) > 1 else 'out/lavender.dtb'
    # Try inputs/recovery_test.img first, then backup/boot.img
    candidates = [
        r'inputs/recovery_test.img',
        r'inputs\recovery_test.img',
        r'backup/boot.img',
        r'backup\boot.img'
    ]
    
    blob = None
    source_used = None
    for cand in candidates:
        if os.path.exists(cand):
            blob = find_lavender_dtb(cand)
            if blob:
                source_used = cand
                break
                
    if not blob:
        sys.stderr.write("Error: Could not find lavender DTB with msm-id 0x13d / board-id 0x20008 in inputs/ or backup/\n")
        sys.exit(1)
        
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, 'wb') as f:
        f.write(blob)
    print(f"Extracted lavender DTB ({len(blob)} bytes) from {source_used} -> {out_path}")

if __name__ == '__main__':
    main()
