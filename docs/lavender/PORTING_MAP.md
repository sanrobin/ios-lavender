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
| Patch `0010` | `EARLY_FB`, `EARLY_HEIGHT` | `0x9c000000`, `2400` | Not modified in Topaz | Value from `HARDWARE_MAP.md` | `SINGLE-SOURCE` | Same as `FB`, `FB_H`. |
| Patch `0012` | Early MMU mapping & height | `0x9c000000`, `2400` | Not modified in Topaz | Value from `HARDWARE_MAP.md` | `SINGLE-SOURCE` | Same as `FB`, `FB_H`. |
| Patch `0046` | Framebuffer dimensions | `1080x2400`, `0x9c000000` | Not modified in Topaz | Value from `HARDWARE_MAP.md` | `SINGLE-SOURCE` | Same as `FB`, `FB_H`. |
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

## 3. Comprehensive Audit of Dimension Numbers and Symbols

### Search Methodology
The audit searched across `tools/`, `shim/`, and `xnu/patches/` using the following exact commands so the results can be checked and reproduced:

1. **Decimal literals** (`1080`, `2400`, `2436`, `1125`, `4320`):
   ```sh
   git grep -n -i -E "\b(1080|2400|2436|1125|4320)\b" -- tools/ shim/ xnu/patches/
   git grep -n -i "1080" -- tools/ shim/ xnu/patches/
   git grep -n -i "2400" -- tools/ shim/ xnu/patches/
   git grep -n -i "2436" -- tools/ shim/ xnu/patches/
   git grep -n -i "1125" -- tools/ shim/ xnu/patches/
   git grep -n -i "4320" -- tools/ shim/ xnu/patches/
   ```
2. **Hexadecimal literals** (`0x438`, `0x960`, `0x924`, `0x10E0`/`0x10e0`, `0x465`, `0x984`):
   ```sh
   git grep -n -i -E "0x0*438|0x0*960|0x0*924|0x0*10e0|0x0*465|0x0*984" -- tools/ shim/ xnu/patches/
   ```
3. **Symbols & dimension constants** (`FB_STRIDE`, `FB_W`, `FB_H`, `EARLY_HEIGHT`, `EARLY_WIDTH`, `EARLY_STRIDE`, `fLogicalH`, `fLogicalW`, `fOffY`, `fOffX`, `SWEET_FB_LOGICAL_W`, `SWEET_FB_LOGICAL_H`, `SWEET_FB_DOT_PITCH`, `fDotPitch`, `stride`, `rowbytes`):
   ```sh
   git grep -n -E "\b(FB_STRIDE|FB_W|FB_H|EARLY_HEIGHT|EARLY_WIDTH|EARLY_STRIDE|fLogicalH|fLogicalW|fOffY|fOffX|SWEET_FB_LOGICAL_W|SWEET_FB_LOGICAL_H|SWEET_FB_DOT_PITCH)\b" -- tools/ shim/ xnu/patches/
   git grep -n -i "dot_pitch" -- tools/ shim/ xnu/patches/
   git grep -n -i -E "stride|rowbytes" -- tools/ shim/ xnu/patches/
   ```
4. **Framebuffer & splash base addresses** (`0x9c000000`, `0x5c000000`):
   ```sh
   git grep -n -i -E "0x9c000000|0x5c000000" -- tools/ shim/ xnu/patches/
   ```

### Audit Results

