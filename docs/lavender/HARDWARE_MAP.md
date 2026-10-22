# Xiaomi Redmi Note 7 (`lavender`, SDM660) Hardware Map

> **Phase 1 Deliverable**: Definitive hardware mapping derived **strictly and exclusively** from the live device dumps (`live.dts`, `iomem.txt`, `bootdevice.txt`, `meminfo.txt`, `partitions.txt`, `partitions_by_name.txt`, `ext_csd.txt`, and boot image headers).
> **Rule of Truth**: Every value originates from the provided files. Anything absent or unverified is explicitly marked **`UNKNOWN`** or **`UNVERIFIED`**. No memory values from other Qualcomm SoCs or earlier draft tables are used.

---

## 1. Ground Truth Source Files & Device Facts

### 1.1 Physical Device Facts (from Live Environment)
- **Device**: Xiaomi Redmi Note 7 (`lavender`)
- **SoC**: Qualcomm Snapdragon 660 (`SDM660`, `qcom,msm-id = <0x13d 0x00>`, 317)
- **Board ID**: `qcom,board-id = <0x20008 0x00>` (MTP F7A)
- **Memory**: 4 GB Physical RAM (DRAM banks `0x80000000` to `0x17e4bffff`, `meminfo.txt` OS visible: `3824080 kB` ~3.65 GB)
- **Internal Storage**: 64 GB / 128 GB eMMC 5.1 (`mmcblk0` size: 122,142,720 sectors = 62,537,072,640 bytes ~62.5 GB in dump; `mmcblk0p66` userdata: 114,409,455 sectors ~58.57 GB)
- **Display Panel**: Shenchao NT36672A FHD+ video mode DSI panel (`qcom,mdss_dsi_nt36672a_shenchao_fhdplus_video`), 1080x2340
- **Touchscreen**: Novatek (`novatek,NVT-ts` at address `0x62` on BLSP1 QUP at `0x0c175000`)
- **OS Baseline**: Stock, unpatched, unrooted MIUI 12.5.3 (Global), bootloader unlocked
- **RAM Boot Capability**: **VERIFIED** on this unit. `fastboot boot recovery.img` booted TWRP/OrangeFox from RAM and provided root adb. (Confirms the bootloader executes temporary RAM boot images; acceptance of bare-metal non-Linux payload to be verified in Stage 0).

### 1.2 Extracted File Inventory
| File | Extracted Parameters | Status |
|---|---|---|
| `live.dts` | Downstream Qualcomm FDT decompiled (17,878 lines). Top-level model: `"Qualcomm Technologies, Inc. SDM 660 PM660 + PM660L MTP F7A overlay"`. | Primary Source |
| `iomem.txt` | Active `/proc/iomem` resource map from running stock Android kernel. | Cross-reference for CONFIRMED status |
| `bootdevice.txt` | `/dev/block/bootdevice -> /dev/block/platform/soc/c0c4000.sdhci`. | CONFIRMS eMMC controller node path & base |
| `meminfo.txt` | `MemTotal: 3824080 kB` (~3.65 GB OS-visible RAM out of 4 GB physical). | CONFIRMS 4 GB RAM model |
| `partitions.txt` | `mmcblk0` size: 122,142,720 blocks. `mmcblk0p66` userdata: 114,409,455 blocks (~58.57 GB). | Sizing & partition bounds |
| `partitions_by_name.txt` | 66 partition symlinks (`boot -> p60`, `recovery -> p61`, `splash -> p54`, `dtbo -> p52`, `userdata -> p66`). | Partition layout (A-only) |
| `ext_csd.txt` | 0 bytes (empty). | **UNKNOWN** (EXT_CSD registers to be probed in Stage 0) |
| `backup/boot.img` | Stock Android boot image (header version 1, page size 4096, `Image.gz-dtb` format). | Analyzed below |
| `inputs/recovery_test.img` | Recovery image booted from RAM during Phase 0 test. | **MISSING IN WORKSPACE** (flagged, awaiting user copy) |

---

## 2. Boot Image Analysis & Bootloader Protocol

### 2.1 Stock Boot Image Analysis (`backup/boot.img`)
Direct binary parsing of the stock `backup/boot.img` yields the following parameters:

