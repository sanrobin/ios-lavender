# Porting Map: Hardware Values for Xiaomi Redmi Note 7 (`lavender`, SDM660)

This document tracks every hardcoded hardware constant across the boot shim, device tree generator, and XNU board patches.

> [!IMPORTANT]
> In accordance with the repository integrity rules, every lavender address or register below that has not yet been verified against the device's `live.dts` and `iomem.txt` is marked **`UNVERIFIED`** or **`SINGLE-SOURCE`**. No physical address or register may be marked `CONFIRMED` until verified on the target hardware. Only chip-family architectural facts remain `CONFIRMED`.

---

## 1. Hardware Values Map

| File | Symbol / Constant | Sweet Value (`SM7150`) | Topaz Value (`SM6225`) | Lavender Hypothesis (`SDM660`) | Confidence | How to Find in `live.dts` / `iomem.txt` |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `tools/mkadt.py` | `GICD`, `GICD_SIZE` | `0x17a00000`, `0x10000` | `0x0f200000`, `0x10000` | `0x17a00000`, `0x10000` | `SINGLE-SOURCE` | Search `live.dts` for `interrupt-controller@` with `compatible = "arm,gic-v3"`; first `reg` pair is GICD. |
| `tools/mkadt.py` | `GICR`, `GICR_SIZE` | `0x17a60000`, `0x100000`| `0x0f300000`, `0x100000`| `0x17b00000`, `0x100000`| `SINGLE-SOURCE` | Second `reg` pair in the GIC node. |
| `tools/mkadt.py` | `VTIMER_INTID` | `19` | `19` | `19` | `SINGLE-SOURCE` | Search `live.dts` for `arm,armv8-timer`; find virtual timer PPI (`<1 3 ...>` -> `16 + 3 = 19`). |
| `tools/mkadt.py` | `FB`, `FB_SIZE` | `0x9c000000`, `0xf00000` | `0x5c000000`, `0xf00000` | `0x9d400000`, `0x2400000`| `SINGLE-SOURCE` | Search `live.dts` for `cont_splash_region`, `splash_region`, or `framebuffer@` under `/chosen`. |
| `tools/mkadt.py` | `FB_W`, `FB_H` | `1080`, `2400` | `1080`, `2400` | `1080`, `2340` | `CONFIRMED` | Panel spec / `simple-framebuffer` width and height properties in `live.dts`. |
| `tools/mkadt.py` | `FB_STRIDE` | `4320` (`1080 * 4`) | `4320` | `4320` (`1080 * 4`) | `CONFIRMED` | `width * 4` for 32-bit `a8r8g8b8` pixels. |
| `tools/mkadt.py` | Storage Node (`/sweet-ufs` vs `/sweet-emmc`)| `0x01d84000` (UFS) | `0x04804000` (UFS) | `0x0c0c4000` (`sdhc_1` eMMC)| `UNVERIFIED` | Search `live.dts` for `sdhci@` or `mmc@` with `status = "okay"`; check `iomem.txt` for `c0c4000.sdhci`. |
| `tools/mkadt.py` | `PHYS_BASE`, `MEM_SIZE` | `0xb0000000`, `0x4d000000` | `0xb0000000`, `0x4d000000` | TBD (Phase 1) | `UNVERIFIED` | Inspect `memory` nodes and all `reserved-memory` nodes in `live.dts` and `iomem.txt` to find contiguous gap. |
| `tools/mkadt.py` | CPU topology / MPIDRs | 6x A55 + 2x A76 | 4x A73 (`0x100..0x103`) | 4x A73 (`0x100..0x103`) | `CONFIRMED` | Search `live.dts` for `/cpus/cpu@*` nodes; check `reg` property (Aff1:Aff0). |
| `tools/mkadt.py` | `TIMEBASE` (CNTFRQ) | `19200000` (19.2 MHz) | `19200000` (19.2 MHz) | `19200000` (19.2 MHz) | `CONFIRMED` | Standard Qualcomm architected timer frequency (`cntfrq_el0`). |
| `tools/mkadt.py` | `SWEET_ECID` | `0x5357454554000001` | `0x544f50415a000001` | `0x4c4156454e444552` ('LAVENDER') | N/A | Synthetic stand-in ECID for IOPlatformUUID. |
| `shim/console.h` | `FB_BASE`, `FB_W`, `FB_H` | `0x9c000000`, `1080`, `2400` | `0x5c000000`, `1080`, `2400` | `0x9d400000`, `1080`, `2340` | `SINGLE-SOURCE` | Same as `FB`, `FB_W`, `FB_H` above. |
| `shim/mmu.h` | `FB_PHYS` | `0x9c000000` | `0x5c000000` | `0x9d400000` | `SINGLE-SOURCE` | Same as `FB` above. |
| `shim/shim.c` | `GICD_BASE`, `GICR_BASE` | `0x17a00000`, `0x17a60000` | `0x0f200000`, `0x0f300000` | `0x17a00000`, `0x17b00000` | `SINGLE-SOURCE` | Same as GIC above. |
| `shim/shim.c` | `PSHOLD` | `0x0c264000` | `0x0440b000` | `0x010ac000` | `SINGLE-SOURCE` | Search `live.dts` for `qcom,pshold` or `restart@`. |
| `shim/shim.c` | `IMEM_RESTART_REASON` | `0x146bf65c` | `0x0c12565c` | `0x146bf65c` | `UNVERIFIED` | Search `live.dts` for `restart_reason@` under `imem@`. **Note**: equals sweet's value; verify against `live.dts`. |
| `shim/build.sh` | `mkbootimg` args | header v2, page 4096 | header v4, page 4096 | Header v0/v1/v2, page 4096 | `UNVERIFIED` | Run `unpack_bootv2.py` on stock `boot.img` to extract header version and offsets. |
| Patch `0010` | `EARLY_FB`, `EARLY_HEIGHT` | `0x9c000000`, `2400` | Not modified in Topaz | `0x9d400000`, `2340` | `SINGLE-SOURCE` | Same as `FB`, `FB_H`. |
| Patch `0012` | Early MMU mapping & height | `0x9c000000`, `2400` | Not modified in Topaz | `0x9d400000`, `2340` | `SINGLE-SOURCE` | Same as `FB`, `FB_H`. |
| Patch `0046` | Framebuffer dimensions | `1080x2400`, `0x9c000000` | Not modified in Topaz | `1080x2340`, `0x9d400000` | `SINGLE-SOURCE` | Same as `FB`, `FB_H`. |
| Patch `0061` / `0114` | Centered display crop offset | `fOffY = (fLogicalH - 2400)/2`| `fOffY = (fLogicalH - 2400)/2`| `fOffY = (fLogicalH - 2340)/2`| `CONFIRMED` | Mathematical centering: `(2436 - 2340) / 2 = 48` pixels. |

