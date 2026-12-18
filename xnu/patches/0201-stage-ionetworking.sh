#!/bin/bash
# Stage Apple's open source IONetworkingFamily for the SWEET built-in Wi-Fi
# interface (iokit/Families/IONetworking, headers as <IOKit/network/...>).
# dxb runs patches/*.sh from the XNU source root before applying *.patch.
set -euo pipefail

[[ "${MACHINE_CONFIG:-}" == SWEET ]] || exit 0
[[ "${MACOS_VERSION:-}" == 13.5 ]] || {
    echo 'SWEET IONetworkingFamily integration requires xnu-8796.141.3 (macOS 13.5)' >&2
    exit 1
}
[[ -d iokit/Families ]] || exit 1

# IONetworkingFamily-170.140.2 is paired with xnu-8796.141.3 in Apple's
# macos-135 release.json. Fetch the immutable commit, never a moving tag.
net_sha=f9f7e57b2132b82de09a26ddcbf56fd8125b4933
net_tmp=$(mktemp -d)
trap 'rm -rf "$net_tmp"' EXIT
git init -q "$net_tmp"
git -C "$net_tmp" fetch -q --depth 1 \
    https://github.com/apple-oss-distributions/IONetworkingFamily "$net_sha"
git -C "$net_tmp" checkout -q FETCH_HEAD
[[ "$(git -C "$net_tmp" rev-parse HEAD)" == "$net_sha" ]]

target=iokit/Families/IONetworking
headers=iokit/IOKit/network
if [[ -e "$target" || -e "$headers" ]]; then
    echo "refusing to overwrite $target or $headers" >&2
    exit 1
fi
mkdir -p "$target" "$headers"
# Preserve upstream copyright/license headers; no downloaded sources in git.
# The family wraps its BSD #includes in extern "C" { } / __BEGIN_DECLS. Built
# into xnu those headers are the kernel's own (with C++ templates under
# XNU_KERNEL_PRIVATE), so move the preprocessor lines of such blocks in front of
# them; only the declarations keep C linkage.
python3 - "$net_tmp" <<'PY'
import re, sys
from pathlib import Path
start = re.compile(r'^(extern "C"\s*\{\s*$|__BEGIN_DECLS)')
end = re.compile(r'^(\}\s*(//.*|/\*.*)?$|__END_DECLS)')
for f in sorted(Path(sys.argv[1]).glob('*.[ch]*')):
    if f.suffix not in ('.cpp', '.h'):
        continue
    lines = f.read_text(encoding='latin-1').split('\n')
    out, i, moved = [], 0, 0
    while i < len(lines):
        if not start.match(lines[i]):
            out.append(lines[i]); i += 1; continue
        j = i + 1
        while j < len(lines) and not end.match(lines[j]):
            j += 1
        pp, keep, k = [], [], i + 1
        while k < j:
            unit = [lines[k]]
            while unit[-1].endswith('\\') and k + 1 < j:
                k += 1; unit.append(lines[k])
            (pp if unit[0].startswith('#') else keep).extend(unit)
            k += 1
        if any(l.startswith('#include') for l in pp):
            out += pp + [lines[i]] + keep + ([lines[j]] if j < len(lines) else [])
            moved += 1
        else:
            out += lines[i:j + 1]
        i = j + 1
    if moved:
        f.write_text('\n'.join(out), encoding='latin-1')
        print(f'{f.name}: {moved} extern "C" include block(s) unwrapped')
PY
cp "$net_tmp"/*.cpp "$net_tmp"/*.h "$target"/
cp "$net_tmp"/*.h "$headers"/

# Kernel builds use -nostdinc. IONetworkInterface.cpp and IOKernelDebugger.cpp
# only need TARGET_OS_IPHONE; this kernel is for iOS.
cat > "$target/TargetConditionals.h" <<'EOF'
#ifndef SWEET_NET_TARGET_CONDITIONALS_H
#define SWEET_NET_TARGET_CONDITIONALS_H
#define TARGET_OS_MAC 1
#define TARGET_OS_OSX 0
#define TARGET_OS_IPHONE 1
#define TARGET_OS_IOS 1
#define TARGET_OS_EMBEDDED 1
#define TARGET_OS_SIMULATOR 0
#endif
EOF
echo "Staged IONetworkingFamily-170.140.2 ($net_sha) for SWEET"
