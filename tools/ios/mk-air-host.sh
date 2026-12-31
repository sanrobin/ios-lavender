#!/bin/bash
# The shader compiler for the PC (WSL): Mesa 25.0.7's NIR and ir3 with the
# AIR front end of hakios (MIT, github.com/oosexgang/hakios-xnu-kernel,
# graphics/arcturus/tools/mesa: air/, air-*.patch, ir3-*.patch). Nothing of
# either is kept in this repository: both are fetched at pinned versions into
# $AIR (default ~/air) and built there.
#
#   tools/ios/mk-air-host.sh      -> $AIR/build/src/gallium/drivers/freedreno/ir3_compiler
#                                    and $AIR/build/src/compiler/air/air2nir
#
# Needs meson + mako (a venv: $AIR/venv), ninja, bison, flex, libdrm-dev.
set -euo pipefail
D=$(cd "$(dirname "$0")" && pwd)
VERSION=25.0.7
SHA256=592272df3cf01e85e7db300c449df5061092574d099da275d19e97ef0510f8a6
HAKIOS=af2c28996adea7dabcc63fe323a8170e1e8b9dd3
AIR=${AIR:-$HOME/air}
SRC=$AIR/mesa-$VERSION
HK=$AIR/hakios-$HAKIOS
mkdir -p "$AIR"
cd "$AIR"
[ -f mesa-$VERSION.tar.xz ] || curl -sfLO https://archive.mesa3d.org/mesa-$VERSION.tar.xz
echo "$SHA256  mesa-$VERSION.tar.xz" | sha256sum -c --quiet
if [ ! -d "$HK" ]; then
	mkdir -p "$HK.part/air"
	R=https://raw.githubusercontent.com/oosexgang/hakios-xnu-kernel/$HAKIOS/graphics/arcturus
	for f in LICENSE tools/mesa/air-frontend.patch tools/mesa/air-ir3.patch tools/mesa/ir3-round-default.patch \
	    tools/mesa/ir3-shift-split.patch tools/mesa/ir3-ssbo-subdword.patch; do
		curl -sfL -o "$HK.part/$(basename $f)" "$R/$f"
	done
	for f in air2nir.c air_bitcode.c air_bitcode.h air_intrinsics.c air_layout.c air_metallib.c air_module.c \
	    air_module.h air_print.c air_private.h air_run.c air_stitch.c air_to_nir.c meson.build nir_air.h; do
		curl -sfL -o "$HK.part/air/$f" "$R/tools/mesa/air/$f"
	done
	mv "$HK.part" "$HK"
fi
if [ ! -f "$SRC/.air-$HAKIOS" ]; then
	rm -rf "$SRC" build
	tar xJf mesa-$VERSION.tar.xz
	for p in air-frontend.patch air-ir3.patch ir3-round-default.patch ir3-shift-split.patch ir3-ssbo-subdword.patch; do
		patch -s --no-backup-if-mismatch -d "$SRC" -p1 < "$HK/$p"
	done
	# glibc 2.43 declares C11 once_flag/call_once in <stdlib.h>; Mesa 25.0 defines its own
	python3 - "$SRC" <<-'PY'
		import sys
		root = sys.argv[1]
		p = root + '/src/c11/threads.h'
		s = open(p).read()
		old = "typedef pthread_once_t  once_flag;\n#  define ONCE_FLAG_INIT PTHREAD_ONCE_INIT\n"
		new = ("#  if defined(__GLIBC__) && __GLIBC_USE(ISOC23) && !defined(__cplusplus)\n"
		       "#    define C11_LIBC_HAS_CALL_ONCE 1\n#  else\n" + old.replace('#  define', '#    define') + "#  endif\n")
		if old in s:
		    open(p, 'w').write(s.replace(old, new))
		p = root + '/src/c11/impl/threads_posix.c'
		s = open(p).read()
		old = "call_once(once_flag *flag, void (*func)(void))\n{\n    pthread_once(flag, func);\n}\n"
		if old in s and 'C11_LIBC_HAS_CALL_ONCE' not in s:
		    i = s.index(old)
		    j = s.rfind('\n\n', 0, i)
		    s = s[:j] + "\n\n#ifndef C11_LIBC_HAS_CALL_ONCE" + s[j:i + len(old)] + "#endif\n" + s[i + len(old):]
		    open(p, 'w').write(s)
	PY
	rm -rf "$SRC/src/compiler/air"
	cp -r "$HK/air" "$SRC/src/compiler/air"
	patch -s --no-backup-if-mismatch -d "$SRC" -p1 < "$D/air-clip-distance.patch"
	patch -s --no-backup-if-mismatch -d "$SRC" -p1 < "$D/air-phi-constants.patch"
	patch -s --no-backup-if-mismatch -d "$SRC" -p1 < "$D/air-texture-arrays.patch"
	touch "$SRC/.air-$HAKIOS"
fi
[ -x venv/bin/python3 ] || { python3 -m venv venv; venv/bin/pip -q install meson mako pyyaml packaging; }
export PATH=$AIR/venv/bin:$PATH
[ -f build/build.ninja ] || meson setup build "$SRC" --buildtype=debugoptimized \
	-Dplatforms= -Dgallium-drivers=freedreno -Dfreedreno-kmds=msm \
	-Dvulkan-drivers= -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dllvm=disabled \
	-Dopengl=true -Dgles2=enabled -Dshader-cache=disabled -Dvalgrind=disabled \
	-Dlibunwind=disabled -Dglvnd=disabled -Dvideo-codecs= -Dtools= \
	-Dgallium-vdpau=disabled -Dgallium-va=disabled -Dgallium-xa=disabled \
	-Dlmsensors=disabled -Dbuild-tests=true -Dzstd=disabled -Dxmlconfig=disabled \
	-Dexpat=disabled > meson-setup.log
ninja -C build src/compiler/air/air2nir src/gallium/drivers/freedreno/ir3_compiler > ninja.log
echo "mk-air-host.sh: $AIR/build/src/gallium/drivers/freedreno/ir3_compiler"
