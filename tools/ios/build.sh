#!/bin/sh
# Build tools/ios/gputest for the phone (iOS 16 arm64), in WSL:
#   sh tools/ios/build.sh A5XX_XML_H A5XX_XML OUTDIR
#   (also sgtest, the sgpu library test)
# The .tbd files stand in for the SDK: the program links only against the
# libSystem and IOKit symbols they list (the dylibs are in the shared cache).
set -e
D=$(dirname "$0")
python3 "$D/a5xx-tri-state.py" "$1" "$2" > "$3/tri_state.h"
python3 "$D/a5xx-tri-state.py" "$1" "$2" --c > "$3/a5xx_draw.h"
python3 "$D/a5xx-tri-state.py" "$1" "$2" --c-vc > "$3/a5xx_draw_vc.h"
python3 "$D/ir3asm.py" --selftest > /dev/null
python3 "$D/ir3asm.py" "$D/cs_fill.asm" cs_fill > "$3/cs_fill.h"
{ for k in a b c d e f g; do python3 "$D/ir3asm.py" "$D/csk/k_$k.asm" k_$k; done; python3 "$D/ir3asm.py" "$D/csk/cs_fill_c.asm" cs_fill_c; python3 "$D/ir3asm.py" "$D/csk/cs_fill_l16.asm" cs_fill_l16; python3 "$D/ir3asm.py" "$D/csk/cs_fill_c8.asm" cs_fill_c8; } > "$3/csk.h"
clang -target arm64-apple-ios16.0 -O2 -Wall -ffreestanding -fno-builtin -fno-stack-protector -I"$3" -c "$D/gputest.c" -o "$3/gputest.o"
ld64.lld -arch arm64 -platform_version ios 16.0 16.0 -adhoc_codesign -o "$3/gputest" "$3/gputest.o" "$D/libSystem.tbd" "$D/IOKit.tbd"
# sgtest: the sgpu library's test (sgpu.c, sgtest.c)
python3 "$D/ir3asm.py" "$D/cs_copy.asm" cs_copy > "$3/cs_copy.h"
python3 "$D/ir3asm.py" "$D/fs_vcolor.asm" fs_vcolor > "$3/fs_vcolor.h"
python3 "$D/ir3asm.py" "$D/fs_tex.asm" fs_tex > "$3/fs_tex.h"
for f in sgpu sgtest; do
	clang -target arm64-apple-ios16.0 -O2 -Wall -ffreestanding -fno-builtin -fno-stack-protector -I"$3" -I"$D" -c "$D/$f.c" -o "$3/$f.o"
done
ld64.lld -arch arm64 -platform_version ios 16.0 16.0 -adhoc_codesign -o "$3/sgtest" "$3/sgpu.o" "$3/sgtest.o" "$D/libSystem.tbd" "$D/IOKit.tbd"
# SweetMetal.bundle (the Metal plug-in, step one) and mtldev (its test)
CC="clang -target arm64-apple-ios16.0 -O2 -Wall -ffreestanding -fno-builtin -fno-stack-protector -I$3 -I$D"
$CC -x objective-c -fobjc-runtime=ios-16.0 -c "$D/SweetMetal.m" -o "$3/SweetMetal.o"
$CC -c "$D/mtldev.c" -o "$3/mtldev.o"
$CC -fblocks -c "$D/catest.c" -o "$3/catest.o"
$CC -c "$D/sndtest.c" -o "$3/sndtest.o"
$CC -fblocks -c "$D/photoadd.c" -o "$3/photoadd.o"
# SweetMetal itself links in build-air.sh (it carries the shader compiler)
ld64.lld -arch arm64 -platform_version ios 16.0 16.0 -adhoc_codesign -o "$3/mtldev" "$3/mtldev.o" "$3/catest.o" "$3/sndtest.o" "$3/photoadd.o" "$3/sgpu.o" \
    "$D/libSystem.tbd" "$D/IOKit.tbd" "$D/libobjc.tbd" "$D/CoreFoundation.tbd" "$D/Metal.tbd" "$D/Foundation.tbd" "$D/IOSurface.tbd"
# "pho" adds pictures to Photos; "ls" (register the wallpaper extensions) asks LaunchServices for a rebuild
python3 "$D/sign-ent.py" "$3/mtldev" com.apple.lsapplicationworkspace.rebuildappdatabases \
    com.apple.private.tcc.allow=kTCCServicePhotos,kTCCServicePhotosAdd
