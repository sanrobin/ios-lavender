#!/usr/bin/env python3
"""
Extract the lavender DTB (qcom,msm-id = <0x13d 0x0>, qcom,board-id = <0x20008 0x0>)
from inputs/recovery_test.img or backup/boot.img without committing binary DTBs to git.
"""
import os
import sys
import struct
import argparse

def find_all_dtbs(image_path):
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
                dtbs.append((idx, totalsize, data[idx:idx+totalsize]))
        pos = idx + 4
    return dtbs

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

def resolve_path(rel_path):
    if os.path.exists(rel_path):
        return rel_path
    cand = os.path.join(REPO_ROOT, rel_path)
    if os.path.exists(cand):
        return cand
    return rel_path

def get_dtb_from_recovery(path="inputs/recovery_test.img"):
    path = resolve_path(path)
    if not os.path.exists(path):
        return None
    dtbs = find_all_dtbs(path)
    if not dtbs:
        return None
    # Recovery image contains a single DTB
    return dtbs[0][2]

def get_dtb_from_stock(path="backup/boot.img"):
    path = resolve_path(path)
    if not os.path.exists(path):
        return None
    dtbs = find_all_dtbs(path)
    # Search specifically for DTB with msm-id 0x13d, board-id 0x20008 and model ending in F7A
    msm_id = struct.pack('>2I', 0x13d, 0x0)
    board_id = struct.pack('>2I', 0x20008, 0x0)
    # Prefer index 17 (DTB #18) which is the full F7A board DTB
    if len(dtbs) > 17:
        blob = dtbs[17][2]
        if msm_id in blob and board_id in blob:
            return blob
    for idx, sz, blob in dtbs:
        if msm_id in blob and board_id in blob:
            return blob
    return None

def main():
    parser = argparse.ArgumentParser(description="Extract lavender DTB")
    parser.add_argument("output", nargs="?", default="out/lavender.dtb", help="Output DTB file")
    parser.add_argument("--source", choices=["recovery", "stock", "auto"], default="auto",
                        help="DTB source: recovery (inputs/recovery_test.img) or stock (backup/boot.img DTB #18)")
    args = parser.parse_args()

    blob = None
    source_name = None

    if args.source == "recovery":
        blob = get_dtb_from_recovery()
        source_name = "inputs/recovery_test.img (single DTB, 514,758 bytes)"
    elif args.source == "stock":
        blob = get_dtb_from_stock()
        source_name = "backup/boot.img (DTB #18, 614,667 bytes)"
    else: # auto: prefer recovery if present, fallback to stock
        blob = get_dtb_from_recovery()
        if blob:
            source_name = "inputs/recovery_test.img (single DTB, 514,758 bytes)"
        else:
            blob = get_dtb_from_stock()
            source_name = "backup/boot.img (DTB #18, 614,667 bytes)"

    if not blob:
        sys.stderr.write("Error: Could not find lavender DTB in recovery or stock images!\n")
        sys.exit(1)

    os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
    with open(args.output, "wb") as f:
        f.write(blob)
    print(f"Extracted lavender DTB ({len(blob)} bytes) from {source_name} -> {args.output}")

if __name__ == '__main__':
    main()
