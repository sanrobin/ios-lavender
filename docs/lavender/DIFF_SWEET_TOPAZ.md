# Comprehensive Diff Analysis: ios-sweet vs ios-topaz

## 1. Overview & Lineage

- **Upstream Sweet Base**: `347e19018e3e4c0117635e9e444f73659b2ece53` (Redmi Note 10 Pro, SM7150, Kryo 470 = 6x Cortex-A55 + 2x Cortex-A76, UFS 2.2, 1080x2400 AMOLED).
- **Topaz Fork Base**: `HEAD` / `89451b8` on branch `topaz` (Redmi Note 12 4G, SM6225 khaje, Kryo 260 = 4x Cortex-A53 + 4x Cortex-A73, UFS 2.2, 1080x2400 AMOLED).
- **Scope of Delta**: 70 files modified, 13,232 lines added, 187 lines removed. Includes 60 new patches (`0080` to `0139`) applied on top of the original sweet patch series (`0001` to `0079`).

---

## 2. Categorization of Changes

### Group A: Board Constants (Hardware Mapping)

These files and patches re-target memory addresses, MMIO registers, and CPU topology from SM7150 (`sweet`) to SM6225 (`topaz`). For `lavender` (SDM660), each of these must be re-targeted again using values from `docs/lavender/HARDWARE_MAP.md`.

| File / Patch | Component / Symbol | Old Sweet Value (`347e190`) | Topaz Value (`HEAD`) | Lavender Action |
| :--- | :--- | :--- | :--- | :--- |
| `tools/mkadt.py` | `GICD`, `GICD_SIZE` | `0x17a00000`, `0x10000` | `0x0f200000`, `0x10000` | Set from `HARDWARE_MAP.md` |
| `tools/mkadt.py` | `GICR`, `GICR_SIZE` | `0x17a60000`, `0x100000` | `0x0f300000`, `0x100000` | Set from `HARDWARE_MAP.md` |
| `tools/mkadt.py` | `FB`, `FB_SIZE` | `0x9c000000`, `0xf00000` | `0x5c000000`, `0xf00000` | Set from `HARDWARE_MAP.md` |
| `tools/mkadt.py` | `FB_W`, `FB_H`, `STRIDE` | `1080`, `2400`, `4320` | `1080`, `2400`, `4320` | Change `FB_H` to `2340` |
| `tools/mkadt.py` | `UFS`, `UFS_SIZE` | `0x01d84000`, `0x3000` | `0x04804000`, `0x3000` | Replace with eMMC `sdhc_1` node |
| `tools/mkadt.py` | CPU topology loop | 8 cores: 6x A55 (`0x0-0x500`) + 2x A76 (`0x600-0x700`) | 4 cores: A73 (`0x100-0x103`), parks A53 | Keep 4x A73 (`0x100-0x103`) topology |
| `tools/mkadt.py` | `SWEET_ECID` | `0x5357454554000001` ('SWEET') | `0x544f50415a000001` ('TOPAZ') | Set synthetic ECID `LAVENDER` |
| `shim/console.h` | `FB_BASE`, `FB_W`, `FB_H` | `0x9c000000`, `1080`, `2400` | `0x5c000000`, `1080`, `2400` | Set from `HARDWARE_MAP.md` (`2340` height) |
| `shim/mmu.h` | `FB_PHYS` | `0x9c000000` | `0x5c000000` | Set from `HARDWARE_MAP.md` |
| `shim/shim.c` | `GICD_BASE`, `GICR_BASE` | `0x17a00000`, `0x17a60000` | `0x0f200000`, `0x0f300000` | Set from `HARDWARE_MAP.md` |
| `shim/shim.c` | `PSHOLD` | `0x0c264000` | `0x0440b000` | Set from `HARDWARE_MAP.md` |
| `shim/shim.c` | `IMEM_RESTART_REASON` | `0x146bf65c` | `0x0c12565c` | Set from `HARDWARE_MAP.md` (flagged: matches sweet) |
| `shim/build.sh` | `mkbootimg` format | boot.img v2 (Sweet ABL) | boot.img v4 (Topaz ABL) | Extract stock lavender boot header (v0/v1/v2) |
| `0080` | `SweetCPU.cpp` | Kryo 470 MPIDRs (`0x000..0x700`) | Kryo 260 MPIDRs (`0x0..0x3`, `0x100..0x103`) | Identical Kryo 260 core IDs |
| `0082` | `SweetCPU.cpp` | Boot CPU MPIDR `0x0` | Boot CPU MPIDR `0x100` (Gold cluster) | Identical Gold boot requirement |
| `0114` | `SweetFramebuffer.cpp` | Aligned crop `(fLogicalH - 2400) / 2` | Same | Adapt to `(fLogicalH - 2340) / 2` |

---

### Group B: Driver Rewrites (Peripherals)

These patches replace sweet-specific board drivers (such as SPMI PMIC keys, GENI I2C touch, and Qualcomm charging) with Topaz-specific implementations.

