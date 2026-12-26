#!/usr/bin/env python3
"""sign-ent.py MACHO KEY...: replaces a thin arm64 Mach-O's ad-hoc signature by one with entitlements:
KEY (true) or KEY=a,b (a list of strings).

XML in slot 5 (what the kernel's sweet_amfi reads) and DER in slot 7."""
import hashlib
import plistlib
import struct
import sys

p, keys = sys.argv[1], sys.argv[2:]
b = bytearray(open(p, 'rb').read())
assert struct.unpack_from('<I', b)[0] == 0xfeedfacf
ncmds, o, text, link, sig = struct.unpack_from('<I', b, 16)[0], 32, None, None, None
for _ in range(ncmds):
    c, n = struct.unpack_from('<II', b, o)
    if c == 0x19:
        name = bytes(b[o + 8:o + 24]).rstrip(b'\0')
        if name == b'__TEXT':
            text = struct.unpack_from('<Q', b, o + 48)[0]
        if name == b'__LINKEDIT':
            link = o
    if c == 0x1d:
        sig = o
    o += n
so = struct.unpack_from('<I', b, sig + 8)[0]


def der(t, v):
    n = len(v)
    return bytes([t]) + (bytes([n]) if n < 128 else bytes([0x82]) + struct.pack('>H', n)) + v


vals = {k.split("=")[0]: k.split("=")[1].split(",") if "=" in k else True for k in keys}
xml = plistlib.dumps(vals)
d = der(0xb0, b''.join(der(0x30, der(0x0c, k.encode()) + (der(1, b'\xff') if v is True else
                                                       der(0x30, b''.join(der(0x0c, x.encode()) for x in v))))
                     for k, v in sorted(vals.items())))
ents = [(5, struct.pack('>II', 0xfade7171, 8 + len(xml)) + xml),
        (7, struct.pack('>II', 0xfade7172, 8 + len(der(0x70, der(2, b'\1') + d))) + der(0x70, der(2, b'\1') + d))]
req = struct.pack('>III', 0xfade0c01, 12, 0)
ident = b'org.sweet.gputest\0'
pages = (so + 4095) // 4096
hashes = 88 + len(ident) + 7 * 32
size = hashes + pages * 32
blobs = [(2, req)] + ents
total = 12 + 8 * (1 + len(blobs)) + size + sum(len(x) for _, x in blobs)
room = (total + 4096 + 15) & ~15
struct.pack_into('<I', b, sig + 12, room)
lo = struct.unpack_from('<Q', b, link + 40)[0]
struct.pack_into('<Q', b, link + 48, so + room - lo)
struct.pack_into('<Q', b, link + 32, (so + room - lo + 16383) & ~16383)
del b[so:]
slot = {k: hashlib.sha256(x).digest() for k, x in blobs}
cd = struct.pack('>IIIIIIIIIBBBBIIIIQQQQ', 0xfade0c02, size, 0x20400, 2, hashes, 88, 7, pages, so, 32, 2, 0, 12, 0,
                 0, 0, 0, 0, 0, text, 1) + ident
cd += b''.join(slot.get(i, bytes(32)) for i in range(7, 0, -1))
cd += b''.join(hashlib.sha256(b[i:min(i + 4096, so)]).digest() for i in range(0, so, 4096))
assert len(cd) == size
out, at, idx = b'', 12 + 8 * (1 + len(blobs)), b''
for t, x in [(0, cd)] + blobs:
    idx += struct.pack('>II', t, at + len(out))
    out += x
s = struct.pack('>III', 0xfade0cc0, total, 1 + len(blobs)) + idx + out
open(p, 'wb').write(bytes(b) + s + bytes(room - len(s)))
