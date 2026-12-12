# List/dump all instruction-bearing sections of /usr/lib/system/*, libSystem, dyld from an arm64 dyld shared cache.
import mmap, struct, sys
from pathlib import Path
root = Path(sys.argv[1]); out = Path(sys.argv[2]); out.mkdir(exist_ok=True)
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
io, ic = struct.unpack_from("<II", h, 0x1c0)
for i in range(ic):
    at, _, _, po, _ = struct.unpack_from("<QQQII", h, io + 32 * i)
    name = h[po:h.index(0, po)].decode()
    if not (name.startswith("/usr/lib/system/") or name in ("/usr/lib/libSystem.B.dylib", "/usr/lib/dyld")): continue
    short = Path(name).name
    num, sz = struct.unpack_from("<II", get(at, 32), 16); cmds = get(at + 32, sz); j = 0
    for _ in range(num):
        cmd, l = struct.unpack_from("<II", cmds, j)
        if cmd == 0x19:
            seg = cmds[j+8:j+24].split(b"\0")[0].decode()
            for k in range(struct.unpack_from("<I", cmds, j + 64)[0]):
                s = j + 72 + k * 80; sn = cmds[s:s+16].split(b"\0")[0].decode()
                va, size = struct.unpack_from("<QQ", cmds, s + 32); flags = struct.unpack_from("<I", cmds, s + 64)[0]
                if flags & 0x80000400 and size:
                    tag = "dumped" if sn != "__text" else "already"
                    if sn != "__text": (out / f"{short}.{seg}.{sn}.bin").write_bytes(get(va, size))
                    print(short, seg, sn, hex(va), size, hex(flags), tag)
        j += l