1. **Touchscreen**:
   - `0083-topaz-touch-ft5452.patch`: Replaces Sweet's Goodix GT9896 driver over GENI SE7 (`0x00a84000`) with FocalTech FT5452 over QUP0 SE2 (`0x04a88000`).
   - `0084-topaz-touch-diag-panic.patch`: Diagnostic panics on probe failure.
   - `0086-topaz-touch-ft-parser-stats.patch`: Packet parser handling Focaltech event slots.
   - `0087-topaz-touch-rcg-fix-keys.patch`: Fixes Root Clock Generator (RCG) offset (`0x1f3a8`) and 400kHz bus speed.
   - `0089`, `0090`: Diagnostics and release of empty contact frames (`0xff`).
   - *Lavender Delta*: Lavender uses BLSP QUP I2C (not GENI SE or QUP0 SE) and its touch IC must be identified from `live.dts` and vendor kernel source.
2. **Buttons & PMIC**:
   - `0087-topaz-touch-rcg-fix-keys.patch`: Topaz keys adaptation for PM6225 SPMI.
   - *Lavender Delta*: Lavender uses PM660 + PM660L over SPMI (`0x0200f000`).
3. **Battery & Power Gauge**:
   - `0091-topaz-battery-gauge-charger.patch`: Battery gauge driver for SM5602 over QUP0 SE1.
   - *Lavender Delta*: Lavender uses PM660 fuel gauge (or discrete gauge).
4. **Display Scanout & Backlight**:
   - `0092-topaz-direct-mdp-scanout.patch`, `0093-topaz-scanout-contiguous-ram.patch`, `0097-topaz-unified-console-scanout.patch`: Direct Mobile Display Processor (MDP5/DPU) scanout bypasses CPU frame memcpy.
   - `0104-topaz-dsi-brightness.patch`, `0105-topaz-applearmbacklight.patch`, `0106-topaz-dcs-display-onoff.patch`, `0110-topaz-backlight-optin.patch`: DSI DCS commands (`0x51`, `0x28`, `0x29`) for panel brightness and sleep.
5. **Modem & Wi-Fi (Topaz-woa ports)**:
   - `0113`, `0115`-`0126`, `0129`-`0130`: Boots modem DSP firmware from `modem_a` via Peripheral Authentication Service (PAS), implements GLINK and QRTR, runs modem host services (`pd-mapper`, `tftp`, `rmtfs`), and implements WCN3988 Wi-Fi station.
   - *Lavender Delta*: Out of scope for initial boot bring-up.

---

### Group C: Bring-Up Fixes & Architecture Adaptations

These patches solve general architectural or subsystem incompatibilities between XNU/iOS userspace and Qualcomm ARMv8.0/v8.2 silicon.

1. **ARMv8.0 Architecture & LSE Instruction Emulation**:
   - `0081-topaz-armv8.0-no-lse-no-pan.patch`:
     - Compiles XNU for `-mcpu=cortex-a53` (dropping Apple M1 defaults).
     - Rewrites commpage `_pfz_trylock_and_enqueue/dequeue` to use `LDAXR`/`STXR` loops instead of ARMv8.1 `CASA`.
     - Adds userland LSE atomic instruction emulator (`handle_uncategorized` in `osfmk/arm64/sleh.c` calling `_sweet_lse_*` assembly helpers) to emulate `LDADD`, `LDCLR`, `LDEOR`, `LDSET`, `SWP`, `CAS`, and `LDAPR` for iOS binaries.
     - *Relevance to Lavender*: **MANDATORY**. SDM660 is ARMv8.0 (Kryo 260) and requires this exact emulation.
2. **CPU Cluster & 16KB Page Granule Handoff**:
   - `0082-topaz-boot-on-gold-cpu.patch`: Boot CPU is MPIDR `0x100`. Silver core CPU0 checks `ID_AA64MMFR0_EL1.TGran16`; finding it 0, it calls PSCI `CPU_ON` to start Gold core `0x100` and parks itself.
   - *Relevance to Lavender*: **MANDATORY**. Lavender also has Kryo 260 Silver lacking 16KB granule.
3. **Partition & Storage Safety**:
   - `0088-topaz-gpt-watchdog.patch`: LUN0 GPT watchdog thread verifies primary and backup GPT CRC every 10 seconds; panics if clobbered.
   - *Relevance to Lavender*: Adapted to lavender eMMC with strict `userdata`-only write fence.
4. **Display Buffer Coherency & Rendering**:
   - `0101-topaz-real-dcache-flush.patch`, `0107-topaz-local-dcache-clean.patch`, `0111-topaz-real-dcache-ops.patch`: Overrides Apple's coherent-I/O no-op `flush_dcache`/`clean_dcache` with real cache maintenance for display buffers.
   - `0096`, `0100`, `0102`, `0103`: Double buffering and tear-free flips at vsync.
5. **SweetSurface Emulation for CoreAnimation GL Renderer**:
   - `0131`-`0137`, `0139`: User client enhancements in `SweetSurface.cpp` allowing CoreAnimation's software OpenGL renderer to wrap client memory and publish surface addresses without crashes.
   - `0138`: Publishes an empty `IOAcceleratorES` service so backboardd does not stall for 30 seconds searching for a GPU.