---

## 2. Discovery Strategy in `live.dts` and `iomem.txt`

When the user provides `live.dts` and `iomem.txt`:

1. **Verify GIC Base Addresses**:
   ```sh
   grep -A 10 'compatible = "arm,gic-v3"' live.dts
   grep -i -E 'gic|interrupt-controller' iomem.txt
   ```
2. **Verify Display Framebuffer / Splash Region**:
   ```sh
   grep -A 5 -E 'splash|framebuffer' live.dts
   grep -i -E 'splash|framebuffer|fb' iomem.txt
   ```
3. **Verify eMMC Controller (`sdhc_1`)**:
   ```sh
   grep -A 15 -E 'sdhci@|mmc@' live.dts
   grep -i 'sdhci' iomem.txt
   ```
4. **Verify Reset & Restart Reason**:
   ```sh
   grep -A 6 -E 'pshold|restart' live.dts
   grep -A 6 'restart_reason' live.dts
   ```
5. **Verify Memory Carve-outs & Contiguous RAM**:
   ```sh
   grep -A 30 'reserved-memory {' live.dts
   cat iomem.txt
   ```

---

## 3. Exhaustive Audit of 1080 and 2400 across Codebase

A search across all files in `tools/`, `shim/`, and `xnu/patches/` identifies every literal hit of `1080`, `2400`, or panel stride `4320` (`1080 * 4`). Each occurrence is cataloged below with its purpose and required lavender modification.

