# Userland ISA audit helpers (iOS 20H392 arm64 shared cache vs Kryo 2xx Gold, ARMv8.0)

Inputs stay local in inputs/isa-20H392 (not in git). Run python with `-I` and paths as arguments.

- codesects.py ROOT OUTDIR: list/dump every instruction section (not only `__text`) of /usr/lib/system/*, libSystem, dyld.
- resolvers.py ROOT: export-trie entries with EXPORT_SYMBOL_FLAGS_STUB_AND_RESOLVER (stub + resolver address).
- allexports.py ROOT: same plus plain exports (resolver column = image base - 1 for plain exports).
- findsect.py ROOT OUTDIR ADDR: which image/section contains ADDR. ptrsearch.py ROOT ADDR...: find 32-bit pointer values in the cache. dumpq.py ROOT ADDR LEN: dump qwords.
- scan.awk: classify instructions needing features absent on the Gold cores; lists mrs/msr registers. Works on GNU and llvm objdump output.
- commpage.awk: reconstruct movz/movk constants that address the commpage (0xF_FFFF_C000) and count offsets.
- respat.awk (-v lib= -v OUT=): verify resolvers use commpage+0x023 bit 1 (kHasFeatLSE) and emit NOLSE/LSE target pairs.
- attrib.awk TARGETS DIS: attribute each LSE instruction to the nearest preceding resolver target.
- indata.awk: flag feature hits that sit among undecoded (.inst) words, i.e. embedded data.
