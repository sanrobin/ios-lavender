#!/usr/bin/env python3
"""A tiny ir3 assembler for the few instructions the lavender GPU tests use.

    python3 ir3asm.py FILE.asm NAME > NAME.h     a C array NAME[] of the words
    python3 ir3asm.py --selftest                 check against known words

The field layout is Mesa's instr-a3xx.h (MIT): cat0 (nop, end), cat1 (mov),
cat2 (add.u, shl.b, mull.u, ...), cat3 (madsh.m16, mad.u24) and the one cat6
form used here, stg.u32 g[rA], rV, 1 (the address pair rA, rA+1). The self
test words are the ones Mesa's disassembler tests and hakios-metal's fill_id
fixture (MIT) give for the same text. Registers: rN.c, constants: cN.c,
immediates: decimal or 0x hex. "(rptN)" prefixes repeat a nop or instruction.
"""
import re
import sys

COMP = 'xyzw'
CAT2 = {'add.f': 0, 'add.u': 16, 'add.s': 17, 'sub.u': 18, 'sub.s': 19,
        'and.b': 34, 'or.b': 35, 'xor.b': 37, 'shl.b': 54, 'shr.b': 55,
        'ashr.b': 56, 'mul.u24': 48, 'mul.s24': 49, 'mull.u': 50,
        'bary.f': 57}       # bary.f rD, inloc (immediate), r0.x (the i/j pair): a varying at the fragment
CAT3 = {'mad.u16': 0, 'madsh.u16': 1, 'mad.s16': 2, 'madsh.m16': 3,
        'mad.u24': 4, 'mad.s24': 5}
TYPES = {'f16': 0, 'f32': 1, 'u16': 2, 'u32': 3, 's16': 4, 's32': 5}


def reg(s):
    m = re.fullmatch(r'r(\d+)\.([xyzw])', s)
    if not m:
        raise ValueError('not a register: ' + s)
    return int(m.group(1)) * 4 + COMP.index(m.group(2))


def src(s):
    """(kind, value): kind 'r', 'c' or 'i'."""
    m = re.fullmatch(r'c(\d+)\.([xyzw])', s)
    if m:
        return 'c', int(m.group(1)) * 4 + COMP.index(m.group(2))
    if s[0] == 'r':
        return 'r', reg(s)
    return 'i', int(s, 0) & 0xffffffff


def one(line):
    sy = 0
    m = re.match(r'\(sy\)\s*', line)
    if m:
        sy = 1 << 28                        # (sy): wait for earlier loads (bit 28 in cat0-3 and 6)
        line = line[m.end():]
    ei = 0
    m = re.match(r'\(ei\)\s*', line)
    if m:
        ei = 1 << 15                        # (ei): cat2's last use of the varyings (end input)
        line = line[m.end():]
    lo, hi = one_op(line)
    return lo, hi | sy | ei


