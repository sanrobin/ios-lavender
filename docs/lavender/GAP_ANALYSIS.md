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
