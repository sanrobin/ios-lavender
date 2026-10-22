# Gap Analysis: Xiaomi Redmi Note 7 (`lavender`, SDM660) vs `sweet` / `topaz`

This document details the architectural and peripheral differences between `lavender` (SDM660) and the reference devices `sweet` (SM7150) and `topaz` (SM6225), highlighting which gaps were already solved by `topaz` and which require new bring-up.

---

## 1. Subsystem Gap Breakdown

### 1. Storage: eMMC 5.1 vs UFS 2.2
- **Sweet / Topaz**: Both devices use Universal Flash Storage (UFS 2.2) speaking JEDEC UFSHCI (protocol over SCSI/UPIU). Sweet uses `0x01d84000`, Topaz uses `0x04804000`. Both re-use the UTRL descriptor list left active by the bootloader.
- **Lavender**: Uses **eMMC 5.1** (`mmcblk0`) connected to Qualcomm's SDHCI host controller (`sdhc_1` at `0x0c0c4000`, `qcom,sdhci-msm-v5`).
- **Status in Topaz**: **NOT SOLVED**. Topaz is a UFS device.
- **Lavender Requirement**: Requires a new eMMC driver (`sweet_emmc.c`) speaking SDHCI / eMMC command protocols (CMD0, CMD1, CMD2, CMD3, CMD9, CMD7, CMD16, CMD17, CMD18).
- **Partition Layout Delta**: Sweet and Topaz have A/B partitioning spread across UFS LUNs (LUN0 for userdata, LUN4 for bootloader/firmware). Lavender is an **A-only** single eMMC device (`mmcblk0`) holding a single GPT table. There are no LUNs.

### 2. CPU Architecture & 16KB Page Granule
- **Sweet**: Kryo 470 (ARMv8.2-A, 6x Cortex-A55 + 2x Cortex-A76). Supports 16KB granule across all cores natively.
- **Topaz**: Kryo 260 (ARMv8.0-A, 4x Cortex-A53 Silver + 4x Cortex-A73 Gold). Cortex-A53 lacks 16KB page granule (`ID_AA64MMFR0_EL1.TGran16 == 0`); Cortex-A73 supports it. Also lacks ARMv8.1 LSE atomics and LDAPR.
- **Lavender**: Kryo 260 (ARMv8.0-A, 4x Cortex-A53 Silver + 4x Cortex-A73 Gold). Exactly identical core types and limitations as Topaz!
- **Status in Topaz**: **SOLVED**.
  - Patch `0081`: Emulates LSE atomics (`CASA`, `LDADD`, etc.) and `LDAPR` in `handle_uncategorized` for iOS binaries; builds kernel with `-mcpu=cortex-a53`.
  - Patch `0082` & `shim/shim.c`: The boot shim starts on Silver CPU0, tests `TGran16`, calls PSCI `CPU_ON` to boot Gold core `0x100`, and parks Silver in `wfi`. Gold core `0x100` boots XNU.
- **Lavender Requirement**: Re-use Topaz's PSCI handoff and patch `0081` without structural changes.

### 3. Power Management: Legacy RPM vs RPMh
- **Sweet / Topaz**: Use Qualcomm's modern **RPMh** (Resource Power Manager Hardened) with Resource System Controller (RSC) and Command DB MMIO. Topaz adapted RPMh requests for regulator voting.
- **Lavender**: Uses Qualcomm's older **Legacy RPM** architecture. The application processor communicates with the RPM firmware over Shared Memory (SMD / GLINK) messaging channels, not MMIO registers.
- **Status in Topaz**: **NOT SOLVED** (Topaz uses RPMh).
- **Lavender Strategy**:
  1. Bootloader handoff: Xiaomi ABL already powers on panel, backlight, eMMC, and core rails.
  2. For early boot (Phases 1-3), rely strictly on bootloader-initialized power states.
  3. For Phase 4 (touch supply rails), identify the regulator rail in `live.dts` and build a minimal RPM SMD command voter.

### 4. Low-Speed Peripherals: BLSP QUP vs GENI SE
- **Sweet**: Uses Qualcomm **GENI** (Generic Interface) Serial Engine blocks for I2C/SPI/UART (e.g., GENI SE7 for touch at `0x00a84000`).
- **Topaz**: Also uses Qualcomm **GENI** (e.g., QUP0 SE2 for FT5452 at `0x04a88000`).
- **Lavender**: Uses Qualcomm's legacy **BLSP QUP** (Business Low-Speed Peripheral / Qualcomm Universal Peripheral, v2.2.1) blocks: BLSP1 (`0x0c170000` block) and BLSP2 (`0x0c1b0000` block).
- **Status in Topaz**: **NOT SOLVED** (Topaz uses GENI).
- **Lavender Requirement**: The touch driver in Phase 4 must speak BLSP QUP FIFO protocols rather than GENI SE FIFO packing.

