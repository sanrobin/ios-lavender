#!/bin/sh
# swctest for the PC against tools/ios/mk-air-host.sh's build. In WSL:
#   D=tools/ios sh tools/ios/build-air-host.sh OUTDIR
set -e
D=$(cd "${D:-$(dirname "$0")}" && pwd)
O=$1
AIR=${AIR:-$HOME/air}
B=$AIR/build
python3 - "$B" <<'PY'
import json, shlex, sys
b = sys.argv[1]
for e in json.load(open(b + '/compile_commands.json')):
    if e['file'].endswith('ir3_compiler_nir.c'):
        a = shlex.split(e['command'])
        open(b + '/flags-ir3.txt', 'w').write(' '.join(x for x in a if x.startswith(('-D', '-I', '-std'))))
        break
PY
(cd "$B" && clang -O1 -g -Wall $(cat flags-ir3.txt) -I../mesa-25.0.7/src/compiler/air -Wno-unused-function -c "$D/swcomp.c" -o "$O/swcomp-host.o")
clang -O1 -g -Wall -c "$D/swctest.c" -o "$O/swctest.o"
L="src/compiler/air/libair.a src/freedreno/ir3/libfreedreno_ir3.a src/freedreno/isa/libir3encode.a
	src/freedreno/isa/libir3decode.a src/compiler/isaspec/libisaspec.a src/compiler/nir/libnir.a
	src/compiler/libcompiler.a src/freedreno/fdl/libfreedreno_layout.a src/freedreno/common/libfreedreno_common.a
	src/util/libmesa_util.a src/util/libmesa_util_sse41.a src/util/blake3/libblake3.a src/c11/impl/libmesa_util_c11.a"
clang++ -o "$O/swctest" "$O/swctest.o" "$O/swcomp-host.o" -Wl,--start-group $(for a in $L; do echo "$B/$a"; done) -Wl,--end-group -lz -lm -lpthread
ls -la "$O/swctest"
