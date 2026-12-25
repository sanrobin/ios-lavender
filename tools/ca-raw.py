#!/usr/bin/env python3
"""ca-raw.py RAW OUT.png: tools/ios/catest.c's pictures, one column a case: GPU above, CPU below."""
import sys
from PIL import Image

W = 128
b = open(sys.argv[1], 'rb').read()
n = len(b) // (W * W * 8)
o = Image.new('RGB', (n * (W + 4), 2 * (W + 4)), (255, 0, 255))
for i in range(n):
    for j in range(2):
        p = b[(2 * i + j) * W * W * 4:][:W * W * 4]
        o.paste(Image.frombytes('RGBA', (W, W), p, 'raw', 'BGRA').convert('RGB'), (i * (W + 4), j * (W + 4)))
o.save(sys.argv[2])