### 5. PMIC & Hardware Buttons: PM660 vs PM6150/PM6225
- **Sweet**: PM6150 + PM6150L over SPMI (`0x0c440000`).
- **Topaz**: PM6225 over SPMI (`0x04440000`).
- **Lavender**: PM660 + PM660L over SPMI (`0x0200f000`).
- **Status in Topaz**: Partially analogous. Both use Qualcomm SPMI arbiter v5.
- **Lavender Requirement**: Update SPMI slave IDs and PON (Power-On) peripheral offsets for PM660 in Phase 4.

### 6. Display Dimensions: 1080x2340 vs 1080x2400
- **Sweet / Topaz**: Native 1080x2400 panels. Topaz centers 1080x2400 within the 1125x2436 iPhone X canvas (`fOffY = (2436 - 2400) / 2 = 18` px).
- **Lavender**: Native **1080x2340** panel (19.5:9 aspect ratio, 6.3" LCD).
- **Status in Topaz**: **NOT SOLVED** (hardcoded to 2400).
- **Lavender Requirement**:
  - Update `FB_H = 2340` in `shim/console.h`, `mkadt.py`, and early framebuffer patches `0010`, `0012`, `0046`.
  - Adjust canvas centering offset in patch `0114`: `fOffY = (2436 - 2340) / 2 = 48` pixels.

### 7. Android Boot Header & Image Packing
- **Sweet**: Shipped with Android 11 -> uses boot image header **v2**.
- **Topaz**: Shipped with Android 13/HyperOS -> uses boot image header **v4** with `vendor_boot`. Topaz ABL dropped the v4 ramdisk, requiring payload appending directly to the kernel Image after `_end`.
- **Lavender**: Shipped originally with Android 9 (Pie) / Android 10 (Q) -> uses boot image header **v0** or **v1** (or **v2** on later MIUI builds) with 4096-byte page size.
- **Lavender Strategy**: Unpack stock `boot.img` with `tools/unpack_bootv2.py` to confirm exact header version and payload loading behavior.

---

## 2. Display Hardware Architecture & Patch Classification

### Hardware Differences: Qualcomm MDP5 vs DPU / SDE
A fundamental hardware gap between SDM660 (`lavender`) and the reference platforms (`sweet` / `topaz`) is the display controller architecture:

- **Redmi Note 7 (`lavender`, SDM660)**: Features Qualcomm **MDP5** (Mobile Display Processor v5, specifically MDP5 v1.16/v1.17; Linux driver `drivers/gpu/drm/msm/disp/mdp5/`). The MDSS top-level block is at `0x0c900000`, the MDP core at `0x0c901000`, and DSI_0 at `0x0c994000`. MDP5 uses a Shared Memory Pool (SMP) architecture for pipe buffer allocation and distinct register layouts for source formatting, stride, and control flushes.
- **Redmi Note 10 Pro (`sweet`, SM7150)**: Features Qualcomm **DPU 5.x** (Display Processing Unit / Snapdragon Display Engine; Linux driver `drivers/gpu/drm/msm/disp/dpu1/`) at `0x0ae00000`.
- **Redmi Note 12 4G (`topaz`, SM6225)**: Features Qualcomm **DPU 6.x** (`qcom,sm6115-dpu`) at `0x05e00000`, with SSPP `VIG0` at `0x05e05000`, `CTL0` at `0x05e02000`, `INTF1` at `0x05e6b000`, and `DSI0` at `0x05e94000`.

Later Topaz patches (`0092`, `0096`–`0103`, `0104`) directly programmed the SM6225 DPU and DSI controller MMIO registers to eliminate memory copying by flipping the hardware scanout address (`fVig0[0x14 / 4] = pa`). **These DPU register offsets and MMIO physical addresses are completely invalid on SDM660 MDP5 and will trigger immediate bus faults.**

### Lavender First Boot Strategy: SimpleFB Linear Memory Copy Only
For lavender first boot:
1. **Bootloader Handoff**: The Xiaomi ABL bootloader fully initializes the display hardware, programs the DSI clock and video mode timing, powers the panel and backlight, and leaves a linear RGB framebuffer in memory (`cont_splash_region`, typically at `0x9d400000`).
2. **Pure SimpleFB Copy Path**: The kernel will rely solely on the bootloader-initialized linear memory buffer via `ba->Video.v_baseAddr`. Userland frame swaps will be handled by software copy in `SweetFramebuffer.cpp` throttled to 10 Hz by the vsync timer (`0046`, `0056`, `0061`).
3. **Hardware Direct Scanout Disabled**: All direct-scanout DPU and DSI register manipulation patches are marked **DISABLED** for lavender first boot.

### Display Patch Classification

| Patch | Name / Subject | Classification | Code Evidence & Mechanism | Status for Lavender First Boot |
| :--- | :--- | :--- | :--- | :--- |
| **`0010`** | `sweet-early-framebuffer-debug` | **REQUIRED FOR FIRST BOOT** | Contains MMU-less assembly (`MOV64 x0, FB_BASE`) and early C font rendering directly into the physical splash buffer. Prints early boot characters before XNU VM initialization. | **ENABLED** (update `FB_BASE` & height to 2340) |
| **`0012`** | `sweet-keep-debug-console-after-ttbr0` | **REQUIRED FOR FIRST BOOT** | Creates an early 1:1 page table mapping for `FB_BASE` so kernel text output continues after switching to `TTBR0`. | **ENABLED** (update `FB_BASE` to `HARDWARE_MAP.md`) |
| **`0046`** | `sweet-iosurface-iomfb` | **REQUIRED FOR FIRST BOOT** | Instantiates `AppleCLCD` (IOMobileFramebuffer) and `IOCoreSurfaceRoot` (IOSurface) in IOKit. Matches boot-args video parameters (`v_baseAddr`, `v_width`, `v_height`, `v_rowBytes`) and performs software memcpy on frame swaps. Required for backboardd display detection. | **ENABLED** (pure simplefb copy mode) |
| **`0056`** | `sweet-10hz-panel-copy` | **REQUIRED FOR FIRST BOOT** | Throttles full-frame memory copies from 60 Hz to vsync timer intervals (default 10 Hz via `sweetfb_hz`). Without this, backboardd's 60 Hz swaps saturate single-core memory bandwidth (~600 MB/s memcpy) and starve CPU0 during data migration. | **ENABLED** |
| **`0061`** | `sweet-iphone-x-display-size` | **REQUIRED FOR FIRST BOOT** | Presents the display to userland as iPhone X (1125x2436 @3x, 375x812 pt) and centers the physical panel with offsets `fOffX`, `fOffY`. Without this, SpringBoard crashes immediately with `FBSDisplayMode cannot be configured as requested : infxinf@0x` and UIKit status bar crashes. | **ENABLED** (adjusted to `fOffY = 48` for 2340 height) |
| **`0079`** | `sweet-display-power` | **OPTIONAL** | Hooks `AppleCLCD::RequestPowerChange` to clear the framebuffer memory to black when display turns off. Not required for initial boot or console verification. | **OPTIONAL** |
| **`0092`** | `topaz-direct-mdp-scanout` | **OPTIONAL** | Maps SM6225 DPU registers `fVig0` (`0x05e05000`) and `fCtl0` (`0x05e02000`) to re-point hardware scanout to IOSurface buffers (`directPresent`). SDM660 lacks DPU; these MMIO addresses are invalid. | **DISABLED** (fallback simplefb copy path active) |
| **`0096`** | `topaz-smooth-fade` | **OPTIONAL** | Implements software fade-out by scanning out from temporary fade buffers via `fVig0`. Requires DPU scanout pointer. | **DISABLED** |
| **`0097`** | `topaz-unified-console-scanout` | **OPTIONAL** | Re-points `VIG0` hardware scanout directly to the kernel console buffer `fConsPhys`. Dependent on DPU `fVig0`. | **DISABLED** |
| **`0098`** | `topaz-intf1-refresh-diag` | **OPTIONAL** | Maps SM6225 INTF1 registers at `0x05e6b000` to poll hardware vsync counters. Diagnostic only; invalid on SDM660. | **DISABLED** |
| **`0099`** | `topaz-surface-inuse-console-batch` | **OPTIONAL** | Surface in-use tracking and console batching tied to DPU scanout state. | **DISABLED** |
| **`0100`** | `topaz-double-buffer-kernel-frames` | **OPTIONAL** | Double-buffered kernel frame flip via `fVig0` (`fFlipPhys`). Dependent on DPU direct scanout. | **DISABLED** |
| **`0102`** | `topaz-copy-and-flip` | **OPTIONAL** | Copy-and-flip engine managing front/back buffer flipping through `fVig0`. Dependent on DPU direct scanout. | **DISABLED** |
| **`0103`** | `topaz-copy-path-back-buffer` | **OPTIONAL** | Back-buffer tracking for copy path when direct scanout is active. Dependent on DPU scanout state. | **DISABLED** |
| **`0104`** | `topaz-dsi-brightness` | **OPTIONAL** | Directly programs SM6225 DSI_0 controller registers at `0x05e94000` with DCS 0x51 commands. Lavender DSI controller is at `0x0c994000` and backlight is already powered on by bootloader. | **DISABLED** |
| **`0114`** | `topaz-iphonex-canvas-aligned` | **REQUIRED FOR FIRST BOOT** (Geometry & Alignment) | 4-byte aligns `fOffX = ((fLogicalW - fWidth) / 2) & ~3 = 20` for 32-bit pixel stride alignment on centered iPhone X canvas. The centering and alignment logic is required for clean rendering, while the internal `directPresent` branches remain inactive when `fVig0 == NULL`. | **ENABLED** (geometry and stride alignment only) |
| **`0138`** | `topaz-empty-ioacceleratores` | **REQUIRED FOR FIRST BOOT** (Service Only) | Publishes a dummy `IOAcceleratorES` service so QuartzCore does not stall for 30 seconds at every `backboardd` start waiting for a GPU accelerator. Also contains an SM6225 `fIntf1` map at line 51 which must be disabled or guarded for SDM660. | **ENABLED** (`IOAcceleratorES` dummy service enabled; `fIntf1` MMIO map disabled) |