| File | Line | Symbol / Literal Match | Old Context & Value | Lavender Replacement / Action |
| :--- | :--- | :--- | :--- | :--- |
| `shim/console.h` | 4 | `FB_BASE`, `0x5c000000` | `#define FB_BASE 0x5c000000UL /* cont_splash_region */` | **Change to `0x9d400000UL`** (or from `HARDWARE_MAP.md`) |
| `shim/console.h` | 5 | `FB_W`, `1080` | `#define FB_W 1080` | Keep `1080` (panel width from `HARDWARE_MAP.md`) |
| `shim/console.h` | 6 | `FB_H`, `2400` | `#define FB_H 2400` | **Change to `2340`** (from `HARDWARE_MAP.md`) |
| `shim/console.h` | 7 | `FB_STRIDE`, `4320` | `#define FB_STRIDE (FB_W * 4)` (4320) | Keep `(FB_W * 4)` (`4320` stride from `HARDWARE_MAP.md`) |
| `shim/mmu.h` | 4 | `FB_PHYS`, `0x5c000000` | `#define FB_PHYS 0x5c000000UL` | **Change to `0x9d400000UL`** (or from `HARDWARE_MAP.md`) |
| `shim/console.c` | 20 | `FB_H` | `for (int y = 0; y < FB_H; y++)` | Inherits `FB_H` (`2340`) |
| `shim/console.c` | 21 | `FB_STRIDE` | `con_fb + y * (FB_STRIDE / 4)` | Inherits `FB_STRIDE` (`4320`) |
| `shim/console.c` | 22 | `FB_W` | `for (int x = 0; x < FB_W; x++)` | Inherits `FB_W` (`1080`) |
| `shim/console.c` | 35 | `FB_W`, `FB_H` | `if (x0 + CH_W > FB_W \|\| y0 + CH_H > FB_H)` | Inherits `FB_W`, `FB_H` |
| `shim/console.c` | 41 | `FB_STRIDE` | `con_fb + ... * (FB_STRIDE / 4)` | Inherits `FB_STRIDE` (`4320`) |
| `shim/host_test.c` | 5 | `FB_H`, `FB_STRIDE` | `static uint32_t host_fb[FB_H * FB_STRIDE / 4];` | Inherits `FB_H`, `FB_STRIDE` |
| `shim/host_test.c` | 17 | `0x96000010` | `con_hex("ESR", 0x96000010);` | Hex hit (`0x960` prefix): ESR syndrome test value (no change) |
| `shim/host_test.c` | 19, 20 | `FB_W`, `FB_H` | `fprintf(f, "P6 %d %d 255\n", FB_W, FB_H)` | Inherits `FB_W`, `FB_H` |
| `shim/loader.c` | 167 | `FB_STRIDE` | `ba->Video.v_rowBytes = FB_STRIDE;` | Inherits `FB_STRIDE` (`4320` from `HARDWARE_MAP.md`) |
| `shim/loader.c` | 168 | `FB_W` | `ba->Video.v_width = FB_W;` | Inherits `FB_W` (`1080` from `HARDWARE_MAP.md`) |
| `shim/loader.c` | 169 | `FB_H` | `ba->Video.v_height = FB_H;` | Inherits `FB_H` (`2340` from `HARDWARE_MAP.md`) |
| `tools/mkadt.py` | 33 | `FB`, `FB_SIZE`, `0x5c000000` | `FB, FB_SIZE = 0x5c000000, 0xf00000` | **Change to `0x9d400000, 0x2400000`** (or from `HARDWARE_MAP.md`) |
| `tools/mkadt.py` | 35 | `FB_W`, `FB_H`, `FB_STRIDE` | `FB_W, FB_H, FB_STRIDE = 1080, 2400, 1080 * 4` | **Change to `1080, 2340, 1080 * 4`** (from `HARDWARE_MAP.md`) |
| `tools/mkadt.py` | 105 | `1080`, `2400` | `# 1080x2400 @3x = 360x800 points` | Documentation comment: update to `1080x2340 @3x = 360x780 points` |
| `tools/mkadt.py` | 195 | `1080`, `2400` | `# --native: present the real 1080x2400 panel` | Documentation comment: update to `1080x2340` panel |
| `tools/mkadt.py` | 196 | `1125`, `2436` | `# sweetfb_native=1 with a 1125x2436 canvas makes` | Documentation comment: retain iPhone X canvas reference |
| `tools/mkadt.py` | 198 | `1080`, `1125` | `('canvas-width', u32(1080 if native else 1125))` | Keep `1080` native, `1125` iPhone X canvas |
| `tools/mkadt.py` | 199 | `2400`, `2436` | `('canvas-height', u32(2400 if native else 2436))`| **Change to `2340 if native else 2436`** (from `HARDWARE_MAP.md`) |
| `tools/mkadt.py` | 205 | `FB_W` | `('width', u32(FB_W))` | Inherits `FB_W` (`1080` from `HARDWARE_MAP.md`) |
| `tools/mkadt.py` | 206 | `FB_H` | `('height', u32(FB_H))` | Inherits `FB_H` (`2340` from `HARDWARE_MAP.md`) |
| `tools/mkadt.py` | 207 | `FB_STRIDE` | `('stride', u32(FB_STRIDE))` | Inherits `FB_STRIDE` (`4320` from `HARDWARE_MAP.md`) |
| `tools/qemu-sweet.py` | 10 | `0x9c000000` | `# ...maps the splash (0x9c000000)...` | Retain (QEMU sweet regression model) |
| `tools/qemu-sweet.py` | 13 | `1080`, `2400` | `# the 1080x2400 framebuffer` | Retain (QEMU sweet regression model) |
| `tools/qemu-sweet.py` | 25, 26 | `0x9c000000`, `1080`, `2400` | `FB_BASE, FB_W, FB_H = 0x9c000000, 1080, 2400` | Retain (QEMU sweet regression model) |
| `tools/qemu-sweet.py` | 50, 64-66, 70, 90-95, 202 | `FB_W`, `FB_H`, `FB_STRIDE` | Framebuffer memory dump, raw slice, and PNG export | Retain (QEMU sweet regression model) |
| `0010-early-fb` | 99 | `0x9c000000`, `2368`, `4320` | `MOV64 x0, (0x9c000000 + 2368 * 4320)` | **Change to `(FB_BASE + (2340 - 32) * 4320)`** = `(FB_BASE + 2308 * 4320)` (from `HARDWARE_MAP.md`) |
| `0010-early-fb` | 102 | `4320` | `mov x4, #4320` | Stride `4320` (`1080 * 4` from `HARDWARE_MAP.md`) |
| `0010-early-fb` | 131 | `0x9c000000` | `MOV64 x10, 0x9c000000` | **Change to `FB_BASE`** (from `HARDWARE_MAP.md`) |
| `0010-early-fb` | 161 | `0x9c000000` | `#define EARLY_FB ((volatile uint32_t *)(uintptr_t)0x9c000000)` | **Change to `FB_BASE`** (from `HARDWARE_MAP.md`) |
| `0010-early-fb` | 162 | `EARLY_WIDTH`, `1080` | `#define EARLY_WIDTH 1080u` | Keep `1080u` (from `HARDWARE_MAP.md`) |
| `0010-early-fb` | 163 | `EARLY_HEIGHT`, `2400` | `#define EARLY_HEIGHT 2400u` | **Change to `2340u`** (from `HARDWARE_MAP.md`) |
| `0010-early-fb` | 164 | `EARLY_STRIDE`, `4320` | `#define EARLY_STRIDE (4320u / 4)` | Keep `(4320u / 4)` (from `HARDWARE_MAP.md`) |
| `0010-early-fb` | 168 | `EARLY_HEIGHT` | `#define EARLY_ROWS ((EARLY_HEIGHT - 32u) / EARLY_CELL_H)` | Inherits `EARLY_HEIGHT` (`(2340 - 32) / 16 = 144` rows) |
| `0010-early-fb` | 169 | `EARLY_WIDTH` | `#define EARLY_COLS (EARLY_WIDTH / EARLY_CELL_W)` | Inherits `EARLY_WIDTH` (`1080 / 8 = 135` cols) |
| `0010-early-fb` | 181, 182, 214 | `EARLY_STRIDE`, `EARLY_WIDTH` | Buffer indexing lines | Inherits symbols |
| `0010-early-fb` | 242 | `EARLY_HEIGHT` | `for (unsigned int y = EARLY_HEIGHT - 32; y < EARLY_HEIGHT; y++)` | Inherits `EARLY_HEIGHT` (`2340u`) |
| `0012-keep-debug` | 26 | `0x9c000000` | `*slot = 0x9c000000ULL \| ARM_TTE_VALID \| ...` | **Change to `FB_BASE`** (from `HARDWARE_MAP.md`) |
| `0012-keep-debug` | 104 | `0x9c000000` | `static volatile uint32_t *early_fb = (volatile uint32_t *)(uintptr_t)0x9c000000;` | **Change to `FB_BASE`** (from `HARDWARE_MAP.md`) |
| `0012-keep-debug` | 106 | `EARLY_WIDTH`, `1080` | `#define EARLY_WIDTH 1080u` | Keep `1080u` (from `HARDWARE_MAP.md`) |
| `0012-keep-debug` | 107 | `EARLY_HEIGHT`, `2400` | `#define EARLY_HEIGHT 2400u` | **Change to `2340u`** (from `HARDWARE_MAP.md`) |
| `0012-keep-debug` | 108 | `EARLY_STRIDE`, `4320` | `#define EARLY_STRIDE (4320u / 4)` | Keep `(4320u / 4)` (from `HARDWARE_MAP.md`) |
| `0012-keep-debug` | 119 | `EARLY_HEIGHT` | `for (unsigned int y = EARLY_HEIGHT - 32; y < EARLY_HEIGHT; y++)` | Inherits `EARLY_HEIGHT` (`2340u`) |
| `0046-iosurface-iomfb` | 997 | `1080`, `2400` | `/* framebuffer (1080x2400 a8r8g8b8 in RAM... */` | Documentation comment: update to `1080x2340` |
| `0046-iosurface-iomfb` | 1058 | `SWEET_FB_DOT_PITCH`, `395` | `#define SWEET_FB_DOT_PITCH 395 /* ppi, 6.67" 1080x2400 */` | Superseded by 0061 (lavender 6.3" 1080x2340 is 409 ppi native, 458 in iPhone X mode) |
| `0046-iosurface-iomfb` | 1080, 1130-1133 | `fWidth`, `fHeight`, `fRowBytes` | Framebuffer geometry variables initialized from `video` boot-args | Dynamic from bootloader / `HARDWARE_MAP.md` |
| `0046-iosurface-iomfb` | 1410 | `SWEET_FB_DOT_PITCH` | `out[0] = SWEET_FB_DOT_PITCH;` | Superseded by 0061 |
| `0058-hid-event` | 21046 | `1080` | `IOFixed nx = (((int64_t)x << 16) / 1080);` | Superseded by 0061 |
| `0058-hid-event` | 21047 | `2400` | `IOFixed ny = (((int64_t)y << 16) / 2400);` | Superseded by 0061 |
| `0060-keys-touch` | 673, 675 | `0x0004380e` | `touch_wr(st.se, 0x260, 0x0004380eu);` | Hex hit (`0x438` substring): GENI packing register word, not a dimension (no change) |
| `0060-keys-touch` | 739 | `1080`, `2400` | `printf("SWEET TOUCH: selected %s, 1080x2400...` | Probe log message: update to `1080x2340` |
| `0061-display-size` | 7, 8 | `SWEET_FB_DOT_PITCH`, `395`, `458` | `-#define SWEET_FB_DOT_PITCH 395` / `+#define SWEET_FB_DOT_PITCH 458` | Keep `458` (iPhone X presentation mode) |
| `0061-display-size` | 13, 14 | `1125`, `2436`, `1080`, `2400` | `* presented as the iPhone X panel, 1125x2436 ... centered 1080x2400 part of it is shown on the 1080x2400 panel.` | Documentation comment: update to `1080x2340` |
| `0061-display-size` | 17 | `SWEET_FB_LOGICAL_W`, `1125` | `#define SWEET_FB_LOGICAL_W 1125` | Keep `1125` (iPhone X logical width) |
| `0061-display-size` | 18 | `SWEET_FB_LOGICAL_H`, `2436` | `#define SWEET_FB_LOGICAL_H 2436` | Keep `2436` (iPhone X logical height) |
| `0061-display-size` | 26 | `fLogicalW`, `fLogicalH` | `uint32_t fLogicalW, fLogicalH;` | Geometry struct members |
| `0061-display-size` | 27 | `fOffX`, `fOffY` | `int32_t fOffX, fOffY;` | Centering offset struct members |
| `0061-display-size` | 37-44 | `fLogicalW`, `fLogicalH`, `fOffX`, `fOffY` | Centering calculations in `SweetFramebuffer` constructor | Inherits logic; `fOffY` evaluates to `(2436 - 2340)/2 = 48` |
| `0061-display-size` | 85, 86 | `fLogicalW`, `fLogicalH` | `out[0] = fFB->fLogicalW; out[1] = fFB->fLogicalH;` | Dynamic from struct members |
| `0061-display-size` | 106 | `fLogicalW`, `1080`, `1125`| `fLogicalW = native ? 1080 : 1125;` | Keep `1080 : 1125` |
| `0061-display-size` | 107 | `fLogicalH`, `2400`, `2436`| `fLogicalH = native ? 2400 : 2436;` | **Change to `native ? 2340 : 2436`** |
| `0061-display-size` | 108 | `fOffX`, `1080` | `fOffX = (fLogicalW - 1080) / 2;` | `(1125 - 1080) / 2 = 22` (in native mode `0`) |
| `0061-display-size` | 109 | `fOffY`, `2400` | `fOffY = (fLogicalH - 2400) / 2;` | **Change to `(fLogicalH - 2340) / 2` (`48` px in X mode, `0` native)** |
| `0061-display-size` | 117, 118 | `1080`, `2400` | `- IOFixed nx = ... / 1080;` / `- IOFixed ny = ... / 2400;` | Context lines removed in 0061 |
| `0061-display-size` | 119-121 | `1125`, `2436`, `fOffX`, `fOffY`, `fLogicalW`, `fLogicalH` | `/* Panel pixels -> the presented 1125x2436 display ... */` / scaling math | Mathematical scaling via offsets and logical dimensions |
| `0063-geni-packing` | 266, 268 | `0x0004380e` | `- touch_wr(st.se, 0x260, 0x0004380eu);` | Hex hit (`0x438` substring): removed GENI packing word (no change) |
| `0071-touch-edge` | 20 | `fLogicalW`, `fLogicalH`, `fOffX`, `fOffY` | `int fLogicalW, fLogicalH, fOffX, fOffY;` | Geometry variables |
| `0084-touch-diag` | 95 | `1080`, `2400` | `printf("SWEET TOUCH: selected %s, 1080x2400...` | Diagnostic log string: update to `1080x2340` |
| `0086-touch-stats` | 70 | `1080`, `2400` | `printf("SWEET TOUCH: selected %s, 1080x2400...` | Diagnostic log string: update to `1080x2340` |
| `0092-direct-scanout`| 25-70, 136 | `stride`, `fBootStride`, `fScanStride` | MDP VIG0 stride configuration | Dynamic from hardware register `fVig0[0x24 / 4]` |
| `0092-direct-scanout`| 42 | `fLogicalW`, `fLogicalH` | `sweet_scanout_set_geometry(fWidth, fHeight, fLogicalW, fLogicalH);` | Dynamic from struct members |
| `0096-smooth-fade` | 30-125 | `stride`, `srcStride`, `fRowBytes` | Frame fade buffer stride handling | Dynamic |
| `0096-smooth-fade` | 39 | `fLogicalW`, `fLogicalH` | `sweet_scanout_set_geometry(fWidth, fHeight, fLogicalW, fLogicalH);` | Dynamic |
| `0097-unified-scanout`| 35-138 | `fBootStride`, `fRowBytes`, `v_rowbytes` | Scanout and console band stride calculations | Dynamic |
| `0097-unified-scanout`| 39 | `fLogicalW`, `fLogicalH` | `sweet_scanout_set_geometry(fWidth, fHeight, fLogicalW, fLogicalH);` | Dynamic |
| `0098-intf1-refresh` | 21, 22, 38 | `fScanStride`, `fBootStride` | INTF1 refresh diagnostic stride tracking | Dynamic |
| `0099-surface-batch` | 50, 53, 159 | `srcStride`, `fLastStride`, `v_rowbytes` | Framebuffer batch copy stride calculations | Dynamic |
| `0100-double-buffer` | 37-153 | `srcStride`, `fRowBytes` | Double buffer flip stride handling | Dynamic |
| `0100-double-buffer` | 45 | `fLogicalW`, `fLogicalH` | `sweet_scanout_set_geometry(fWidth, fHeight, fLogicalW, fLogicalH);` | Dynamic |
| `0102-copy-and-flip` | 35-103 | `srcStride`, `fRowBytes`, `v_rowbytes` | Direct copy and flip stride handling | Dynamic |
| `0103-copy-backbuf` | 19, 37, 44, 45 | `fBootStride`, `fRowBytes` | Copy path back buffer stride handling | Dynamic |
| `0104-dsi-brightness`| 24, 69, 70 | `srcStride`, `fScanStride` | DSI brightness control scan stride | Dynamic |
| `0107-dcache-clean` | 125, 134 | `fRowBytes`, `bytesPerRow` | Cache clean stride bounds | Dynamic |
| `0114-canvas-aligned` | 4 | `1125`, `2436` | `Subject: [PATCH] topaz-0114: present the iPhone X screen (1125x2436) again,` | Patch commit title |
| `0114-canvas-aligned` | 17, 18 | `SWEET_FB_LOGICAL_W`, `SWEET_FB_LOGICAL_H` | `fLogicalW = SWEET_FB_LOGICAL_W; fLogicalH = SWEET_FB_LOGICAL_H;` | Keep iPhone X logical size (`1125x2436`) |
| `0114-canvas-aligned` | 22 | `fOffX` | `fOffX = ((int32_t)(fLogicalW - fWidth) / 2) & ~3;` | 4-byte aligned X offset (`20` px) |
| `0114-canvas-aligned` | 23 | `fOffY` | `fOffY = (int32_t)(fLogicalH - fHeight) / 2;` | Centering Y offset |
| `0114-canvas-aligned` | 30-32 | `fLogicalW`, `fLogicalH`, `fOffX`, `fOffY` | `if (s->width == fLogicalW && s->height == fLogicalH) { ox = (uint32_t)fOffX; oy = (uint32_t)fOffY;` | Aligned offset application |
| `0114-canvas-aligned` | 43 | `fLogicalW`, `1080`, `1125`| `fLogicalW = native ? 1080 : 1125;` | Keep `1080 : 1125` |
| `0114-canvas-aligned` | 44 | `fLogicalH`, `2400`, `2436`| `fLogicalH = native ? 2400 : 2436;` | **Change to `native ? 2340 : 2436`** |
| `0114-canvas-aligned` | 46 | `fOffX`, `1080` | `fOffX = ((fLogicalW - 1080) / 2) & ~3;` | Aligned X offset (`20` px) |
| `0114-canvas-aligned` | 47 | `fOffY`, `2400` | `fOffY = (fLogicalH - 2400) / 2;` | **Change to `(fLogicalH - 2340) / 2` (`48` px)** |
| `0123-wlan-scan` | 55, 155 | `0x240000` | `#define CE_PA (0x0C800000ull + 0x240000)` | Hex hit (`2400` substring): WLAN copy engine PA offset, not a dimension (no change) |
