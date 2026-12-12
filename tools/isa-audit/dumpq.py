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
b = get(int(sys.argv[2],16), int(sys.argv[3]))
for i in range(0, len(b), 8): print(hex(int(sys.argv[2],16)+i), hex(struct.unpack_from("<Q", b, i)[0]))
