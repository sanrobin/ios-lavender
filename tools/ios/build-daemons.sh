#!/bin/sh
# Stand-ins for Apple programs: sweet-bluetool (BlueTool), sweet-gpsd (gpsd); sweet-sensord (the sensors). In WSL: sh tools/ios/build-daemons.sh OUTDIR
set -e
D=${D:-$(dirname "$0")}
SDK=${SDK:-$HOME/theos-sdks/iPhoneOS16.5.sdk}
for n in bluetool gpsd sensord vided; do
	clang -target arm64-apple-ios16.0 -isysroot "$SDK" -O2 -Wall -Wextra -fblocks -fuse-ld=lld -Wl,-adhoc_codesign \
	    -o "$1/$n" "$D/$n.c" -framework IOKit -framework CoreFoundation -framework IOSurface
done
# the camera
clang -target arm64-apple-ios16.0 -isysroot "$SDK" -O3 -Wall -Wextra -fuse-ld=lld -Wl,-adhoc_codesign \
    -o "$1/camd" "$D/camd.c" -framework IOKit -framework CoreFoundation -framework IOSurface
# in locationd: the model that uses gpsd
clang -target arm64-apple-ios16.0 -isysroot "$SDK" -O2 -Wall -Wextra -fuse-ld=lld -Wl,-adhoc_codesign -dynamiclib \
    -install_name /private/var/sweet-gpsmodel.dylib -o "$1/gpsmodel.dylib" "$D/gpsmodel.c" "$D/libICEClient.tbd" -lMobileGestalt
# in SpringBoard: the flashlight button
clang -target arm64-apple-ios16.0 -isysroot "$SDK" -O2 -Wall -Wextra -fuse-ld=lld -Wl,-adhoc_codesign -dynamiclib \
    -install_name /private/var/sweet-flashlight.dylib -o "$1/flashlight.dylib" "$D/flashlight.c" -lobjc -framework CoreFoundation -framework CoreGraphics -framework IOKit
# in bluetoothd: turning off a serial port's chip
clang -target arm64-apple-ios16.0 -isysroot "$SDK" -O2 -Wall -Wextra -fuse-ld=lld -Wl,-adhoc_codesign -dynamiclib \
    -install_name /private/var/sweet-bluefix.dylib -o "$1/bluefix.dylib" "$D/bluefix.c"
# in mediaserverd: turning and scaling the camera's pictures
clang -target arm64-apple-ios16.0 -isysroot "$SDK" -O3 -Wall -Wextra -fuse-ld=lld -Wl,-adhoc_codesign -dynamiclib \
    -install_name /private/var/sweet-camfix.dylib -o "$1/camfix.dylib" "$D/camfix.c" "$D/venc.c" -lobjc -framework IOSurface -framework CoreFoundation -framework CoreMedia -framework CoreVideo -framework VideoToolbox
# in the Camera app: no HEIC, no Live Photos
clang -target arm64-apple-ios16.0 -isysroot "$SDK" -O2 -Wall -Wextra -fuse-ld=lld -Wl,-adhoc_codesign -dynamiclib \
    -install_name /private/var/sweet-camapp.dylib -o "$1/camapp.dylib" "$D/camapp.c" -framework CoreFoundation
# in Messages and its helper: previews of pictures as ASTC files
clang -target arm64-apple-ios16.0 -isysroot "$SDK" -O2 -Wall -Wextra -fuse-ld=lld -Wl,-adhoc_codesign -dynamiclib \
    -install_name /private/var/sweet-linear.dylib -o "$1/linear.dylib" "$D/linear.c" -framework CoreFoundation -framework CoreGraphics
