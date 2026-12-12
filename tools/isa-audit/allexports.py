# List/dump all instruction-bearing sections of /usr/lib/system/*, libSystem, dyld from an arm64 dyld shared cache.
import mmap, struct, sys
from pathlib import Path
root = Path(sys.argv[1]);
main = next((root / "cache").rglob("dyld_shared_cache_arm64")); h = main.read_bytes()
off, n = struct.unpack_from("<II", h, 0x188); files = [main]; maps = []
for i in range(n):
    ent = off + 56 * i; suf = h[ent+24:ent+56].split(b"\0")[0].decode(); f = main.parent / (main.name + suf)
    if not f.stat().st_size: f = root / "decoder" / f.name
    files.append(f)
for f in files:
    fd = f.open("rb"); m = mmap.mmap(fd.fileno(), 0, access=mmap.ACCESS_READ); fd.close()
    mo, mc = struct.unpack_from("<II", m, 16)
    for i in range(mc):
        a, s, fo = struct.unpack_from("<QQQ", m, mo + 32 * i); maps.append((a, a + s, fo, m))
def get(addr, k):
    for a, e, fo, m in maps:
        if a <= addr and addr + k <= e: return m[fo+addr-a:fo+addr-a+k]
    raise ValueError(hex(addr))
def uleb(b, p):
    v = s = 0
    while True:
        x = b[p]; p += 1; v |= (x & 127) << s
        if x < 128: return v, p
        s += 7
def walk(blob, pos=0, prefix=""):
    length, p = uleb(blob, pos)
    if length:
        flags, q = uleb(blob, p)
        if flags & 0x10:
            stub, q = uleb(blob, q); res, q = uleb(blob, q); yield prefix, stub, res
        elif not flags & 8:
            v, q = uleb(blob, q); yield prefix, v, -1
        if False:
            stub, q = uleb(blob, q); res, q = uleb(blob, q); yield prefix, stub, res
    p += length; cnt = blob[p]; p += 1
    for _ in range(cnt):
        end = blob.index(0, p); part = blob[p:end].decode(); child, p = uleb(blob, end + 1)
        yield from walk(blob, child, prefix + part)
io, ic = struct.unpack_from("<II", h, 0x1c0)
for i in range(ic):
    at, _, _, po, _ = struct.unpack_from("<QQQII", h, io + 32 * i)
    name = h[po:h.index(0, po)].decode()
    if not (name.startswith("/usr/lib/system/") or name == "/usr/lib/libSystem.B.dylib"): continue
    num, sz = struct.unpack_from("<II", get(at, 32), 16); cmds = get(at + 32, sz); j = 0; exp = None
    for _ in range(num):
        cmd, l = struct.unpack_from("<II", cmds, j)
        if cmd == 0x19 and cmds[j+8:j+18] == b"__LINKEDIT": vm, _, fo = struct.unpack_from("<QQQ", cmds, j + 24)
        if cmd == 0x80000033: exp = struct.unpack_from("<II", cmds, j + 8)
        if cmd == 0x80000022: exp = struct.unpack_from("<II", cmds, j + 40)
        j += l
    if exp and exp[1]:
        for sym, stub, res in walk(get(vm + exp[0] - fo, exp[1])):
            print(Path(name).name, sym, "stub", hex(at + stub), "resolver", hex(at + res))