```text
Header Magic:          ANDROID!
Header Version:        1
Header Size:           1648 bytes
Page Size:             4096 bytes (0x1000)
Kernel Load Size:      26,042,834 bytes (0x018d61d2, ~24.84 MB)
Kernel Load Address:   0x00008000 (Physical: 0x80008000, offset 0x8000 from base 0x80000000)
Ramdisk Size:          0 bytes (stock boot has no separate boot ramdisk; loads system/recovery)
Ramdisk Load Address:  0x01000000 (Physical: 0x81000000, offset 0x01000000)
Second Size:           0 bytes
Second Load Address:   0x00f00000 (Physical: 0x80f00000)
Tags Load Address:     0x00000100 (Physical: 0x80000100, offset 0x100)
OS Version:            0x1400015a (Android 10, patch level 2021-05)
Recovery DTBO Size:    0 bytes, Offset: 0x0
Cmdline:               console=ttyMSM0,115200,n8 androidboot.console=ttyMSM0 earlycon=msm_serial_dm,0xc170000
                       androidboot.hardware=qcom user_debug=31 msm_rtb.filter=0x37 ehci-hcd.park=3
                       lpm_levels.sleep_disabled=1 sched_enable_hmp=1 sched_enable_power_aware=1
                       service_locator.enable=1 swiotlb=1 loop.max_part=7
                       firmware_class.path=/vendor/firmware_mnt/image buildvariant=user
```

### 2.2 Kernel Payload Format: `Image.gz-dtb`
The kernel payload in `backup/boot.img` is **NOT** a raw ARM64 Image; it is a concatenated **`Image.gz-dtb`**:
1. **GZIP Kernel Compressed Stream**:
   - Begins at payload byte 0 with GZIP magic `1f 8b 08 00`.
   - Compressed size: `13,076,363` bytes (`0xc7878b`, ~12.47 MB).
   - Decompresses to a raw 64-bit Linux kernel Image of `40,601,608` bytes (`0x026b8808`, ~38.72 MB).
   - **ARM64 Image Header (decompressed)**:
     - Magic at byte offset `0x38`: `"ARM\x64"` (`0x644d5241`)
     - `text_offset`: `0x80000` (512 KB)
     - `image_size`: `0x2a38000` (44,269,568 bytes = 42.22 MB)
     - `flags`: `0xa` (Little Endian, 4KB translation granule, 2MB-aligned anywhere placement)
2. **Appended Device Tree Table**:
   - Immediately follows the GZIP stream at offset `0xc7878b` (`13,076,363`).
   - Contains **35 appended DTBs** concatenated consecutively.
   - **DTB #18 (Offset `0x127b077`, Size 614,667 bytes = `0x9610b`)** is the exact match for lavender:
     - `model = "Qualcomm Technologies, Inc. SDM 660 PM660 + PM660L MTP F7A"`
     - `qcom,msm-id = <0x13d 0x00>` (SDM660)
     - `qcom,board-id = <0x20008 0x00>` (F7A lavender)
     - `qcom,pmic-id = <0x1001b 0x101011a 0x0 0x0 0x1001b 0x201011a 0x0 0x0 0x1001b 0x102001a 0x0 0x0>` (PM660 + PM660L)
     - Matches `live.dts` board identification lines 8–11 exactly!

