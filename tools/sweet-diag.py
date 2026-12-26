#!/usr/bin/env python3
"""Fetch and print the lavender ADSP's debug messages (kernel 0314).

    python tools/sweet-diag.py OUT.bin          # from the phone, 192.168.7.2:5142
    python tools/sweet-diag.py --read OUT.bin   # print a saved file again

Records are {u32 ms, u16 length, u16 port, bytes}; ports 64 control, 66 data,
68 DCI. The data port carries DIAG packets, either in plain frames
(7e 01 length ... 7e) or HDLC encoded (7d escapes, CRC16, 7e).
"""
import re, socket, struct, sys

PHONE = ('192.168.7.2', 5142)


def fetch():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(0.5)
    out, total, tries = b'', None, 0
    while total is None or len(out) < total:
        s.sendto(b'SDRD' + struct.pack('<I', len(out)), PHONE)
        try:
            d = s.recv(2048)
        except socket.timeout:
            tries += 1
            if tries > 20:
                sys.exit('no answer from the phone at %d' % len(out))
            continue
        if d[:4] != b'SDRA' or struct.unpack_from('<I', d, 4)[0] != len(out):
            continue
        tries = 0
        if total is None:
            total, = struct.unpack_from('<I', d, 8)
        out += d[12:]
        if len(d) == 12:
            break
    return out[:total]


def frames(b):
    i = 0
    while i < len(b):
        if b[i] == 0x7e and i + 4 <= len(b) and b[i + 1] == 1:
            n, = struct.unpack_from('<H', b, i + 2)
            if i + 4 + n < len(b) and b[i + 4 + n] == 0x7e:
                yield b[i + 4:i + 4 + n]
                i += 5 + n
                continue
        e = b.find(b'\x7e', i)
        if e < 0:
            yield b[i:]
            return
        if e > i:
            f = re.sub(rb'\x7d(.)', lambda m: bytes([m[1][0] ^ 0x20]), b[i:e], flags=re.S)
            yield f[:-2]
        i = e + 1


def fmt(f, args):
    it = iter(args)

    def one(m):
        if m[0] == '%%':
            return '%'
        v = next(it, None)
        if v is None:
            return m[0]
        c = m[2]
        if c in 'di' and v >> 31:
            v -= 1 << 32
        return ('%' + m[1] + ('d' if c in 'diu' else 'x' if c in 'xp' else 'X')) % v if c in 'diuxXp' else '<%s %#x>' % (c, v)
    return re.sub(r'%([-0-9.#+ ]*)(?:l|ll|h|z)?([a-zA-Z%])', one, f)


def show(p):
    if p[:1] == b'\x79' and len(p) >= 20:
        n = p[2]
        line, ssid, mask = struct.unpack_from('<HHI', p, 12)
        args = struct.unpack_from('<%dI' % n, p, 20) if len(p) >= 20 + 4 * n else ()
        s = p[20 + 4 * n:].split(b'\0')
        text = s[0].decode('latin1')
        name = s[1].decode('latin1') if len(s) > 1 else ''
        return 'MSG %5d/%x %s:%d: %s' % (ssid, mask, name, line, fmt(text, args))
    if p[:1] in (b'\x99', b'\x9c', b'\x92'):
        return 'HASHED %s' % p[:64].hex(' ')
    return 'PKT %d bytes %s' % (len(p), p[:48].hex(' '))


if __name__ == '__main__':
    if sys.argv[1] == '--read':
        d = open(sys.argv[2], 'rb').read()
    else:
        d = fetch()
        open(sys.argv[1], 'wb').write(d)
    sys.stdout.reconfigure(errors='replace')
    i = 0
    while i + 8 <= len(d):
        ms, n, port = struct.unpack_from('<IHH', d, i)
        b = d[i + 8:i + 8 + n]
        i += 8 + n
        if port == 64:
            j = 0
            while j + 8 <= len(b):
                c, l = struct.unpack_from('<II', b, j)
                print('%9.3f CTRL %d, %d bytes %s' % (ms / 1000, c, l, b[j + 8:j + 8 + min(l, 48)].hex(' ')))
                j += 8 + l
        else:
            for f in frames(b):
                print('%9.3f %s%s' % (ms / 1000, 'DCI ' if port == 68 else '', show(f)))
