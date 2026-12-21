#!/usr/bin/env python3
"""Send the Adreno 512 microcode to the phone and run the GPU command test (kernel 0241).

    python tools/sweet-gpu.py [FWDIR]           # send a530_pm4.fw + a530_pfp.fw, then "gpu start"
    python tools/sweet-gpu.py --cmd "gpu status"

FWDIR holds a530_pm4.fw and a530_pfp.fw from the phone's vendor partition
(/vendor/firmware; keep them out of git). The kernel must be booted with
sweetgpu=1. Same UDP protocol as tools/sweet-adsp.py (port 5142): region 2 is
PM4, region 3 is PFP. Steps (kernel 0250): status, alloc, viacb N, hw, cp, zap, unsecure, scratch, write.
"""
import os, socket, struct, sys

PHONE = ('192.168.7.2', 5142)
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)


def cmd(text, timeout=30):
    s.settimeout(timeout)
    s.sendto(b'SCMD' + text.encode(), PHONE)
    while True:
        d, _ = s.recvfrom(2048)
        if d[:4] == b'SCMA':
            r = d[4:].decode(errors='replace')
            print('%s: %s' % (text, r))
            return r


def put(region, data):
    data += b'\0' * (-len(data) & 7)
    for o in range(0, len(data), 1024):
        chunk = data[o:o + 1024]
        pkt = b'SFW1' + struct.pack('<3I', region, o, len(chunk)) + chunk
        for attempt in range(20):
            s.settimeout(0.3)
            s.sendto(pkt, PHONE)
            try:
                while True:
                    d, _ = s.recvfrom(64)
                    if d[:4] == b'SFWA':
                        rg, ro, st = struct.unpack('<3I', d[4:16])
                        if rg == region and ro == o:
                            break
            except socket.timeout:
                continue
            if st:
                sys.exit('write region %d off 0x%x: error %d' % (region, o, st))
            break
        else:
            sys.exit('no answer from the phone at region %d offset 0x%x' % (region, o))


if len(sys.argv) == 3 and sys.argv[1] == '--cmd':
    cmd(sys.argv[2])
    sys.exit()
d = sys.argv[1] if len(sys.argv) > 1 else os.path.join('D:' + os.sep, 'ios-lavender-backup', 'fw-gpu')
# 0250: regions 4/5 = the zap shader's metadata and its one loadable segment
for region, name in ((2, 'a530_pm4.fw'), (3, 'a530_pfp.fw'), (4, 'a512_zap.mdt'), (5, 'a512_zap.b02')):
    data = open(os.path.join(d, name), 'rb').read()
    put(region, data)
    print('%s: %d bytes sent' % (name, len(data)))
# 0243: one step per command; the step that freezes the phone is the one without an answer
import time
# 0244: 'gpu cbs' and 'gpu smmu' touch the SMMU context banks, which froze the phone (boot 191)
# 0245: cbprobe reads the context banks in a kernel thread; the log shows which one hangs
# 0247: no context-bank access; streams through bank N left in reset (SCTLR.M=0)
bank = os.environ.get('GPUBANK', '4')
# 0253: with sweetgpu=2 and saved firmware the kernel has started the GPU at boot
st = cmd('gpu status')
if 'started 0' in st or 'powered 1 started' in st:
    steps = ('gpu alloc', 'gpu viacb ' + bank, 'gpu hw', 'gpu cp', 'gpu zap', 'gpu unsecure', 'gpu scratch', 'gpu write', 'gpu blit', 'gpu savefw', 'gpu status')
else:
    steps = ('gpu status', 'gpu ibtri', 'gpu ibtri', 'gpu tri', 'gpu trishow', 'gpu cs', 'gpu blit', 'gpu status')   # 0269: submissions (never mmutest32: boot 219)
for c in steps:
    print(time.strftime('%H:%M:%S'), 'sending', c, flush=True)
    cmd(c)
    time.sleep(2)
