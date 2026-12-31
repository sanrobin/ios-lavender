#!/bin/bash
# The shader compiler for the phone: Mesa 25.0.7's NIR and ir3 with hakios's
# AIR front end (MIT; see mk-air-host.sh, whose download this reuses),
# cross-built for arm64 iOS 16 with clang + ld64.lld, as static archives for
# SweetMetal to link. As hakios's tools/mk-mesa.sh (MIT) builds it, with its
# freedreno-darwin.patch and darwin-sdk.patch.
#
#   tools/ios/mk-air-ios.sh       -> $AIR/build-ios/... (the archives listed in $AIR/build-ios/archives.txt)
#
# SDK: theos's iPhoneOS16.5.sdk (default ~/theos-sdks/iPhoneOS16.5.sdk); Apple's headers, kept out of git.
set -euo pipefail
D=$(cd "$(dirname "$0")" && pwd)
VERSION=25.0.7
HAKIOS=af2c28996adea7dabcc63fe323a8170e1e8b9dd3
AIR=${AIR:-$HOME/air}
SDK=${SDK:-$HOME/theos-sdks/iPhoneOS16.5.sdk}
HK=$AIR/hakios-$HAKIOS
SRC=$AIR/ios/mesa-$VERSION
[ -d "$HK" ] || { echo "mk-air-ios.sh: run mk-air-host.sh first (it fetches $HK)" >&2; exit 1; }
[ -d "$SDK" ] || { echo "mk-air-ios.sh: no SDK at $SDK" >&2; exit 1; }
R=https://raw.githubusercontent.com/oosexgang/hakios-xnu-kernel/$HAKIOS/graphics/arcturus/tools/mesa
for f in freedreno-darwin.patch darwin-sdk.patch; do
	[ -f "$HK/$f" ] || curl -sfL -o "$HK/$f" "$R/$f"
done
if [ ! -d "$HK/hakios-drm" ]; then
	mkdir -p "$HK/hakios-drm.part"
	for f in hakios_drm.c xf86drm.h; do curl -sfL -o "$HK/hakios-drm.part/$f" "$R/hakios-drm/$f"; done
	mv "$HK/hakios-drm.part" "$HK/hakios-drm"
fi
mkdir -p "$AIR/ios"
cd "$AIR/ios"
if [ ! -f "$SRC/.air-$HAKIOS" ]; then
	rm -rf "$SRC" build-ios
	tar xJf "$AIR/mesa-$VERSION.tar.xz"
	for p in air-frontend.patch air-ir3.patch freedreno-darwin.patch darwin-sdk.patch ir3-round-default.patch \
	    ir3-shift-split.patch ir3-ssbo-subdword.patch; do
		patch -s --no-backup-if-mismatch -d "$SRC" -p1 < "$HK/$p"
	done
	rm -rf "$SRC/src/compiler/air" "$SRC/src/hakios-drm"
	cp -r "$HK/air" "$SRC/src/compiler/air"
	patch -s --no-backup-if-mismatch -d "$SRC" -p1 < "$D/air-clip-distance.patch"
	patch -s --no-backup-if-mismatch -d "$SRC" -p1 < "$D/air-phi-constants.patch"
	patch -s --no-backup-if-mismatch -d "$SRC" -p1 < "$D/air-texture-arrays.patch"
	cp -r "$HK/hakios-drm" "$SRC/src/hakios-drm"
	touch "$SRC/.air-$HAKIOS"
fi
export PATH=$AIR/venv/bin:$PATH
T="'-target', 'arm64-apple-ios16.0', '-isysroot', '$SDK', '-D_DARWIN_C_SOURCE'"
cat > cross-ios.ini <<INI
[binaries]
c = ['clang', $T]
cpp = ['clang++', $T, '-fuse-cxa-atexit']
objc = ['clang', $T]
ar = 'llvm-ar'
ranlib = 'llvm-ranlib'
strip = 'llvm-strip'
pkg-config = 'false'

[host_machine]
system = 'darwin'
subsystem = 'ios'
cpu_family = 'aarch64'
cpu = 'arm64'
endian = 'little'

[built-in options]
c_link_args = ['-fuse-ld=lld']
cpp_link_args = ['-fuse-ld=lld']
objc_link_args = ['-fuse-ld=lld']

[properties]
needs_exe_wrapper = true
INI
[ -f build-ios/build.ninja ] || meson setup build-ios "$SRC" --cross-file cross-ios.ini --wrap-mode=nofallback \
	--buildtype=release -Db_ndebug=true \
	-Dplatforms= -Dgallium-drivers=softpipe,freedreno -Dfreedreno-kmds=msm -Dvulkan-drivers= -Dglx=disabled \
	-Degl=disabled -Dgbm=disabled -Dosmesa=true -Dllvm=disabled -Dshared-glapi=enabled -Dgles1=disabled \
	-Dgles2=enabled -Dopengl=true -Dzstd=disabled -Dxmlconfig=disabled -Dexpat=disabled -Dshader-cache=disabled \
	-Dvalgrind=disabled -Dlibunwind=disabled -Dglvnd=disabled -Dvideo-codecs= -Dtools= -Dgallium-vdpau=disabled \
	-Dgallium-va=disabled -Dgallium-xa=disabled -Dlmsensors=disabled -Dbuild-tests=false > meson-setup-ios.log
ARCHIVES="src/compiler/air/libair.a src/freedreno/ir3/libfreedreno_ir3.a src/freedreno/isa/libir3encode.a
	src/freedreno/isa/libir3decode.a src/compiler/isaspec/libisaspec.a src/compiler/nir/libnir.a
	src/compiler/libcompiler.a src/freedreno/fdl/libfreedreno_layout.a src/freedreno/common/libfreedreno_common.a
	src/util/libmesa_util.a src/util/libmesa_util_sse41.a src/util/blake3/libblake3.a src/c11/impl/libmesa_util_c11.a"
# shellcheck disable=SC2086
ninja -C build-ios $ARCHIVES > ninja-ios.log
for a in $ARCHIVES; do echo "$AIR/ios/build-ios/$a"; done > build-ios/archives.txt
echo "mk-air-ios.sh: $(wc -l < build-ios/archives.txt) archives, list in $AIR/ios/build-ios/archives.txt"
