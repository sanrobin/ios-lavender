#!/usr/bin/env python3
"""Load and start the lavender ADSP over the USB network (kernel 0175).

    python tools/sweet-adsp.py [FWDIR]          # default shim/out/fw/adsp
    python tools/sweet-adsp.py --cmd status|shutdown
    python tools/sweet-adsp.py --card [FWDIR]   # put it on the card: kernel 0317 starts it at every boot

FWDIR holds adsp.mdt and adsp.b00.. (from the phone's modem partition,
/image; keep them out of git). Steps, as Linux PIL does them: metadata
(.mdt) -> "init" (TrustZone PAS init_image + mem_setup) -> every LOAD
segment (file adsp.bNN for program header NN) at its physical address
-> "auth" (PAS auth_and_reset). The phone is 192.168.7.2, UDP port 5142.
"""
import os, socket, struct, sys

PHONE = ('192.168.7.2', 5142)
BASE, SIZE = 0x92a00000, 0x1e00000
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.settimeout(0.3)


def cmd(text, timeout=30):
    s.settimeout(timeout)
    s.sendto(b'SCMD' + text.encode(), PHONE)
    while True:
        d, _ = s.recvfrom(2048)
        if d[:4] == b'SCMA':
            s.settimeout(0.3)
            r = d[4:].decode(errors='replace')
            print('%s: %s' % (text, r))
            return r


def put(region, off, data):
    data += b'\0' * (-len(data) & 7)
    for o in range(0, len(data), 1024):
        chunk = data[o:o + 1024]
        pkt = b'SFW1' + struct.pack('<3I', region, off + o, len(chunk)) + chunk
        for attempt in range(20):
            s.sendto(pkt, PHONE)
            try:
                while True:
                    d, _ = s.recvfrom(64)
                    if d[:4] == b'SFWA':
                        rg, ro, st = struct.unpack('<3I', d[4:16])
                        if rg == region and ro == off + o:
                            break
            except socket.timeout:
                continue
            if st:
                sys.exit('write region %d off 0x%x: error %d' % (region, off + o, st))
            break
        else:
            sys.exit('no answer from the phone at offset 0x%x' % (off + o))


if len(sys.argv) == 3 and sys.argv[1] == '--cmd':
    cmd(sys.argv[2])
    sys.exit()
card = '--card' in sys.argv
if card:
    sys.argv.remove('--card')
d = sys.argv[1] if len(sys.argv) > 1 else os.path.join('shim', 'out', 'fw', 'adsp')
mdt = open(os.path.join(d, 'adsp.mdt'), 'rb').read()
assert mdt[:4] == b'\x7fELF' and mdt[4] == 1, 'adsp.mdt: not ELF32'
phoff, = struct.unpack_from('<I', mdt, 28)
phentsize, phnum = struct.unpack_from('<HH', mdt, 42)
segs = []
for i in range(phnum):
    typ, off, va, pa, filesz, memsz, flags, align = struct.unpack_from('<8I', mdt, phoff + i * phentsize)
    if typ == 1 and filesz:
        assert BASE <= pa and pa + memsz <= BASE + SIZE, 'segment %d outside the region' % i
        segs.append((pa, i, filesz))
print('metadata %d bytes, %d LOAD segments' % (len(mdt), len(segs)))
if card:
    # "SADP", files, image bytes, then records {region, offset, length} + data (kernel: adsp_card_thread)
    pad = lambda b: b + b'\0' * (-len(b) & 7)
    recs = [(1, 0, pad(mdt))]
    for pa, i, filesz in sorted(segs):
        data = open(os.path.join(d, 'adsp.b%02d' % i), 'rb').read()
        assert len(data) == filesz, 'adsp.b%02d: size' % i
        data = pad(data)
        recs += [(0, pa - BASE + o, data[o:o + (1 << 20)]) for o in range(0, len(data), 1 << 20)]
    files = [b'']
    for rg, off, data in recs:
        r = struct.pack('<3I', rg, off, len(data)) + data
        if len(files[-1]) + len(r) > 7 << 20:
            files.append(b'')
        files[-1] += r
    total = sum(len(x[2]) for x in recs if x[0] == 0)
    import subprocess, tempfile
    for n, f in enumerate(files):
        with tempfile.TemporaryDirectory() as td:
            t = os.path.join(td, 'f')
            open(t, 'wb').write(b'SADP' + struct.pack('<2I', len(files), total) + f)
            subprocess.check_call([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'sweet-file.py'),
                                   'put', t, '/private/var/sweet-adsp-%d.bin' % n, '600'])
    sys.exit()
if not cmd('setup').startswith('setup ok'):
    sys.exit(1)
if not cmd('status').startswith('state 0'):
    cmd('shutdown')
put(1, 0, mdt)
if not cmd('init').startswith('init ok'):
    sys.exit(1)
total = 0
for pa, i, filesz in sorted(segs):
    data = open(os.path.join(d, 'adsp.b%02d' % i), 'rb').read()
    assert len(data) == filesz, 'adsp.b%02d: %d bytes, header says %d' % (i, len(data), filesz)
    put(0, pa - BASE, data)
    total += len(data)
    print('  b%02d -> 0x%08x  %7d bytes' % (i, pa, len(data)))
print('sent %d bytes' % total)
cmd('auth', timeout=60)
