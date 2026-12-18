# ios-lavender

**Apple's open-source XNU kernel and the iOS 16 userland on a Xiaomi Redmi Note 7 (`lavender`, Snapdragon 660).**

This is a port of [MakrSas/ios-topaz](https://github.com/MakrSas/ios-topaz) (Redmi Note 12 4G), itself a port of [dipa-studio/ios-sweet](https://github.com/dipa-studio/ios-sweet) (Redmi Note 10 Pro), to the Redmi Note 7. It boots Apple's XNU (`xnu-8796.141.3`) with the **unmodified iPhone X iOS 16.7 (20H392) userland** on top: launchd, the system daemons, backboardd and SpringBoard.

> Experimental bring-up, not a usable phone OS. Many things are missing or stubbed, and Apple's security model is mostly switched off. **Android stays installed**: the internal eMMC is only read, the iOS root lives on a microSD card, and the kernel is started from RAM with `fastboot boot` (nothing is flashed). No Apple software is included in this repository; you need your own IPSW.

## Status (December 2026)

| Area | State |
| --- | --- |
| Boot | Stock Xiaomi ABL → `fastboot boot` of our loader (boot image v0) → XNU. Android and its partitions are untouched |
| CPU | The four Kryo 260 Gold cores (MPIDR `0x100`–`0x103`), clocked at 1747 MHz within the device tree's voltage limits. The Silver cores lack the 16K granule, so XNU can't run on them: the loader runs them as helpers (frame copies, a watchdog) outside XNU |
| Storage | SD host driver for the microSD slot (SDCC2, 50 MHz high speed, ADMA2, read/write); the iOS root is a journaled HFS+ partition on the card |
| GUI | Lock screen, home screen, Settings and other apps (CPU rendering, no GPU) |
| Input | Touch and the power/volume keys |
| Brightness | The Control Center slider sets the LCD backlight (PM660L WLED, `lavender-wifi` branch, boot-arg `sweetwled=1`), and the backlight turns off with the display. No auto-brightness yet (the light sensor is behind the ADSP) |
| Battery | Real level, voltage, current, temperature and charging state from the PM660 fuel gauge |
| USB | Device mode with a CDC-NCM network function (works with Windows' built-in driver, Linux and macOS): ping, a live kernel log over UDP and remote reboot commands |
| Watchdog | A Silver core reboots the phone into recovery if the kernel panics or hangs |
| Audio | In progress: TrustZone loading of the ADSP firmware over USB |
| Haptics | Untested: the vibration motor on the test phone is broken, so haptics cannot be checked on this unit for now |
| Wi-Fi | In progress on the `lavender-wifi` branch: the modem boots under iOS, the WCN3990 firmware comes up and passive scans see nearby networks, and it joins a WPA2 network (network and passphrase as boot-args) and shows up in iOS as a built-in Ethernet interface (Apple's open-source IONetworkingFamily, built into the kernel). iOS names it `en0`, gets its own address over DHCP and uses the connection. Not done: WPA3-only networks, the real MAC address, and configuring Wi-Fi from iOS itself |
| Not yet | Bluetooth, cellular, audio output, camera, sensors, GPU |

`NOTES.md` is the full engineering log: every boot, every patch, what was observed and what is still a guess.

## How it boots

1. `shim/` builds a small arm64 loader that the stock bootloader starts like a Linux kernel. It finds the payload in the ramdisk, copies XNU's segments, builds Apple-style `boot_args`, starts XNU on the first Gold core and keeps Silver 0 for the helpers (`shim/silver_helper.c`).
2. `tools/mkpayload.py` packs the kernel Mach-O (with its chained fixups resolved), the Apple device tree (`tools/mkadt.py`) and the boot arguments into that payload.
3. `xnu/patches/` holds the kernel patches on top of `xnu-8796.141.3`: the ios-sweet and ios-topaz base (IOKit services iOS expects, display, HID, HFS root) plus the lavender drivers (`bsd/dev/sweet_sdhc.c`, `bsd/dev/sweet_usb.c`, patches 0140 and up).
4. The kernel is built on GitHub Actions (`.github/workflows/xnu.yml`, macOS runners).

## Building and booting

You need an unlocked Redmi Note 7, a microSD card you can wipe, WSL or Linux for the loader, and the iPhone X (`iPhone10,3`) 16.7 IPSW.

```sh
# 1. Kernel (GitHub Actions; artifact "xnu-kernel")
gh workflow run xnu.yml --ref <branch>

# 2. iOS root: an HFS+ image from the IPSW's OS, SystemOS and AppOS disk images
sudo tools/mkiosroot.sh OS.dmg SystemOS.dmg AppOS.dmg ios16-root.img 24G
#    then a GPT partition named "iosroot" on the microSD holding that image (see NOTES.md)

# 3. Payload and boot image
python tools/mkpayload.py kernel.development.sweet device.adt payload.bin --cmdline "<boot-args>"
(cd shim && ./build_xnu.sh ../payload.bin)        # -> shim/out/xnu/xnu-boot.img

# 4. Boot from RAM (nothing is flashed)
adb reboot bootloader
fastboot boot shim/out/xnu/xnu-boot.img
```

The boot arguments used for current test boots are recorded in `NOTES.md`. Useful tools:

- `tools/sweet-livelog.py`: the kernel log over USB (the phone is `192.168.7.2`, the PC `192.168.7.1`).
- `tools/sweet-cmd.py recovery|bootloader`: reboot the phone from the PC.
- `tools/sweet-log.py`: decode the log the kernel keeps on the SD card (read it from recovery).

## Repository layout

| Path | What |
| --- | --- |
| `shim/` | The loader (boot image kernel), Silver helpers, early probes |
| `xnu/patches/` | Kernel patches, applied in order by the CI build |
| `tools/` | Payload, device tree and root image builders; host tools for logs and commands |
| `docs/lavender/` | Hardware map, backup and recovery notes for lavender |
| `docs/topaz/` | The upstream ios-topaz README and recovery runbook |
| `NOTES.md` | Engineering log and current handoff |

## Credits

Based on [dipa-studio/ios-sweet](https://github.com/dipa-studio/ios-sweet), which did the hard part (XNU on a Qualcomm phone with the iPhone X userland), and [MakrSas/ios-topaz](https://github.com/MakrSas/ios-topaz). Built on Apple's open-source releases (xnu, IOHIDFamily, libpthread, hfs), [BearSSL](https://bearssl.org), [blacktop/darwin-xnu-build](https://github.com/blacktop/darwin-xnu-build), [ipsw](https://github.com/blacktop/ipsw), and the Qualcomm/Xiaomi Linux kernel sources for SDM660 (LineageOS `android_kernel_xiaomi_sdm660`), which document the hardware. iOS itself is Apple's and is not distributed here.
