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
