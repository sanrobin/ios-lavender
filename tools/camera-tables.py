#!/usr/bin/env python3
"""The camera sensors' register tables, from the phone's own Android files, for tools/mkcamera.py.

    adb pull /vendor/lib FOLDER                        (in recovery, with the vendor partition mounted)
    python tools/camera-tables.py FOLDER               -> shim/out/camera/ (never in git: these are the maker's files)
    python tools/mkcamera.py sweet-camera.conf

For the sensors of the test phone: rear S5KGM1, front OV13855, both by O-Film. Other Redmi Note 7 have other ones, which this
port does not know yet.
"""
import json, os, shutil, struct, sys

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../shim/out/camera')
SENSORS = {'rear': 's5kgm1_ofilm_i', 'front': 'ov13855_ofilm_i'}
COPY = {'libactuator_lavender_s5kgm1_ofilm_i_dw9800.so': '.',
        'libchromatix_lavender_s5kgm1_ofilm_i_default_preview_3a.so': 'chromatix/x',
        'libchromatix_lavender_ov13855_ofilm_i_flash_preview_3a.so': 'chromatix/front'}


def data(path):
    """The section .data of a 32-bit ELF file."""
    b = open(path, 'rb').read()
    sh, = struct.unpack_from('<I', b, 0x20)
    size, n, names = struct.unpack_from('<HHH', b, 0x2e)
    s = [struct.unpack_from('<10I', b, sh + i * size) for i in range(n)]
    d = next(x for x in s if b[s[names][4] + x[0]:].startswith(b'.data\0'))
    return b[d[4]:d[4] + d[5]]


def tables(d):
    """Runs of {u16 register, u16 value, u32 delay}: (place, entries)."""
    def entry(k):
        if k + 8 > len(d):
            return False
        r, _, wait = struct.unpack_from('<HHI', d, k)
        return r >= 0x100 and wait < 100
    i, found = 0, []
    while i + 8 <= len(d):
        n = 0
        while entry(i + 8 * n):
            n += 1
        if n >= 3:
            found.append((i, n))
            i += 8 * n
        else:
            i += 4
    return found


def sensor(path):
    d = data(path)
    t = tables(d)
    read = lambda at, n: [list(struct.unpack_from('<HHI', d, at + 8 * k)) for k in range(n)]
    init = max((x for x in t if 0x9000 < x[0] < 0x20000), key=lambda x: x[1])
    modes = [x for x in t if x[0] >= 0x5c000 and x[1] > 20]
    address, = struct.unpack_from('<I', d, (8 if d[8:12] == b'lave' else 1640) + 32)
    info = [dict(zip(('w', 'h', 'line', 'frame', 'clock', 'op'), struct.unpack_from('<4H2I', d, 0xae238 + 0x60 * k))) for k in range(len(modes))]
    return {'addr': address >> 1, 'init': read(*init), 'modes': [read(*m) for m in modes], 'info': info}


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    out = sys.argv[2] if len(sys.argv) == 3 else OUT
    where = {f: os.path.join(p, f) for p, _, names in os.walk(sys.argv[1]) for f in names}
    want = list(COPY) + ['libmmcamera_lavender_%s.so' % s for s in SENSORS.values()]
    missing = [f for f in want if f not in where]
    if missing:
        sys.exit('not in %s: %s' % (sys.argv[1], ', '.join(missing)))
    for f, to in COPY.items():
        os.makedirs(os.path.join(out, to), exist_ok=True)
        to = os.path.join(out, to, f)
        if os.path.abspath(where[f]) != os.path.abspath(to):
            shutil.copyfile(where[f], to)
    for name, s in SENSORS.items():
        j = sensor(where['libmmcamera_lavender_%s.so' % s])
        json.dump(j, open(os.path.join(out, name + '.json'), 'w'))
        print('%s: address %x, %d registers at the start, %d modes' % (name, j['addr'], len(j['init']), len(j['modes'])))


if __name__ == '__main__':
    main()