def one_op(line):
    rpt = 0
    m = re.match(r'\(rpt(\d)\)\s*', line)
    if m:
        rpt = int(m.group(1))
        line = line[m.end():]
    op, _, rest = line.partition(' ')
    args = [a.strip() for a in rest.split(',')] if rest.strip() else []
    if op == 'nop':
        return 0, rpt << 8
    if op == 'end':
        return 0, 6 << 23
    if op.startswith('mov.'):
        st, dt = TYPES[op[4:7]], TYPES[op[7:10]]
        k, v = src(args[1])
        hi = reg(args[0]) | rpt << 8 | dt << 14 | st << 18 | 1 << 29
        hi |= (1 << 21) if k == 'c' else (1 << 22) if k == 'i' else 0
        return v, hi
    if op in CAT2:
        lo = 0
        for i, a in enumerate(args[1:3]):
            k, v = src(a)
            if k == 'i':
                if v >= 1 << 10:
                    raise ValueError('cat2 immediate too large: ' + a)
                f = v | 1 << 13
            elif k == 'c':
                f = v | 1 << 12
            else:
                f = v
            lo |= f << (16 * i)
        hi = reg(args[0]) | rpt << 8 | 1 << 20 | CAT2[op] << 21 | 2 << 29
        return lo, hi
    if op in CAT3:
        k1, s1 = src(args[1])
        k2, s2 = src(args[2])
        k3, s3 = src(args[3])
        if k2 != 'r' or k3 != 'r' or k1 == 'i':
            raise ValueError('cat3: src2/src3 registers, src1 register or const')
        lo = (s1 | (1 << 12 if k1 == 'c' else 0)) | s3 << 16
        hi = reg(args[0]) | rpt << 8 | s2 << 15 | CAT3[op] << 23 | 3 << 29
        return lo, hi
    if op == 'sam.f32':
        # cat5 SAM (opc 3), (f32)(xyzw): sam.f32 rD, rCOORD (x, y in two registers), samp, tex
        samp, tex = int(args[2], 0), int(args[3], 0)
        lo = 1 | reg(args[1]) << 1 | samp << 21 | tex << 25
        hi = reg(args[0]) | 0xf << 8 | 1 << 12 | 3 << 22 | 5 << 29
        return lo, hi
    if op == 'stg.u32':
        a = re.fullmatch(r'g\[(r\d+\.[xyzw])\]', args[0])
        n = int(args[2], 0)
        # dword1 is instr-a3xx.h's cat6c (dst_off form): off in bits 0-7,
        # mustbe1 in bit 8, the address register in bits 9-16. (Before boot
        # 242 the register went into the offset field: every store with an
        # address other than r0.x went to r0.xy, and the GPU hung.)
        return reg(args[1]) << 1 | 1 << 23 | n << 24, 0xc0c60100 | reg(a.group(1)) << 9
    if op == 'ldg.u32':
        # cat6a (src_off form): mustbe1 bit 0, offset bits 1-13, the address
        # register bits 14-21, src3_im bit 23, the count bits 24-31; dword1:
        # dst, type u32 bits 17-19, opc 0 (LDG), cat 6. Not yet checked
        # against a Mesa word: the phone tries it last (sgtest).
        m = re.fullmatch(r'g\[(r\d+\.[xyzw])(?:\+(\d+))?\]', args[1])
        off = int(m.group(2) or 0)
        n = int(args[2], 0)
        return 1 | (off & 0x1fff) << 1 | reg(m.group(1)) << 14 | 1 << 23 | n << 24, 0xc0060000 | reg(args[0])
    raise ValueError('unknown instruction: ' + line)


def assemble(text):
    words = []
    for line in text.splitlines():
        line = line.split(';')[0].strip()
        if line:
            lo, hi = one(line)
            words += [lo, hi]
    return words


SELFTEST = [
    ('shl.b r1.x, r48.x, 6', 0x200600c0, 0x46d00004),
    ('mov.u32u32 r2.x, 0x9e3779b1', 0x9e3779b1, 0x204cc008),
    ('(rpt1)nop', 0, 0x100),
    ('add.u r1.x, r1.x, r0.x', 0x00000004, 0x42100004),
    ('mull.u r3.x, r1.x, r2.x', 0x00080004, 0x4650000c),
    ('madsh.m16 r3.x, r1.x, r2.x, r3.x', 0x000c0004, 0x6184000c),
    ('madsh.m16 r3.x, r2.x, r1.x, r3.x', 0x000c0008, 0x6182000c),
    ('add.u r3.x, r3.x, c0.x', 0x1000000c, 0x4210000c),
    ('(rpt5)nop', 0, 0x500),
    ('end', 0, 0x03000000),
    ('mov.f32f32 r0.x, c0.x', 0, 0x20244000),
    ('mov.f32f32 r0.w, c0.w', 3, 0x20244003),
    ('stg.u32 g[r0.x], r0.z, 1', 0x01800004, 0xc0c60100),
    ('stg.u32 g[r4.x], r3.x, 1', 0x01800018, 0xc0c62100),    # by the cat6c layout, not a Mesa word
    ('ldg.u32 r3.x, g[r4.x], 1', 0x01840001, 0xc006000c),    # by the cat6a layout, not a Mesa word
    ('(sy)add.u r3.x, r3.x, c0.x', 0x1000000c, 0x5210000c),
]


def main():
    if sys.argv[1:] == ['--selftest']:
        bad = 0
        for text, lo, hi in SELFTEST:
            got = one(text)
            if got != (lo, hi):
                bad += 1
                print('MISMATCH %-36s %08x %08x, want %08x %08x' % (text, got[0], got[1], lo, hi))
        print('%d of %d ok' % (len(SELFTEST) - bad, len(SELFTEST)))
        return 1 if bad else 0
    words = assemble(open(sys.argv[1]).read())
    while len(words) % 32:                  # whole units of 16 instructions
        words += [0, 0]
    name = sys.argv[2]
    print('/* generated by tools/ios/ir3asm.py from %s */' % sys.argv[1].split('/')[-1])
    print('#define %s_UNITS %d' % (name.upper(), len(words) // 32))
    print('static const uint32_t %s[%d] = {' % (name, len(words)))
    for i in range(0, len(words), 4):
        print('\t' + ' '.join('0x%08x,' % w for w in words[i:i + 4]))
    print('};')
    return 0


if __name__ == '__main__':
    sys.exit(main())
