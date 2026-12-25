#!/usr/bin/env python3
"""Files on the phone's iOS card while iOS runs (kernel 0270), over the USB link.

  sweet-file.py get PATH LOCAL          copy a file from the phone
  sweet-file.py put LOCAL PATH [MODE]   copy a file to the phone (MODE octal, default 644)

The kernel allows only /private/var/sweet-* and /System/Library/xpc/launchd.plist
(the latter only once /private/var/sweet-launchd.plist.orig exists).
Protocol: UDP 5142 as tools/sweet-gpu.py: region 6 fills the kernel's file
buffer, "gpu fsave MODE LEN PATH" writes it, "gpu fread OFF PATH" answers hex.
"""
import socket, struct, sys

PHONE = ('192.168.7.2', 5142)
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)


def cmd(text, timeout=10, tries=5):
    for _ in range(tries):
        s.settimeout(timeout)
        s.sendto(b'SCMD' + text.encode(), PHONE)
        try:
            while True:
                d, _ = s.recvfrom(2048)
                if d[:4] == b'SCMA':
                    return d[4:].decode(errors='replace')
        except socket.timeout:
            continue
    sys.exit('no answer to "%s"' % text)


def put_region(region, data):
    o = 0
    while o < len(data):
        chunk = data[o:o + 1024]
        pkt = b'SFW1' + struct.pack('<3I', region, o, len(chunk)) + chunk
        for _ in range(10):
            s.settimeout(2)
            s.sendto(pkt, PHONE)
            try:
                d, _ = s.recvfrom(2048)
            except socket.timeout:
                continue
            if d[:4] == b'SFWA':
                rg, ro, st = struct.unpack('<3I', d[4:16])
                if rg == region and ro == o:
                    if st:
                        sys.exit('write offset 0x%x: error %d' % (o, st))
                    break
        else:
            sys.exit('no answer at offset 0x%x' % o)
        o += len(chunk)


def get(path, limit=None):
    out, off, size = bytearray(), 0, None
    while size is None or off < (size if limit is None else min(size, limit)):
        r = cmd('gpu fread %d %s' % (off, path))
        f = r.split()
        if f[0] != 'fread:' or f[1] != 'error' or f[2] != '0':
            sys.exit('%s: %s' % (path, r))
        size, n = int(f[4]), int(f[8])
        data = bytes.fromhex(f[9]) if n else b''
        if n == 0 and off < size:
            sys.exit('%s: short read at %d' % (path, off))
        out += data
        off += n
        if size and (off * 10 // size) != ((off - n) * 10 // size):
            print('  %d / %d' % (off, size), file=sys.stderr)
    return bytes(out)


def main():
    if len(sys.argv) >= 4 and sys.argv[1] == 'get':
        data = get(sys.argv[2])
        open(sys.argv[3], 'wb').write(data)
        print('%s: %d bytes' % (sys.argv[2], len(data)))
    elif len(sys.argv) >= 4 and sys.argv[1] == 'put':
        data = open(sys.argv[2], 'rb').read()
        mode = sys.argv[4] if len(sys.argv) > 4 else '644'
        put_region(6, data)
        r = cmd('gpu fsave %s %d %s' % (mode, len(data), sys.argv[3]), timeout=30)
        print(r)
        if 'error 0 resid 0' not in r:
            sys.exit(1)
        # fsave does not truncate: over a larger file the old tail stays, so compare what was written
        back = get(sys.argv[3], len(data))
        if back[:len(data)] != data:
            sys.exit('%s: read back differs' % sys.argv[3])
        print('%s: %d bytes written and read back' % (sys.argv[3], len(data)))
    else:
        sys.exit(__doc__)


main()
