#!/usr/bin/env python3
"""Put a property into a node of a device tree file (Apple's flat format), or change it.

  adt-set.py IN OUT /arm-io/wlan rssi-bounds words -90 -30 -80
  adt-set.py IN OUT /product some-name string TEXT
  adt-set.py IN OUT /baseband sweet-late strings NAME NAME ...

The images' tree has nodes that mkadt.py does not make, so the file itself is changed. Everything else stays as it is.
"""
import struct
import sys


def read(b, o):
    np, nc = struct.unpack_from('<II', b, o)
    o += 8
    props, kids = [], []
    for _ in range(np):
        name = b[o:o + 32]
        size = struct.unpack_from('<I', b, o + 32)[0]
        n = size & 0x7fffffff
        props.append([name, size, b[o + 36:o + 36 + ((n + 3) & ~3)]])
        o += 36 + ((n + 3) & ~3)
    for _ in range(nc):
        kid, o = read(b, o)
        kids.append(kid)
    return (props, kids), o


def write(node):
    props, kids = node
    out = struct.pack('<II', len(props), len(kids))
    for name, size, data in props:
        out += name + struct.pack('<I', size) + data
    return out + b''.join(write(k) for k in kids)


def node_name(node):
    for name, size, data in node[0]:
        if name.split(b'\0')[0] == b'name':
            return data[:size & 0x7fffffff].split(b'\0')[0].decode()
    return ''


def main():
    if len(sys.argv) < 7 or sys.argv[5] not in ('words', 'string', 'strings'):
        sys.exit(__doc__)
    src, dst, path, prop, kind = sys.argv[1:6]
    b = open(src, 'rb').read()
    tree, end = read(b, 0)
    if write(tree) != b[:end]:
        sys.exit('the file does not come out the same: not touched')
    node = tree
    for part in path.strip('/').split('/'):
        found = [k for k in node[1] if node_name(k) == part]
        if len(found) != 1:
            sys.exit('%s: %d nodes of that name' % (part, len(found)))
        node = found[0]
    if kind == 'words':
        data = b''.join(struct.pack('<I', int(v, 0) & 0xffffffff) for v in sys.argv[6:])
    else:
        data = b''.join(v.encode() + b'\0' for v in sys.argv[6:7 if kind == 'string' else None])
    size = len(data)
    data += b'\0' * (-size % 4)
    key = prop.encode()
    if len(key) > 31:
        sys.exit('the name is too long')
    for p in node[0]:
        if p[0].split(b'\0')[0] == key:
            p[1], p[2] = size, data
            break
    else:
        node[0].append([key.ljust(32, b'\0'), size, data])
    open(dst, 'wb').write(write(tree) + b[end:])
    print('%s: %s %s, %d bytes; file %d -> %d' % (dst, path, prop, size, len(b), len(write(tree) + b[end:])))


main()