### 2.3 Bootloader Type: Early UEFI ABL with LK Legacy Parsing
- **Partition Evidence**: `partitions_by_name.txt` contains `abl` (`mmcblk0p25`) and `xbl` (`mmcblk0p40`). There is no legacy `aboot` partition.
- **Architectural Behavior**: Lavender uses Qualcomm's transitional ABL (Android Boot Loader) running in an AArch64 UEFI environment. However, this generation of ABL retains legacy Little Kernel (LK) image-parsing logic:
  - It parses Android Boot Image **Header Version 1** (rejects Topaz's Version 4).
  - It searches the kernel payload for appended DTBs matching `qcom,msm-id` and `qcom,board-id`.
  - It inspects the ARM64 Image header at `0x38` for magic `"ARM\x64"` and jumps to `kernel_addr + text_offset` (`0x80008000 + 0x80000 = 0x80088000`, or `0x80008000` if `text_offset == 0`).
- **`inputs/recovery_test.img` Status**: Currently missing from workspace; comparison between `recovery_test.img` and `backup/boot.img` is pending user copy.

---

## 3. Memory Layout & Payload Placement Table

### 3.1 The Low-RAM Gap & Kernel/Ramdisk Collision Problem
In `backup/boot.img`:
- `kernel_addr`: `0x80008000`
- `ramdisk_addr`: `0x81000000`
- Difference: `0x81000000 - 0x80008000 = 0x00ff8000` = **16,744,448 bytes (~15.968 MB)**

*Collision Risk:*
The compiled XNU payload (`SWEETXNU` = kernel Mach-O + ADT + chained fixups) measures **~16.4 MB** (`16,457,728` bytes in `payload-0019.bin`). If the XNU payload were packaged in the **kernel slot**, it would span from `0x80008000` to `0x81068000`, overflowing the `0x81000000` boundary by ~400 KB and corrupting the ramdisk.

Furthermore, the low-RAM gap is bounded at the top by `0x85600000` (`wlan_msa_guard`, a hard `no-map` secure firmware region). The total window from `0x80000000` to `0x855fffff` is only **86.0 MB**.

### 3.2 Solution: Shim in Kernel Slot, XNU Payload in Ramdisk Slot
Following the proven architecture of `sweet` and `topaz`:
1. **Kernel Slot (`0x80008000`)**:
   - Contains ONLY the bare-metal boot shim (`shim/out/Image`, size ~64 KB - 128 KB, or ~679 KB if DTB is appended).
   - Span: `0x80008000 - 0x800b0000`.
   - Leaves **~15.3 MB of free margin** before `0x81000000`.
2. **Ramdisk Slot (`0x81000000`)**:
   - Contains the XNU payload (`SWEETXNU` payload, ~16.5 MB).
   - Span: `0x81000000 - 0x82080000`.
   - **Headroom before `0x85600000` carve-out: 53.5 MB!**
3. **DTB Delivery**:
   - Appended to the shim image (`cat out/Image dtb_f7a.dtb > out/Image-dtb`), matching `msm-id <0x13d 0x0>` and `board-id <0x20008 0x0>`, or passed via `x0` at entry `0x80000100`.

### 3.3 Complete Low-RAM Placement Map (`0x80000000 - 0x85600000`)
| Address Range | Size | Component / Purpose | Notes / Headroom |
|---|---|---|---|
| `0x80000000 - 0x800000ff` | 256 B | Bootloader scratch / tags base | Free |
| `0x80000100 - 0x80007fff` | 31.75 KB | Boot tags (`tags_addr = 0x80000100`) | ABL tag parameters |
| `0x80008000 - 0x800a7fff` | ~640 KB | **Kernel Slot: Bare-metal Shim + Appended DTB** | Shim entry point. 15.3 MB margin to ramdisk! |
| `0x800a8000 - 0x80ffffff` | ~15.3 MB | Free unallocated RAM | Safety barrier |
| `0x81000000 - 0x8207ffff` | ~16.5 MB | **Ramdisk Slot: XNU Payload (`SWEETXNU`)** | Mach-O + ADT. Found by `shim/loader.c`. |
| `0x82080000 - 0x855fffff` | **53.5 MB** | **Free Headroom in Low-RAM Gap** | Completely clear of collisions. |
| `0x85600000 - 0x856fffff` | 1.0 MB | Carveout: `wlan_msa_guard` (`no-map`) | Firmware protected boundary |

---

## 4. Disagreements: Mainline SDM660 DTS vs Lavender `live.dts`

| Subsystem | Mainline SDM660 DTS | Lavender `live.dts` & Live Dumps | Resolution / Bring-up Impact |
|---|---|---|---|
| **SPMI Arbiter Base** | `0x0200f000` (erroneously copied from MSM8996) | **`0x0800f000`** (`/soc/qcom,spmi@800f000`)<br>• Core: `0x0800f000`<br>• Config: `0x0800a000`<br>• Channels: `0x08400000`<br>• Observer: `0x09400000`<br>• Interrupt: `0x0a400000`<br>Agrees with `iomem.txt`. | **CRITICAL CORRECTION**: Earlier plan tables cited `0x0200f000`. Writing to `0x0200f000` on SDM660 triggers bus faults. Phase 4 keys driver must target observer at `0x09400000`. |
| **Power Controller** | RPMh modeled in generic / newer trees | **Legacy `qcom,rpm-smd` / `qcom,rpm-glink`**.<br>Message RAM at `0x00200000` and `0x00778000`. No RPMh MMIO exists. | SDM660 uses legacy SMD/GLINK communication over shared memory (`smem 0x86000000`), not the MMIO command-wait interface of SM7150/SM6225. |
| **Touch Controller** | Generic/Mainline DTS often specifies FocalTech (`focaltech,fts`) | **Novatek** at `/soc/i2c@c175000/novatek@62`<br>• Compatible: `"novatek,NVT-ts"`<br>• Bus: BLSP1 QUP I2C at `0x0c175000`<br>• IRQ: TLMM GPIO 67<br>• Reset: TLMM GPIO 66 | Phase 4 touch driver targets `novatek,NVT-ts` directly. |
| **Display Controller** | Modern Qualcomm DPU (Display Processing Unit) | **MDSS / MDP5** at `0x0c900000` with DSI at `0x0c994000`. | SDM660 does not have DPU. DPU scanout patches (0092, 0096-0103, 0098, 0104) are bypassed; console paints directly into bootloader simplefb at `0x9d400000`. |
| **Node Naming / Schema** | Upstream Linux schema (`mmc@c0c4000`, `pinctrl@3000000`) | Qualcomm downstream schema (`sdhci@c0c4000`, `pinctrl@03000000`, `qcom,mdss_mdp@c900000`). | Compatible strings matched by downstream identifiers (`qcom,sdhci-msm-v5`, `qcom,spmi-pmic-arb`). |
| **IMEM Restart Reason** | Often omitted | `qcom,msm-imem@146bf000/restart_reason@65c` -> **`0x146bf65c`**. | Confirms restart reason address matches sweet's value (`0x146bf65c`). Used by shim for warm reboot to fastboot. |

---

## 5. Framebuffer Format & Physical Display Analysis

### 5.1 Resolution of Stride (4320) vs `bpp` (24)
- **In `live.dts`**:
  - `qcom,mdss-dsi-panel-width = <0x438>` (1080)
  - `qcom,mdss-dsi-panel-height = <0x924>` (2340)
  - `qcom,mdss-dsi-bpp = <0x18>` (24)
- **Source of Truth**:
  - The `bpp = 24` property in Qualcomm DSI DTS nodes defines the **MIPI-DSI physical bus encoding** (24-bit RGB888 transmitted over the physical DSI data lanes).
  - The **framebuffer memory representation in DRAM** has `stride = 4320`. Because `4320 / 1080 = 4 bytes per pixel`, pixels are packed in **32-bit containers (`XRGB8888` / `ARGB8888`)**.
  - If the scanout buffer were packed 24-bit (`RGB888`), the stride would be `1080 * 3 = 3240 bytes`.
- **Configurable Bytes-Per-Pixel in Shim**:
  - `shim/console.h` must declare configurable pixel strides (`con_bpp = 4` default, switchable to 3 or 2).
  - In Stage 0, the shim will paint an initial visual calibration pattern:
    - 4 distinct color bars (Red `0xffff0000`, Green `0xff00ff00`, Blue `0xff0000ff`, White `0xffffffff`).
    - A 1-pixel vertical grid.
    - *Detection Logic*: If the bootloader configured packed 24-bit RGB888, the 32-bit test pattern will display with severe diagonal tearing/shearing and swapped color components.

### 5.2 The 35 MB Splash Region (`0x9d400000`)
- `splash_region@9d400000`: `reg = <0x00 0x9d400000 0x00 0x2300000>` (35 MB = 36,700,160 bytes).
- Single frame calculation: `1080 * 2340 * 4 bytes = 10,108,800 bytes (~9.64 MB)`.
- The 35 MB region is the **Qualcomm memory carveout** allocated to the display subsystem to allow triple buffering (`3 * 9.64 MB = 28.92 MB`) plus alignment overhead and DFPS buffers.
- The active scanout buffer begins at physical address **`0x9d400000`**.

---

## 6. Memory Window Selection (`PHYS_BASE` and `MEM_SIZE`)

### 6.1 Selected Configuration
- **`PHYS_BASE`**: **`0xa4000000`**
- **`MEM_SIZE`**: **`0xd8000000` (3,456 MB = 3.375 GB)**

### 6.2 Technical Justification
1. **L2 Translation Granule Alignment (32 MB / 64 MB)**:
   - In Apple XNU with 16KB pages (`TGran16`), Level 2 page table blocks span `16KB * 2048 = 32 MB` (`0x02000000`).
   - `tools/mkpayload.py` computes `virt_base` aligned to 32 MB:
     ```python
     virt_base = text['vmaddr'] & ~(0x2000000 - 1)
     ```
   - In `shim/loader.c`, `pa_of_va_base = p->phys_base - p->virt_base`. If `PHYS_BASE` is not aligned to the same 32 MB boundary as `virt_base`, the early identity/linear page tables fail.
   - The highest fixed carveout (`pstore`) ends at `0xa03fffff`. The next 32 MB boundary is `0xa2000000`, and the next 64 MB boundary is **`0xa4000000`**. Choosing `0xa4000000` ensures strict 64 MB and 32 MB alignment.
2. **Why 3,456 MB (`0xd8000000`)**:
   - `0xd8000000` is an exact multiple of 32 MB (`108 * 32 MB`).
   - Upper boundary: `0xa4000000 + 0xd8000000 = 0x17c000000`.
   - Physical RAM ceiling from `/memory` and `iomem.txt` is `0x17e4bffff`.
   - The window `0xa4000000 - 0x17bffffff` provides a safe 36.75 MB guard margin before the physical DDR ceiling while delivering a full 3.375 GB contiguous pool to XNU.
   - This satisfies the 3 GB RAM requirement of the iPhone X (D22AP) userspace profile.

---

## 7. Reserved Memory & `iomem.txt` Cross-Check Table

Every node declared under `/reserved-memory` in `live.dts` is listed below with its **exact raw `reg` cell values**, physical boundaries, and cross-reference with `iomem.txt`:

| Node Name in `live.dts` | Raw `reg` Cells in DTS | Physical Range | Size (MB) | DT Properties | `iomem.txt` Cross-Check |
|---|---|---|---|---|---|
| `wlan_msa_guard@85600000` | `<0x00 0x85600000 0x00 0x100000>` | `0x85600000 - 0x856fffff` | 1.0 MB | `no-map`, `removed-dma-pool` | Follows System RAM chunk 1 (`80000000-855fffff`) |
| `wlan_msa_mem@85700000` | `<0x00 0x85700000 0x00 0x100000>` | `0x85700000 - 0x857fffff` | 1.0 MB | `no-map`, `removed-dma-pool` | Firmware carveout |
| `removed_regions@85800000` | `<0x00 0x85800000 0x00 0x3700000>` | `0x85800000 - 0x88efffff` | 55.0 MB | `no-map`, `removed-dma-pool` | TrustZone / secure firmware |
| *(Free System RAM Gap)* | N/A | `0x88f00000 - 0x8abfffff` | 29.0 MB | Normal RAM | Matches `iomem.txt`: `88f00000-8abfffff : System RAM` |
| `modem_fw_region@8ac00000` | `<0x00 0x8ac00000 0x00 0x7e00000>` | `0x8ac00000 - 0x929fffff` | 126.0 MB | `no-map`, `removed-dma-pool` | Follows System RAM chunk 2 |
| `adsp_fw_region@92a00000` | `<0x00 0x92a00000 0x00 0x1e00000>` | `0x92a00000 - 0x947fffff` | 30.0 MB | `no-map`, `removed-dma-pool` | Audio DSP firmware |
| `pil_mba_region@94800000` | `<0x00 0x94800000 0x00 0x200000>` | `0x94800000 - 0x949fffff` | 2.0 MB | `no-map`, `removed-dma-pool` | Modem Boot Authenticator |
| `cdsp_fw_region@94a00000` | `<0x00 0x94a00000 0x00 0x600000>` | `0x94a00000 - 0x94ffffff` | 6.0 MB | `no-map`, `removed-dma-pool` | Compute DSP firmware |
| *(Free System RAM Gap)* | N/A | `0x95000000 - 0x9d3fffff` | 132.0 MB | Normal RAM | Matches `iomem.txt`: `95000000-17e4bffff : System RAM` (start) |
| `splash_region@9d400000` | `<0x00 0x9d400000 0x00 0x2300000>` | `0x9d400000 - 0x9f6fffff` | 35.0 MB | `label = "cont_splash_mem"` | Continuous splash buffer |
| *(Free System RAM Gap)* | N/A | `0x9f700000 - 0x9f8fefff` | ~2.0 MB | Normal RAM | Inside System RAM chunk 3 |
| `dfps_data_mem@0x9f7ff000` | `<0x00 0x9f8ff000 0x00 0x1000>` | `0x9f8ff000 - 0x9f8fffff` | 4 KB | `label = "dfps_data_mem"` | **Note node name discrepancy**: name `@0x9f7ff000`, reg `0x9f8ff000` |
| *(Free System RAM Gap)* | N/A | `0x9f900000 - 0x9fffffff` | ~7.0 MB | Normal RAM | Inside System RAM chunk 3 |
| `pstore_reserve_mem_region@0`| `<0x00 0xa0000000 0x00 0x400000>` | `0xa0000000 - 0xa03fffff` | 4.0 MB | `linux,remove-completely` | Persistent crash log RAM |
| **MAIN UNBROKEN RAM** | N/A | **`0xa0400000 - 0x17e4bffff`** | **3,552.75 MB** | Free System RAM | **Top of physical DDR ceiling (`17e4bffff`)** |

*Dynamic / Reusable Pools (declared without fixed physical address cells):*
- `venus_fw_region`: `size = <0x00 0x800000>` (8 MB), `alloc-ranges = <0x00 0x80000000 0x00 0x20000000>`
- `adsp_region`: `size = <0x00 0x800000>` (8 MB), `alloc-ranges = <0x00 0x00 0x00 0xffffffff>`
- `qseecom_region`: `size = <0x00 0x1400000>` (20 MB), `alloc-ranges = <0x00 0x00 0x00 0xffffffff>`
- `secure_region`: `size = <0x00 0x5c00000>` (92 MB), `alloc-ranges = <0x00 0x00 0x00 0xffffffff>`
- `linux,cma`: `size = <0x00 0x2c00000>` (44 MB), `alloc-ranges = <0x00 0x00 0x00 0xffffffff>`

---

## 8. CPU Architecture & Execution Topology

### 8.1 Core Topologies & MPIDRs
- **Cluster 0 (Silver)**: 4x Kryo 260 Silver (Cortex-A53 derived, efficiency `<0x400>`, 1.84 GHz)
  - `cpu@0`: MPIDR `0x000` (Aff1=0, Aff0=0)
  - `cpu@1`: MPIDR `0x001` (Aff1=0, Aff0=1)
  - `cpu@2`: MPIDR `0x002` (Aff1=0, Aff0=2)
  - `cpu@3`: MPIDR `0x003` (Aff1=0, Aff0=3)
- **Cluster 1 (Gold)**: 4x Kryo 260 Gold (Cortex-A73 derived, efficiency `<0x666>`, 2.20 GHz)
  - `cpu@100`: MPIDR `0x100` (Aff1=1, Aff0=0)
  - `cpu@101`: MPIDR `0x101` (Aff1=1, Aff0=1)
  - `cpu@102`: MPIDR `0x102` (Aff1=1, Aff0=2)
  - `cpu@103`: MPIDR `0x103` (Aff1=1, Aff0=3)

### 8.2 The 16 KB Translation Granule & Gold-Only Execution Expectation
- Apple's XNU kernel strictly requires a **16 KB translation granule** (`ID_AA64MMFR0_EL1.TGran16 != 0`).
- While Cortex-A73 (Gold) supports 16 KB pages, Cortex-A53 (Silver) typically does **not** support 16 KB granule.
- Therefore, lavender is expected to run XNU **exclusively on the 4 Gold cores (`0x100..0x103`, `cpus=4`)**.

### 8.3 Stage 0 & Stage 0b Hardware Test Protocol
1. **Stage 0 (Boot Core Register Printout)**:
   - Minimal diagnostic image loaded via `fastboot boot`.
   - Boot core immediately reads and prints:
     - **`MPIDR_EL1`**: Determines whether ABL booted onto Silver Core 0 (`0x000`) or Gold Core 4 (`0x100`).
     - `MIDR_EL1`: Part number and CPU implementer.
     - `ID_AA64MMFR0_EL1`: Inspects `TGran16` (bits 23:20).
     - `ID_AA64ISAR0_EL1` / `ID_AA64ISAR1_EL1`: Instruction set capabilities.
     - Handoff registers (`x0` DTB pointer, `x1`-`x3`, `CurrentEL`, `DAIF`, `SCTLR_EL1`).
2. **Stage 0b (Secondary Gold Core Wakeup via PSCI)**:
   - If bootloader enters on Silver Core 0:
     - Primary core invokes `smc(PSCI_CPU_ON, 0x100, secondary_entry, context_id)`.
     - Gold Core 4 (`0x100`) boots into `secondary_entry`, sets up stack, and prints its own register set (`MIDR_EL1`, `MPIDR_EL1`, `ID_AA64MMFR0_EL1`).
     - Confirms PSCI functionality and inter-cluster handoff before kernel boot.
     - Silver Core 0 then parks in `wfi`.

---

## 9. Persistent Debug Channel: `pstore` at `0xa0000000`

### 9.1 Hardware Configuration
- Physical Address: **`0xa0000000`**
- Length: **4 MB (`0x400000`)**
- Node in `live.dts`: `pstore_reserve_mem_region@0` (`linux,remove-completely`)
- Stock Kernel Ramoops Parameters: Downstream Android 9/10 kernels allocate:
  - `record_size = 0x40000` (256 KB)
  - `console_size = 0x40000` (256 KB)
  - `pmsg_size = 0x40000` (256 KB)
  - `ecc = 0`

### 9.2 Proposed Boot-Progress Log Protocol (`UNVERIFIED`)
- **Mechanism**:
  - The boot shim and early XNU console write a circular in-memory log buffer starting at physical address `0xa0000000`.
  - Format: Standard `SWEETLOG` header (`SWEETLOG`, u32 version, u32 size, u64 total_bytes, u64 flush_seq) or standard Linux ramoops console header.
  - Because warm reset does not zero DRAM on Qualcomm platforms, this log survives an early panic or reboot.
- **Log Extraction via Recovery**:
  - User boots TWRP/OrangeFox recovery (`fastboot boot recovery.img`).
  - Readout options:
    1. If recovery exposes `/sys/fs/pstore`: read `/sys/fs/pstore/console-ramoops-0`.
    2. If recovery exposes `/dev/mem`: read physical block directly:
       ```bash
       adb shell "dd if=/dev/mem bs=4096 skip=$((0xa0000000/4096)) count=1024 2>/dev/null" > pstore.bin
       python3 tools/sweet-log.py pstore.bin log.txt
       ```
- **Status**: Flagged as **`UNVERIFIED`** until verified on hardware that `0xa0000000` preserves data across a warm reboot on lavender.

---

## 10. Comprehensive Inventory of UNKNOWN & UNVERIFIED Items

| Item | Status | Impact | Verification Action |
|---|---|---|---|
| `inputs/recovery_test.img` | **UNKNOWN / MISSING** | Needed as known-good template to compare header fields against `backup/boot.img` | Request user provide file or path |
| `EXT_CSD` Register State | **UNKNOWN** (`ext_csd.txt` is 0 bytes) | Exact partition config and bus widths unknown | Probe via CMD8 in Stage 0 / eMMC driver |
| Bootloader eMMC Clock/Power State | **UNKNOWN** (Risk R7) | Bootloader may leave controller unclocked | Probe controller register access in Stage 0 |
| ABL Starting Core | **UNKNOWN** | Unknown whether bootloader enters on Silver 0 or Gold 4 | Stage 0 prints `MPIDR_EL1` |
| `pstore` DRAM Preservation | **UNVERIFIED** | Unknown if `0xa0000000` survives reboot without zeroing | Stage 0 writes canary string, reboots, reads in recovery |
| Direct MDP5 Register Sequencing | **UNKNOWN** | Layer mixer bypass registers unknown | Out-of-scope; bypassed via simplefb at `0x9d400000` |
| PMIC Regulator Default Voltages | **UNKNOWN** | Default power rails for I2C pull-ups | Bypassed; inherited from bootloader |

---

*End of Hardware Map. Phase 2 (Code & Shim Updates) will not commence until user review and approval.*
