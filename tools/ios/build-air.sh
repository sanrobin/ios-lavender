#!/bin/sh
# aircomp (the on-phone shader compiler test) and swcomp.o, against the
# archives tools/ios/mk-air-ios.sh builds. In WSL:
#   D=tools/ios sh tools/ios/build-air.sh OUTDIR      (OUTDIR absolute)
set -e
D=$(cd "${D:-$(dirname "$0")}" && pwd)
O=$1
AIR=${AIR:-$HOME/air}
SDK=${SDK:-$HOME/theos-sdks/iPhoneOS16.5.sdk}
B=$AIR/ios/build-ios
# Mesa's own defines and include paths for ir3 (relative to the build directory)
python3 - "$B" <<'PY'
import json, shlex, sys
b = sys.argv[1]
for e in json.load(open(b + '/compile_commands.json')):
    if e['file'].endswith('ir3_compiler_nir.c'):
        a = shlex.split(e['command'])
        open(b + '/flags-ir3.txt', 'w').write(' '.join(x for x in a if x.startswith(('-D', '-I', '-std'))))
        break
PY
CC="clang -target arm64-apple-ios16.0 -isysroot $SDK -O2 -Wall"
(cd "$B" && $CC $(cat flags-ir3.txt) -I../mesa-25.0.7/src/compiler/air -Wno-unused-function -c "$D/swcomp.c" -o "$O/swcomp.o")
$CC -D_DARWIN_C_SOURCE -c "$D/aircomp.c" -o "$O/aircomp.o"
clang++ -target arm64-apple-ios16.0 -isysroot "$SDK" -fuse-ld=lld -Wl,-adhoc_codesign -o "$O/aircomp" \
    "$O/aircomp.o" "$O/swcomp.o" $(cat "$B/archives.txt") -lc++ -lz -lm
ls -la "$O/aircomp"
# SweetMetal with the compiler in it (replaces build.sh's SweetMetal; run build.sh first for SweetMetal.o, sgpu.o)
clang++ -target arm64-apple-ios16.0 -isysroot "$SDK" -fuse-ld=lld -Wl,-adhoc_codesign -bundle -o "$O/SweetMetal" \
    "$O/SweetMetal.o" "$O/sgpu.o" "$O/swcomp.o" $(cat "$B/archives.txt") -lc++ -lz -lm -lobjc \
    -framework CoreFoundation -framework Foundation -framework Metal -framework IOKit -framework IOSurface
ls -la "$O/SweetMetal"
