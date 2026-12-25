#!/usr/bin/env python3
"""The phone's screen and touch screen from the PC (kernel 0282), over the USB link.

  sweet-screen.py snap OUT.png                       the screen, a quarter of the size (270x585)
  sweet-screen.py swipe X0 Y0 X1 Y1 [MS [HOLD]]      one finger, in the 1125x2436 frame (default 200 ms, no hold)
  sweet-screen.py tap X Y

UDP 5142 as tools/sweet-file.py; the kernel answers the USB link only.
"""
import socket, struct, sys, zlib

PHONE = ('192.168.7.2', 5142)
W, H = 270, 585
LATE = ('ps', 'snap', 'snapread', 'swipe', 'path', 'sample')
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)


def cmd(text, timeout=3, tries=4):
    for _ in range(tries):
        s.settimeout(timeout)
        s.sendto(b'SCMD' + text.encode(), PHONE)
        try:
            while True:
                d, _ = s.recvfrom(2048)
                a = d[4:].decode(errors='replace')
                # a repeated question gets two answers: skip a late one to another command
                if d[:4] == b'SCMA' and not (a.split(':')[0] in LATE and a.split(':')[0] != text.split()[1]):
                    return a
        except socket.timeout:
            continue
    sys.exit('no answer to "%s"' % text)


def swipe(x0, y0, x1, y1, ms=200, hold=0):
    # sent once: a repeat would be a second swipe
    return cmd('gpu swipe %d %d %d %d %d %d' % (x0, y0, x1, y1, ms, hold), timeout=15, tries=1)


def snap(path):
    r = cmd('gpu snap')
    if not r.startswith('snap: %d x %d' % (W, H)):
        sys.exit(r)
    raw = bytearray()
    while len(raw) < W * H * 2:
        f = cmd('gpu snapread %d' % len(raw)).split()
        if f[0] != 'snapread:' or len(f) < 3:
            sys.exit('bad answer at %d' % len(raw))
        if int(f[1]) == len(raw):       # else a late answer to a repeated question
            raw += bytes.fromhex(f[2])
    rows = bytearray()
    for y in range(H):
        rows.append(0)
        for x in range(W):
            p, = struct.unpack_from('<H', raw, (y * W + x) * 2)
            r, g, b = p >> 11, p >> 5 & 63, p & 31
            rows += bytes((r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2))

    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    with open(path, 'wb') as o:
        o.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 2, 0, 0, 0)) +
                chunk(b'IDAT', zlib.compress(bytes(rows))) + chunk(b'IEND', b''))
    print(path)


a = sys.argv[1:]
if len(a) == 2 and a[0] == 'snap':
    snap(a[1])
elif 5 <= len(a) <= 7 and a[0] == 'swipe':
    print(swipe(*map(int, a[1:])))
elif len(a) == 3 and a[0] == 'tap':
    x, y = int(a[1]), int(a[2])
    print(swipe(x, y, x, y, 0, 60))
else:
    sys.exit(__doc__)