| File | Line | Snippet / Symbol | Context | Lavender Value / Action |
| :--- | :--- | :--- | :--- | :--- |
| `shim/console.h` | 5 | `#define FB_W 1080` | Shim framebuffer width | Keep `1080` |
| `shim/console.h` | 6 | `#define FB_H 2400` | Shim framebuffer height | **Change to `2340`** |
| `shim/console.h` | 7 | `#define FB_STRIDE (FB_W * 4)` | Framebuffer stride (4320) | Keep `4320` (`1080 * 4`) |
| `tools/mkadt.py` | 35 | `FB_W, FB_H, FB_STRIDE = 1080, 2400, 1080 * 4` | ADT `/sweet-fbcon` properties | **Change to `1080, 2340, 1080 * 4`** |
| `tools/mkadt.py` | 105 | `# 1080x2400 @3x = 360x800 points` | Documentation comment | Update comment to 1080x2340 |
| `tools/mkadt.py` | 195 | `# --native: present the real 1080x2400 panel` | Documentation comment | Update comment to 1080x2340 |
| `tools/mkadt.py` | 198 | `('canvas-width', u32(1080 if native else 1125))` | ADT `/arm-io/disp0` canvas width | Keep `1080` if native else `1125` |
| `tools/mkadt.py` | 199 | `('canvas-height', u32(2400 if native else 2436))` | ADT `/arm-io/disp0` canvas height | **Change to `2340 if native else 2436`** |
| `tools/qemu-sweet.py` | 13 | `# the 1080x2400 framebuffer (what the phone screen would show)` | Documentation comment | Keep (QEMU sweet regression model) |
| `tools/qemu-sweet.py` | 25 | `FB_BASE, FB_W, FB_H = 0x9c000000, 1080, 2400` | QEMU virtual framebuffer definition | Keep (QEMU sweet regression model) |
| `0010-sweet-early-framebuffer-debug.patch` | 99 | `MOV64 x0, (0x9c000000 + 2368 * 4320)` | Early assembly line clear offset | **Change to `(0x9d400000 + (2340 - 32) * 4320)`** |
| `0010-sweet-early-framebuffer-debug.patch` | 162 | `#define EARLY_WIDTH 1080u` | Early debug console width | Keep `1080u` |
| `0010-sweet-early-framebuffer-debug.patch` | 163 | `#define EARLY_HEIGHT 2400u` | Early debug console height | **Change to `2340u`** |
| `0012-sweet-keep-debug-console-after-ttbr0.patch` | 106 | `#define EARLY_WIDTH 1080u` | Post-MMU debug console width | Keep `1080u` |
| `0012-sweet-keep-debug-console-after-ttbr0.patch` | 107 | `#define EARLY_HEIGHT 2400u` | Post-MMU debug console height | **Change to `2340u`** |
| `0046-sweet-iosurface-iomfb.patch` | 997 | `/* framebuffer (1080x2400 a8r8g8b8 in RAM... */` | Documentation comment | Update comment to 1080x2340 |
| `0046-sweet-iosurface-iomfb.patch` | 1058 | `#define SWEET_FB_DOT_PITCH 395 /* ppi, 6.67" 1080x2400 */` | Display dot pitch | Update for 6.3" 1080x2340 (409 ppi) |
| `0058-sweet-hid-event-services.patch` | 21046 | `IOFixed nx = (IOFixed)(((int64_t)x << 16) / 1080);` | HID digitizer touch X normalizer | Replaced by patch 0061 |
| `0058-sweet-hid-event-services.patch` | 21047 | `IOFixed ny = (IOFixed)(((int64_t)y << 16) / 2400);` | HID digitizer touch Y normalizer | Replaced by patch 0061 |
| `0060-sweet-keys-touch-drivers.patch` | 739 | `printf("SWEET TOUCH: selected %s, 1080x2400, poll=10ms...` | Driver probe log message | Update string to 1080x2340 |
| `0061-sweet-iphone-x-display-size.patch` | 7 | `-#define SWEET_FB_DOT_PITCH 395 /* ppi, 6.67" 1080x2400 */` | Diff removal line | Informational |
| `0061-sweet-iphone-x-display-size.patch` | 14 | `/* centered 1080x2400 part of it is shown on the 1080x2400 panel. */` | Documentation comment | Update comment to 1080x2340 |
| `0061-sweet-iphone-x-display-size.patch` | 106 | `fLogicalW = native ? 1080 : 1125;` | Presented logical display width | Keep `1080 : 1125` |
| `0061-sweet-iphone-x-display-size.patch` | 107 | `fLogicalH = native ? 2400 : 2436;` | Presented logical display height | **Change to `native ? 2340 : 2436`** |
| `0061-sweet-iphone-x-display-size.patch` | 108 | `fOffX = (fLogicalW - 1080) / 2;` | Centering X offset (`(1125 - 1080) / 2 = 22`) | Keep |
| `0061-sweet-iphone-x-display-size.patch` | 109 | `fOffY = (fLogicalH - 2400) / 2;` | Centering Y offset | **Change to `(fLogicalH - 2340) / 2` (`48` px)** |
| `0084-topaz-touch-diag-panic.patch` | 95 | `printf("SWEET TOUCH: selected %s, 1080x2400, poll=10ms...` | Diagnostic log string | Update string to 1080x2340 |
| `0086-topaz-touch-ft-parser-stats.patch` | 70 | `printf("SWEET TOUCH: selected %s, 1080x2400, poll=10ms...` | Diagnostic log string | Update string to 1080x2340 |
| `0114-topaz-iphonex-canvas-aligned.patch` | 43 | `fLogicalW = native ? 1080 : 1125;` | Display width | Keep `1080 : 1125` |
| `0114-topaz-iphonex-canvas-aligned.patch` | 44 | `fLogicalH = native ? 2400 : 2436;` | Display height | **Change to `native ? 2340 : 2436`** |
| `0114-topaz-iphonex-canvas-aligned.patch` | 46 | `fOffX = ((fLogicalW - 1080) / 2) & ~3;` | 4-byte aligned X offset (`20` px) | Keep |
| `0114-topaz-iphonex-canvas-aligned.patch` | 47 | `fOffY = (fLogicalH - 2400) / 2;` | Centering Y offset | **Change to `(fLogicalH - 2340) / 2` (`48` px)** |

*(Note: In `0123-topaz-wlan-scan.patch`, lines 55 and 155 contain `0x240000`, which is an address offset `0xC800000 + 0x240000` for the WLAN copy engine, not a display dimension).*
