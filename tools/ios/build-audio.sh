#!/bin/sh
# SweetAudio, the audio server's plug-in. In WSL:
#   sh tools/ios/build-audio.sh OUTDIR      (OUTDIR absolute)
set -e
D=${D:-$(dirname "$0")}
SDK=${SDK:-$HOME/theos-sdks/iPhoneOS16.5.sdk}
clang -target arm64-apple-ios16.0 -isysroot "$SDK" -O2 -Wall -Wno-four-char-constants -Wno-multichar -fvisibility=hidden -fuse-ld=lld \
    -Wl,-adhoc_codesign -bundle -o "$1/SweetAudio" "$D/SweetAudio.c" -framework CoreFoundation -framework IOKit
