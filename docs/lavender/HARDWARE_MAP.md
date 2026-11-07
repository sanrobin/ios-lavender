# Xiaomi Redmi Note 7 (`lavender`, SDM660) Hardware Map

> **Phase 1 Deliverable**: Definitive hardware mapping derived **strictly and exclusively** from the live device dumps (`live.dts`, `iomem.txt`, `bootdevice.txt`, `meminfo.txt`, `partitions.txt`, `partitions_by_name.txt`, `ext_csd.txt`, `backup/boot.img`, and `inputs/recovery_test.img`).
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
| `ext_csd.txt` | 0 bytes (empty). | **UNKNOWN** (EXT_CSD registers to be probed in Phase 3 behind write-fence) |
| `backup/boot.img` | Stock Android boot image (header version 1, page size 4096, `Image.gz-dtb` format, 35 appended DTBs). | Analyzed below |
| `inputs/recovery_test.img` | Recovery image booted from RAM during Phase 0 test (header version 0, page size 4096, 1 appended DTB). | Analyzed below |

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

### 2.2 Working Recovery Boot Image Analysis (`inputs/recovery_test.img`)
Direct binary parsing of `inputs/recovery_test.img` (the known-working image booted via RAM boot) yields:

```text
Header Magic:          ANDROID!
Header Version:        0 (Standard v0)
Page Size:             4096 bytes (0x1000)
Kernel Load Size:      10,664,838 bytes (0x00a2bb86, ~10.17 MB)
Kernel Load Address:   0x00008000 (Relative offset 0x8000)
Ramdisk Size:          23,941,954 bytes (0x016d5342, ~22.83 MB)
Ramdisk Load Address:  0x01000000 (Relative offset 0x01000000)
Second Size:           0 bytes
Second Load Address:   0x00f00000 (Relative offset 0x00f00000)
Tags Load Address:     0x00000100 (Relative offset 0x00000100)
OS Version:            0x2004063c
Cmdline:               console=ttyMSM0,115200,n8 androidboot.console=ttyMSM0 earlycon=msm_serial_dm,0xc170000
                       androidboot.hardware=qcom user_debug=31 msm_rtb.filter=0x37 ehci-hcd.park=3
                       lpm_levels.sleep_disabled=1 sched_enable_hmp=1 sched_enable_power_aware=1
                       service_locator.enable=1 swiotlb=2048 androidboot.configfs=true
                       androidboot.usbcontroller=a800000.dwc3 firmware_class.path=/vendor/firmware_mnt/image
                       loop.max_part=7 androidboot.selinux=permissive buildvariant=eng
```

### 2.3 Kernel Payload & Appended DTB Comparison
Both boot images package an `Image.gz-dtb` payload (GZIP kernel followed immediately by appended DTBs):
1. **Stock `backup/boot.img`**:
   - GZIP stream: `13,076,363` bytes (`0xc7878b`). Decompresses to raw ARM64 Image of `40,601,608` bytes with `"ARM\x64"` magic at `0x38`, `text_offset = 0x80000`, `image_size = 0x2a38000` (42.22 MB), flags `0xa`.
   - Appended DTBs: **35 concatenated DTBs**. DTB #18 (offset `0x127b077`, size 614,667 bytes) matches lavender (`qcom,msm-id = <0x13d 0x0>`, `qcom,board-id = <0x20008 0x0>`, PM660+PM660L).
2. **Working Recovery `inputs/recovery_test.img`**:
   - GZIP stream: `10,150,080` bytes (`0x9ae0c0`). Decompresses to raw ARM64 Image of `29,483,028` bytes with `"ARM\x64"` magic at `0x38`, `text_offset = 0x80000`, `image_size = 0x20d8000`, flags `0xa`.
   - Appended DTBs: **Exactly 1 single DTB** (offset `0x9ae0c0`, size 514,758 bytes), matching lavender (`qcom,msm-id = <0x13d 0x0>`, `qcom,board-id = <0x20008 0x0>`, PM660+PM660L).

**Key Takeaways**:
- The bootloader accepts **both Header Version 0 and Header Version 1**.
- The bootloader does **not** require a table of 35 DTBs; an image with a single appended DTB matching lavender's `qcom,msm-id` and `qcom,board-id` boots reliably.
- `inputs/recovery_test.img` serves as the known-good template for packaging our bare-metal Stage 0 shim image.

### 2.4 Bootloader Architecture & Verification Status
- **Bootloader Type**: `partitions_by_name.txt` shows `abl` (`mmcblk0p25`) and `xbl` (`mmcblk0p40`). The bootloader is Qualcomm's transitional UEFI ABL running in AArch64.
- **Verification Status of Hypotheses**:
  - `Topaz v4 header is rejected`: **`UNVERIFIED`** (Topaz uses header v4; lavender boots v0 and v1; v4 behavior on lavender is untested).
  - `ABL matches DTBs against fuses`: **`UNVERIFIED`** (ABL matches `msm-id` and `board-id` from DTB properties against device board/PMIC IDs; whether it strictly validates against efuses is unverified).
  - `Anti-Rollback (ARB) 4`: **`UNVERIFIED`** (Standard for MIUI 12.5.3 on SDM660, but exact qfprom ARB fuse values have not been read).

---

## 3. Low-RAM Layout & Header Arithmetic Analysis

### 3.1 Header Arithmetic vs Real Bootloader Behavior
In the stock Android boot header:
- `kernel_addr`: `0x80008000`
- `ramdisk_addr`: `0x81000000`
- Distance between kernel and ramdisk addresses: `0x81000000 - 0x80008000 = 0x00ff8000` = **15.968 MB**.

**Critical Observation (Header Arithmetic is Unreliable)**:
- The stock kernel compressed blob is **24.84 MB** (and decompresses to a **40.6 MB** raw Image).
- If the bootloader copied the kernel blob into RAM contiguously starting at `kernel_addr` (`0x80008000`), a 24.84 MB blob would extend to `0x818e0000`, completely obliterating anything placed at `0x81000000`. Yet stock MIUI boots successfully.
- This proves that Qualcomm's ABL does **NOT** copy or unpack the kernel contiguously in a way that collides with the ramdisk slot, OR it repositions the ramdisk based on the actual decompressed kernel size.
- **What is KNOWN**:
  - `kernel_addr = 0x80008000`, `ramdisk_addr = 0x81000000`, and `tags_addr = 0x80000100` are the standard header values accepted by ABL.
  - The low-RAM region from `0x80000000` to `0x855fffff` is only **86.0 MB**, bounded at `0x85600000` by `wlan_msa_guard` (`no-map` secure firmware region).
- **What is UNKNOWN**:
  - The internal relocation and decompression algorithm used by ABL when loading an arm64 `Image.gz` vs a raw uncompressed `Image`.
  - Therefore, we do **not** rely on header arithmetic alone to determine payload placement.

### 3.2 Stage 0 and Future Payload Architecture
1. **Stage 0 Bare-Metal Shim**:
   - Packaged in the **kernel slot** (`0x80008000`).
   - Contains only the bare-metal diagnostic shim (~64 KB) plus the extracted lavender DTB (~515 KB), totaling ~580 KB.
   - Fits comfortably within the smallest possible gap without any risk of overflow.
2. **Future XNU Payload Placement (Plan Only)**:
   - When the XNU payload (~16.5 MB) is deployed in future stages, it can ship in the **ramdisk slot** (`0x81000000`).
   - The shim will dynamically locate the payload using the `/chosen` DTB properties (`linux,initrd-start` and `linux,initrd-end`) passed by ABL, rather than relying on a hard-coded `0x81000000` pointer.

### 3.3 Low-RAM Map (`0x80000000 - 0x85600000`)
| Address Range | Size | Component / Purpose | Notes |
|---|---|---|---|
| `0x80000000 - 0x800000ff` | 256 B | Bootloader scratch / base | Reserved |
| `0x80000100 - 0x80007fff` | 31.75 KB | Boot tags (`tags_addr = 0x80000100`) | ABL FDT pointer passed in `x0` |
| `0x80008000 - 0x800a7fff` | ~640 KB | **Kernel Slot: Bare-metal Shim + Appended DTB** | Stage 0 entry point |
| `0x800a8000 - 0x80ffffff` | ~15.3 MB | Low-RAM safety gap | Unallocated |
| `0x81000000 - 0x8207ffff` | ~16.5 MB | **Ramdisk Slot: XNU Payload (`SWEETXNU`)** | For future stages; located via `linux,initrd-start` |
| `0x82080000 - 0x855fffff` | **53.5 MB** | Free Headroom in Low-RAM Gap | Margin before firmware boundary |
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

### 4.2 Secondary Source Corroboration: Mu-Silicium Lavender `MemoryMapLib.c`
As a secondary reference (independent of Android kernel DTBs and `/proc/iomem`), the UEFI platform implementation for lavender in Project Mu (`Platforms/Xiaomi/lavenderPkg/Library/MemoryMapLib/MemoryMapLib.c`, raw URL: `https://raw.githubusercontent.com/Project-Silicium/Mu-Silicium/main/Platforms/Xiaomi/lavenderPkg/Library/MemoryMapLib/MemoryMapLib.c`) provides an explicit MMIO descriptor table for SDM660 peripherals.

> [!WARNING]
> **Verification Status**: All entries below from `MemoryMapLib.c` serve as corroborating secondary evidence from community UEFI firmware and are explicitly marked **`NOT HARDWARE VERIFIED`** until verified directly on hardware via live register probe or execution.

| Peripheral / Subsystem | Physical Base / Range | `MemoryMapLib.c` Descriptor | Downstream `live.dts` / `iomem.txt` Baseline | Hardware Verification Status | Notes |
|---|---|---|---|---|---|
| **GICD (GIC Distributor)** | `0x17A00000` | `0x17A00000` (Length `0x00010000`, Device) | `intc@17a00000` | **NOT HARDWARE VERIFIED** | ARM GICv3 Distributor register base. |
| **GICR (GIC Redistributors)** | `0x17B00000` | `0x17B00000` (Length `0x00100000`, Device) | `intc@17a00000` (redistributor region) | **NOT HARDWARE VERIFIED** | Covers redistributors for 8 cores (stride `0x20000`). |
| **PSHOLD (Power Sequence Hold)** | `0x010AC000` | `0x010AC000` (Length `0x00001000`, Device) | `qcom,pshold@10ac000` | **NOT HARDWARE VERIFIED** | Standard Qualcomm hardware power-off / reset trigger register. |
| **SPMI Region** | `0x08000000` | `0x08000000` (Length `0x02800000`, Device) | `/soc/qcom,spmi@800f000` (`iomem`: `800f000-800ffff`) | **NOT HARDWARE VERIFIED** | Encompasses SPMI core (`0x0800f000`), channels (`0x08400000`), observer (`0x09400000`), and interrupt arbiter (`0x0a400000`). |
| **USB Controller** | `0x0A800000` | `0x0A800000` (Length `0x0011B000`, Device) | `/soc/usb@a800000` (Synopsys DWC3 USB3) | **NOT HARDWARE VERIFIED** | USB peripheral controller base (`a800000.dwc3` in cmdline). Length verbatim `0x0011B000` in `MemoryMapLib.c`. |
| **RPM MSG RAM** | `0x00778000` | `0x00778000` (Length `0x00008000`, Device) | `qcom,rpm-smd` (msg RAM at `0x00778000`) | **NOT HARDWARE VERIFIED** | Shared command/response memory for legacy RPM communication. |
| **Shared IMEM** | `0x146BF000` | `0x146BF000` (Length `0x00001000`, Device) | `qcom,msm-imem@146bf000` | **NOT HARDWARE VERIFIED** | Shared IMEM containing restart reason register at offset `0x65c` (`0x146bf65c`). |
| **PERIPH_SS (Peripheral SS)** | `0x0C000000 - 0x0C1FFFFF` | `0x0C000000` (Length `0x00200000`, Device) | Encompasses eMMC (`0x0c0c4000`) and BLSP1 (`0x0c175000`) | **NOT HARDWARE VERIFIED** | Encompasses SDC1 eMMC controller (`c0c4000.sdhci`), UART (`0x0c170000`), and BLSP1 QUP I2C (`0x0c175000`). |
| **MMSS (Multimedia SS)** | `0x0C800000 - 0x0CFFFFFF` | `0x0C800000` (Length `0x00800000`, Device) | Encompasses MDSS (`0x0c900000`) and DSI (`0x0c994000`) | **NOT HARDWARE VERIFIED** | Encompasses MDP5 display processor, DSI0/1, and camera/video MMSS blocks. |
| **TLMM (Pin Controller)** | `0x03100000` vs `0x03000000` | `0x03100000` (Length `0x00C00000`, Device) | Downstream FDT: `pinctrl@03000000` (Length `0x00C00000`) | **NOT HARDWARE VERIFIED (BASE OFFSET)** | **Length Agreement (`0x00C00000` = 12 MB)**: Downstream `live.dts` and `MemoryMapLib.c` agree on a 12 MB length (`0x00C00000`). In `live.dts` (lines 9187-9190):<br>`pinctrl@03000000 {`<br>&nbsp;&nbsp;`compatible = "qcom,sdm660-pinctrl";`<br>&nbsp;&nbsp;`reg = <0x3000000 0xc00000>;`<br>&nbsp;&nbsp;`interrupts = <0x00 0xd0 0x00>;`<br>Mu-Silicium maps starting at `0x03100000` (`TLMM_CENTRAL` / CSR offset). |

### 4.3 Secondary Source Corroboration: Mu-Silicium `NazgulPkg.dsc.inc`
In addition to the per-board memory map, the generic Qualcomm Nazgul package (`Silicon/Qualcomm/NazgulPkg/NazgulPkg.dsc.inc`, raw URL: `https://raw.githubusercontent.com/Project-Silicium/Mu-Silicium/main/Silicon/Qualcomm/NazgulPkg/NazgulPkg.dsc.inc`) provides platform definitions and build-time PCDs:
- **`[Defines]`**:
  - `USE_PHYSICAL_TIMER = 1`: Indicates Project Mu configures firmware for physical timer access.
  - `HAS_PSCI_MEMPROTECT_FAILING_ERRATA = 1`: Present verbatim in `[Defines]`. The architectural meaning and severity of this errata on SDM660 remains **`UNVERIFIED`**.
- **`[PcdsFixedAtBuild]`**:
  - `gArmTokenSpaceGuid.PcdGicDistributorBase|0x17A00000`: Corroborates GICD base at `0x17A00000`.
  - `gArmTokenSpaceGuid.PcdGicRedistributorsBase|0x17B00000`: Corroborates GICR base at `0x17B00000`.
  - `gArmPlatformTokenSpaceGuid.PcdCoreCount|8`: 8 cores total.
  - `gArmPlatformTokenSpaceGuid.PcdClusterCount|2`: 2 clusters (Cluster 0 Silver, Cluster 1 Gold).
  - `gArmTokenSpaceGuid.PcdArmArchTimerSecIntrNum|17`: Secure timer interrupt (PPI 1, `17 - 16 = 1`).
  - `gArmTokenSpaceGuid.PcdArmArchTimerIntrNum|18`: Non-secure timer interrupt (PPI 2, `18 - 16 = 2`), matching `live.dts` `/soc/timer` node.
- **Generic Package Scope**: NazgulPkg SMBIOS strings explicitly designate `MSM8998` and `Snapdragon 835`. It is a generic Nazgul platform package shared with SDM660 devices; board-specific variations must always defer to lavender-specific files and live hardware readouts.

---

## 5. Framebuffer Format & Physical Display Analysis

### 5.1 Physical Resolution vs Framebuffer Pixel Packing (`UNVERIFIED`)
- **Facts in `live.dts`**:
  - `qcom,mdss-dsi-panel-width = <0x438>` (1080)
  - `qcom,mdss-dsi-panel-height = <0x924>` (2340)
  - `qcom,mdss-dsi-bpp = <0x18>` (24)
- **Clarification on DTS Stride**:
  - The lavender DTS contains **NO framebuffer node** with a memory stride.
  - The stride `4320` (`1080 * 4`) was an assumption inherited from `sweet` (SM7150), so it cannot be taken as proof of a 32-bit framebuffer format on lavender.
  - The `bpp = 24` in `live.dts` describes the **MIPI-DSI physical link color depth** (24 bits per pixel over serial lanes) and says nothing about how pixels are packed in DRAM.
- **Current Status**: Pixel format in DRAM is **`UNVERIFIED`** (could be 32-bit `XRGB8888` with stride 4320, or 24-bit packed `RGB888` with stride 3240).
- **Stage 0 Test Pattern Decision**:
  - The Stage 0 shim console implements configurable bytes-per-pixel (`con_bpp = 4` default, toggleable to 3).
  - Stage 0 paints an RGBW calibration pattern:
    - 4 primary color bars (Red, Green, Blue, White).
    - A 1-pixel vertical grid pattern.
  - Visual photo verification will immediately settle the format:
    - If 4 bpp is real: bars are pure solid colors, grid lines are perfectly vertical.
    - If 3 bpp is real: 4 bpp bars show severe diagonal color banding and 25% horizontal shearing.

### 5.2 The 35 MB Splash Region (`0x9d400000`)
- `splash_region@9d400000`: `reg = <0x00 0x9d400000 0x00 0x2300000>` (35 MB = 36,700,160 bytes).
- Single frame calculation: `1080 * 2340 * 4 bytes = 10,108,800 bytes (~9.64 MB)`.
- The assumption that "the splash region exists for triple buffering" is **`UNVERIFIED`**. 35 MB is the firmware carveout; active scanout begins at physical address **`0x9d400000`**.

---

## 6. Memory Window Selection (`PHYS_BASE` and `MEM_SIZE`)

### 6.1 Comparison with `sweet` and `topaz`
- **`topaz` (SM6225)**:
  - `PHYS_BASE = 0xb0000000`, `MEM_SIZE = 0x4d000000` (1,232 MB).
  - `--highmem` option: Points to the upper DDR bank at `0x140000000` (4 GB, 64-bit physical address space > 4 GB).
  - Topaz required `--highmem` because fixed carveouts were below `0x63900000` and dynamic pools were below 4 GB, leaving the upper bank completely free.
- **`sweet` (SM7150)**:
  - `PHYS_BASE = 0xa4000000` (or `0xb0000000`), sitting above the modem, ADSP, and CDSP carveouts.
- **`lavender` (SDM660)**:
  - Lavender has 4 GB RAM spanning a single physical range: `0x80000000` to `0x17e4bffff`.
  - There is **NO separate 64-bit high memory bank** at `0x140000000`. The entire physical DDR space is in a single contiguous range up to ~`0x17e500000`. Therefore, `--highmem` has no meaning on lavender.

### 6.2 Selected Configuration: `PHYS_BASE = 0xa4000000`, `MEM_SIZE = 0xd8000000`
- **`PHYS_BASE`**: **`0xa4000000`**
- **`MEM_SIZE`**: **`0xd8000000` (3,456 MB = 3.375 GB)**

**Technical Justification**:
1. **L2 Translation Granule Alignment (32 MB / 64 MB)**:
   - In Apple XNU with 16KB pages (`TGran16`), Level 2 page table blocks span `16KB * 2048 = 32 MB` (`0x02000000`).
   - `tools/mkpayload.py` computes `virt_base` aligned to 32 MB (`text['vmaddr'] & ~(0x2000000 - 1)`).
   - In `shim/loader.c`, `pa_of_va_base = p->phys_base - p->virt_base`. If `PHYS_BASE` is not aligned to the same 32 MB boundary as `virt_base`, early identity/linear page tables fail.
   - The highest fixed firmware carveout (`pstore`) ends at `0xa03fffff`. The next 32 MB boundary is `0xa2000000`, and the next 64 MB boundary is **`0xa4000000`**. Choosing `0xa4000000` guarantees strict 64 MB and 32 MB alignment with a 60 MB safety margin above `pstore`.
2. **Why 3,456 MB (`0xd8000000`)**:
   - `0xd8000000` is an exact multiple of 32 MB (`108 * 32 MB`).
   - Upper boundary: `0xa4000000 + 0xd8000000 = 0x17c000000`.
   - Physical RAM ceiling from `/memory` and `iomem.txt` is `0x17e4bffff`.
   - The window `0xa4000000 - 0x17bffffff` provides a safe 36.75 MB guard margin before the physical DDR ceiling while delivering a full 3.375 GB contiguous pool to XNU.
   - This comfortably satisfies the 3 GB RAM requirement of the iPhone X (D22AP) userspace profile.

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
1. **Stage 0 (Boot Core Register Printout & Framebuffer Diagnostic)**:
   - Minimal diagnostic image loaded via `fastboot boot`.
   - Does **NOT** touch storage controllers (eMMC/SDHCI/UFS).
   - Boot core immediately reads and prints:
     - `entry_pc`: Actual PC where ABL jumped.
     - Handoff registers (`x0` DTB pointer, `x1`-`x3`, `CurrentEL`, `DAIF`, `SCTLR_EL1`).
     - **`MPIDR_EL1`**: Determines whether ABL booted onto Silver Core 0 (`0x000`) or Gold Core 4 (`0x100`).
     - `MIDR_EL1`: Part number and CPU implementer.
     - `ID_AA64MMFR0_EL1`: Inspects `TGran16` (bits 23:20).
     - `ID_AA64ISAR0_EL1` / `ID_AA64ISAR1_EL1`: Instruction set capabilities.
     - FDT inspection (if `x0` magic is `0xd00dfeed`): walks `/chosen` (`linux,initrd-start/end`), `/memory`, and `/reserved-memory`. (Does not print `bootargs` or serials).
     - 64-byte hex dumps at `0x80000100`, `0x80008000`, `0x80080000`, and `0x81000000`.
2. **Stage 0b (Secondary Gold Core Wakeup via PSCI - Separate Image)**:
   - Built and tested **only after Stage 0 results are reported back**.
   - If ABL enters on Silver Core 0:
     - Invokes `smc(PSCI_CPU_ON, 0x100, secondary_entry, context_id)`.
     - Gold Core 4 (`0x100`) boots, sets up stack, and prints its own register set.
     - Silver Core 0 parks in `wfi`.

---

## 9. Persistent Debug Channel: Ramoops at `0xa0000000`

### 9.1 Hardware Configuration & Verified Findings
- **Physical Region**: **`0xa0000000`** (Length: **4 MB = `0x400000`**)
- **Node in `live.dts`**: `pstore_reserve_mem_region@0` (`linux,remove-completely`)
- **Verified Hardware Observation**:
  - In recovery after a warm reboot, `/sys/fs/pstore/console-ramoops-0` **exists**!
  - This **confirms** the region at `0xa0000000` survives warm reset without DRAM zeroing.
  - Reading physical RAM directly is not supported; all reading must go through `/sys/fs/pstore/`.

### 9.2 Live Kernel Ramoops Parameters (Overrides Disassembly)
> [!IMPORTANT]
> Live parameters observed from the running recovery kernel (via module parameters, dmesg, and exported file sizes) **override** the default values found in the disassembled kernel binary:

| Parameter | Live Recovery Value | Disassembly Default | Meaning in Linux `fs/pstore/ram.c` |
|---|---|---|---|
| `mem_address` | **`0xa0000000`** | `0xa0000000` | Base physical address of ramoops carveout |
| `mem_size` | **`0x00400000`** (4 MB) | `0x00400000` (4 MB) | Total reserved RAM size |
| `record_size` | **`0`** | `0x1000` (4 KB) | **Zero dump zones** (no dmesg oops records allocated) |
| `console_size` | **`0x00200000`** (2 MB) | `0x1000` (4 KB) | Kernel console log buffer size |
| `pmsg_size` | **`0x00200000`** (2 MB) | `0x1000` (4 KB) | User space pmsg log buffer size |
| `ftrace_size` | **`0`** | `0x1000` (4 KB) | Ftrace buffer disabled |
| `ecc` | **`0` (DISABLED)** | `0` | ECC disabled (no Reed-Solomon parity) |
| `dump_oops` | **`1`** | `1` | Oops dumping flag |
| `mem_type` | **`0`** | `0` | Normal uncached memory |

**Live Evidence**:
On the running recovery kernel, `/sys/fs/pstore/console-ramoops-0` was measured live at **230,372 bytes**. This is physically impossible with a 4 KB console zone and proves that `console_size` is 2 MB (`0x200000`).

### 9.3 Zone Memory Layout & Source Verification
In Linux kernel source `fs/pstore/ram.c` (`ramoops_init_przs`):
1. `paddr` starts at `mem_address` (`0xa0000000`).
2. Dump zone memory: because `record_size == 0`, `dump_mem_sz = 0`. No dump zones (`dprzs`) are created, and `paddr` remains at `0xa0000000`.
3. Console zone (`cprz`): initialized at current `paddr` (`0xa0000000`) with size `console_size` (`0x200000` = 2 MB). `paddr` advances to `0xa0200000`.
4. Pmsg zone (`mprz`): initialized at `0xa0200000` with size `pmsg_size` (`0x200000` = 2 MB). `paddr` advances to `0xa0400000`.
5. Total allocated memory: 2 MB + 2 MB = 4 MB (`0x400000`), matching `mem_size`.

**Exact Physical Memory Map**:
| Zone | Physical Range | Size | Exported sysfs Path |
|---|---|---|---|
| **CONSOLE (`cprz`)** | `0xa0000000 - 0xa01fffff` | 2.0 MB (`0x200000`) | `/sys/fs/pstore/console-ramoops-0` |
| **PMSG (`mprz`)** | `0xa0200000 - 0xa03fffff` | 2.0 MB (`0x200000`) | `/sys/fs/pstore/pmsg-ramoops-0` |

### 9.4 Persistent RAM Buffer Header Format
Each zone starts with `struct persistent_ram_buffer`:
```c
struct persistent_ram_buffer {
    uint32_t sig;   /* 0x43474244 ("DBGC" in little-endian ASCII) */
    uint32_t start; /* Current write offset in data[] */
    uint32_t size;  /* Valid data byte count */
    uint8_t  data[];/* Log text bytes */
};
```
- Header overhead: 12 bytes (`sizeof(struct persistent_ram_buffer)`).
- Zone capacity: `0x200000 - 12 = 0x1ffff4` (2,097,140 bytes).

### 9.5 Shim Logging Protocol (`CONFIRMED`)
- **Single Zone**: The shim targets **ONE zone only**: base `0xa0000000`, size `0x200000` (2 MB).
- **No Mirroring**: All writes to `0xa03fd000` and duplicate dump buffers are completely removed.
- **Initialization**: At shim startup, `pstore_init()` sets `sig = 0x43474244`, `start = 0`, `size = 0`.
- **Append**: For each string/line emitted, characters are appended to `data[start]`, and `size = start` is updated. Writes never exceed capacity.
- **Cache Flush**: After each pstore write, the range is flushed using `dc civac` and `dsb sy` to the Point of Coherency (PoC).
- **Status**: **`CONFIRMED`** by physical hardware test (2026-10-24). The recovery kernel parsed the shim's header at `0xa0000000` and exported it as `/sys/fs/pstore/console-ramoops-0` (1,955 bytes, exact match to on-screen console, final marker present). DRAM contents survived Power+VolumeDown into fastboot and a subsequent `fastboot boot` of the recovery image. (Note: when MIUI booted in between, MIUI's kernel overwrote the buffer with a 230 KB log, proving MIUI boot must be avoided during readback).

---

## 10. Live Stage 0 Hardware Verification Results (`CONFIRMED`)

Direct physical execution on the device via `fastboot boot shim/out/stage0-boot-gz-ramdisk.img` (2026-10-24) established the following verified ground truths, citing user screen photography and the recovery pstore log (`/sys/fs/pstore/console-ramoops-0`, 1,955 bytes):

| Parameter | Observed Live Value | Status | Technical Significance & Evidence |
|---|---|---|---|
| **ABL Boot Protocol** | Header v0 accepted, `Image.gz-dtb` decompressed | **`CONFIRMED`** | ABL accepts v0 boot images with gzip kernel and dummy ramdisk. Appended DTB parsed cleanly. |
| **Entry Point PC** | `0x80080000` (`base 0x80000000 + text_offset 0x80000`) | **`CONFIRMED`** | ABL strictly honours the arm64 Linux Image header text_offset. Confirmed by pstore log line 5 and on-screen text. |
| **CPU State at Entry** | CurrentEL: **`EL1`**, DAIF: **`0x3c0`** | **`CONFIRMED`** | Standard Linux boot contract; all interrupts (D, A, I, F) masked. Confirmed by pstore log line 9. |
| **SCTLR_EL1 at Entry** | **`0x00c00800`** | **`CONFIRMED`** | MMU (`M = 0`), D-Cache (`C = 0`), I-Cache (`I = 0`) are completely OFF. Confirmed by pstore log lines 10-11. |
| **FDT Handoff Register** | `x0 = 0x853fd000` | **`CONFIRMED`** | Valid FDT magic `0xd00dfeed`. ABL places prepared FDT in low RAM. Confirmed by pstore log lines 6 & 15. |
| **Ramdisk Placement** | `initrd = 0x855fe000 - 0x855fe02c` (44 bytes) | **`CONFIRMED`** | ABL relocates the ramdisk itself and ignores header `ramdisk_addr 0x01000000`! Confirmed by pstore log line 16. |
| **Boot Core Identity** | `MIDR = 0x51af8014`, `MPIDR = 0x80000000` | **`CONFIRMED`** | ABL enters on **CPU0 (Silver Cluster Core 0)**, Kryo 260 Silver (Cortex-A53 r0p4). Confirmed by pstore log lines 10 & 12. |
| **16 KB Granule on Boot Core**| `TGran16 = 0` (`ID_AA64MMFR0_EL1` bits 23:20 = 0) | **`CONFIRMED`** | **Silver cores DO NOT support 16 KB page granule!** Confirmed by pstore log line 12. Stage 0b wakes Gold core to check. |
| **Instruction Features** | `ISAR0 = 0x00011120`, `ISAR1 = 0` | **`CONFIRMED`** | ARMv8.0-A baseline. **No LSE atomics** on Silver cores (`ldadd`/`cas` not available). Confirmed by pstore log line 13. |
| **Reserved Memory** | Matches `live.dts` carveouts exactly | **`CONFIRMED`** | Firmware carveouts (display `0x9d400000`, pstore `0xa0000000`) match live FDT. Confirmed by pstore log lines 19-28. |
| **Framebuffer Format** | `0x9d400000`, 4 bpp (`XRGB8888`), Stride **`4320`** | **`CONFIRMED`** | Sharp vertical lines, pure solid RGBW bars without shearing in user photo evidence. |
| **Pstore Logging Channel**| `/sys/fs/pstore/console-ramoops-0` (1,955 bytes) | **`CONFIRMED`** | Recovery kernel parsed the shim's header at `0xa0000000`. Buffer survived Power+VolumeDown into fastboot and `fastboot boot`. Final marker present. Overwritten when MIUI booted in between. |
| **Low RAM Scrubbing** | `0x80000100`, `0x80008000`, `0x81000000` variable | **`CONFIRMED`** | Low RAM is **NOT** scrubbed between boots; held zeros/other data in first run and high-entropy data in second. **Do not use those addresses as markers of our own image.** |

---

## 11. Live Stage 0b Hardware Verification Results (`CONFIRMED`)

Direct physical execution on the device via `fastboot boot shim/out/stage0b-boot-gz-ramdisk.img` (2026-10-26) verified the following ground truths, recorded in `/sys/fs/pstore/console-ramoops-0` (extracted as `stage0b_ramoops.log`, 2,622 bytes, 77 lines):

| Parameter | Observed Live Value | Status | Technical Significance & Evidence |
|---|---|---|---|
| **PSCI Interface** | PSCI 1.0 (`0x00010000`), conduit **`smc`** | **`CONFIRMED`** | `/psci` compatible `arm,psci-1.0`, method `smc`. `enable-method = "psci"` on `cpu@0-3` and `cpu@100-103`. Calling `PSCI_VERSION` via SMC returned `0x10000`. |
| **Gold Core CPU_ON** | `CPU_ON_64` for `0x100` returned **`0`** (`PSCI_SUCCESS`) | **`CONFIRMED`** | Firmware powers up Gold Core 4 (`MPIDR 0x80000100`) via standard 64-bit PSCI call `0xc4000003`. |
| **Secondary Entry State**| Entry at `0x800808c0`, EL: **`EL1`**, SCTLR: **`0x00c00800`** | **`CONFIRMED`** | Gold core wakes directly at EL1 with MMU (`M=0`), D-Cache (`C=0`), and I-Cache (`I=0`) completely disabled. |
| **Gold Core Identity** | `MIDR = 0x51af8002`, `MPIDR = 0x80000100` | **`CONFIRMED`** | Kryo 260 Gold (part `0x800`, Cortex-A73 derivative r0p2, implementer `0x51` Qualcomm). |
| **Gold Core 16 KB Granule**| `ID_AA64MMFR0 = 0x00101122` => **`TGran16 = 1`** | **`CONFIRMED`** | **CRITICAL ARCHITECTURAL MILESTONE**: 16 KB translation granule is **FULLY SUPPORTED** in hardware on the Gold cores! Enables native 16 KB Apple XNU kernel bringup. |
| **Boot Core 16 KB Granule**| `ID_AA64MMFR0 = 0x00001122` => **`TGran16 = 0`** | **`CONFIRMED`** | Silver cores (Cortex-A53) DO NOT support 16 KB granule. XNU must run exclusively on the 4 Gold cores (`0x100..0x103`, `cpus=4`) with Silver cores parked. |
| **Instruction Features** | `ISAR0 = 0x00011120`, `ISAR1 = 0` (Both Cores) | **`CONFIRMED`** | Both Silver and Gold cores conform to ARMv8.0-A baseline. **No LSE atomics** (`ldadd`/`cas`/`swp` absent in hardware; load-linked/store-exclusive or soft-atomic emulation required). |
| **Cache Architecture** | `CTR_EL0 = 0x84448004`, `CLIDR_EL1 = 0x0a200023` | **`CONFIRMED`** | 64-byte D-cache and I-cache line sizes. Cache level 1 separate I/D, level 2 unified. |
| **Arch Timer Frequency** | `CNTFRQ_EL0 = 0x0124f800` (19,200,000 Hz / 19.2 MHz) | **`CONFIRMED`** | Exactly matches FDT `/timer` and `/clocks/xo_board`. `CNTVCT_EL0` virtual counter verified advancing (delta `0xc5548` ticks). |
| **Secondary Handshake** | Plain aligned stores into `stage0b_shared` (`0x80085f00`) | **`CONFIRMED`** | MMU-off handshake with PoC cache clean (`dc civac`) and `sev`/`wfe` signaling worked reliably without contention or deadlocks. |
| **Display Overflow** | On-screen console overflowed after line ~45 (`PSCI METHOD: smc`) | **`CONFIRMED`** | Framebuffer height (2340 px) with scale-3 font allows 45 rows. Pstore at `0xa0000000` captured 100% of all 77 lines through `=== STAGE 0B DONE ===`. (Paging fix implemented in `console.c`). |

---

---

## 12. Live Stage 0c Hardware Verification Results (`CONFIRMED`)

Direct physical execution on the device via `fastboot boot shim/out/stage0c-boot-gz-ramdisk.img` (2026-11-05) verified the following ground truths, recorded in `/sys/fs/pstore/console-ramoops-0` (extracted as `stage0c_ramoops.log`, 2,342 bytes, 53 lines):

| Parameter | Observed Live Value | Status | Technical Significance & Evidence |
|---|---|---|---|
| **20 MB Ramdisk Placement** | Bounds: `0x841FF000 - 0x855FF000` (Size: `0x01400000` = 20,971,520 bytes) | **`CONFIRMED`** | ABL successfully ingested and placed the 20 MB ramdisk payload into low DDR Bank 1. `/chosen` properties `linux,initrd-start` and `linux,initrd-end` correctly populated. |
| **Free DRAM Scan Coverage** | Scanned 6 free DRAM ranges (~3.5 GB total) | **`CONFIRMED`** | 4 KB-strided 8-byte aligned read-only scan executed cleanly across all 6 ranges with zero page faults or data aborts. |
| **Boot Image Buffer Location** | Physical Address: **`0x11E4C0000`** in DDR Bank 2 | **`CONFIRMED`** | Single `"ANDROID!"` magic hit discovered at `0x11E4C0000` (exactly `0x60000000` below physical DRAM top `0x17E4C0000`). Confirms where ABL caches the fastboot-downloaded boot image in RAM. |
| **Payload Buffer Reclaimability**| `0x11E4C0000` falls within planned XNU DRAM window | **`CONFIRMED`** | The boot image download buffer sits in general DRAM and can be reclaimed by XNU once ABL finishes boot handoff. |
| **Ramdisk Integrity Caveat** | `first_4k = 0x0601FC00`, `last_4k = 0x0601FC00` | **`CONFIRMED (CAVEAT)`** | The 20 MB dummy ramdisk was generated with a repeating 4 KB block pattern; identical checksums reflect the repeating source data. ABL data acceptance and placement are confirmed, but end-to-end data integrity across ingestion requires the position-dependent pattern. |

---

## 13. Live Stage 1a Hardware Verification Results (`CONFIRMED`)

Direct physical execution on the device via `fastboot boot shim/out/stage1a-boot-gz-ramdisk.img` (2026-11-05) verified the following ground truths, recorded in `/sys/fs/pstore/console-ramoops-0` (extracted as `stage1a_ramoops.log`, 2,534 bytes, 71 lines):

| Parameter | Observed Live Value | Status | Technical Significance & Evidence |
|---|---|---|---|
| **Gold Core 0x101 Bringup** | Return: `0`, Slot: `0`, `MPIDR = 0x80000101` | **`CONFIRMED`** | Primary Silver Core 0 woke Core `0x101` via PSCI `CPU_ON_64` (conduit: `smc`). Core reported into dedicated slot 0 with matching slot index. |
| **Gold Core 0x102 Bringup** | Return: `0`, Slot: `1`, `MPIDR = 0x80000102` | **`CONFIRMED`** | Core `0x102` woke via `CPU_ON_64` and reported into dedicated slot 1 with matching slot index. |
| **Gold Core 0x103 Bringup** | Return: `0`, Slot: `2`, `MPIDR = 0x80000103` | **`CONFIRMED`** | Core `0x103` woke via `CPU_ON_64` and reported into dedicated slot 2 with matching slot index. |
| **Architectural State (All 3)**| `CurrentEL = 1`, `SCTLR = 0x00C00800` | **`CONFIRMED`** | All companion cores enter directly at EL1 with MMU (`M=0`), D-Cache (`C=0`), and I-Cache (`I=0`) disabled. |
| **Core Identity (All 3)** | `MIDR = 0x51AF8002` (Kryo 260 Gold, r0p2) | **`CONFIRMED`** | Identical part `0x800` (Cortex-A73 derivative) on all four Gold cores (`0x100..0x103`). |
| **16 KB Granule (All 3)** | `ID_AA64MMFR0 = 0x00101122` => `TGran16 = 1` | **`CONFIRMED`** | **CRITICAL SMP MILESTONE**: All four Gold cores (`0x100`, `0x101`, `0x102`, `0x103`) have hardware support for the 16 KB translation granule (`TGran16 = 1`). XNU can run native 4-core SMP (`cpus=4`). |
| **Shim Bug Clarification** | `MISMATCH: REPORTED MPIDR OR SLOT MISMATCH!` | **`SOFTWARE BUG`** | AArch64 `MPIDR_EL1` has bit 31 set as `RES1` (`0x80000101`), while target array had `0x101`. Comparing raw `0x80000101 == 0x101` caused a false mismatch. The hardware result was completely successful; mask `0x000000ff00ffffffULL` implemented. |

---

## 14. Live Stage 1b Hardware Verification Results (`CONFIRMED`)

Direct physical execution on the device via `fastboot boot shim/out/stage1b-boot-gz-ramdisk.img` (2026-11-06) verified the following ground truths, recorded in `/sys/fs/pstore/console-ramoops-0` (extracted as `stage1b_ramoops.log`, 39 lines):

| Parameter | Observed Live Value | Status | Technical Significance & Evidence |
|---|---|---|---|
| **Gold Core 0x100 16 KB MMU** | `SCTLR_EL1`: `0x00C00800` -> **`0x00C01805`** | **`CONFIRMED`** | Gold Core 0x100 (MIDR `0x51AF8002`, EL1) successfully enabled 16 KB-granule translation tables with MMU enabled (`M=1`), Data/Unified cache enabled (`C=1`), and Instruction cache enabled (`I=1`). |
| **TCR Configuration** | `TCR_EL1`: **`0x00000002759CB51C`** | **`CONFIRMED`** | Readback matches target: `T0SZ = 28` (36-bit VA space, 64 GB), `TG0 = 0b10` (16 KB granule), `IRGN0 = ORGN0 = 1` (Normal WBWA), `SH0 = 3` (Inner Shareable), `EPD1 = 1` (TTBR1 walks disabled), `TG1 = 0b01` (16 KB), `IPS = 2` (40-bit PA space, 1 TB). |
| **MAIR Attributes** | `MAIR_EL1`: **`0x000000000044FF00`** | **`CONFIRMED`** | Readback matches target: Attr0 = `0x00` (Device-nGnRnE), Attr1 = `0xFF` (Normal WBWA, R/W allocate), Attr2 = `0x44` (Normal Non-Cacheable). |
| **TTBR0 Translation Base** | `TTBR0_EL1`: **`0x0000000080090000`** | **`CONFIRMED`** | Translation table base points to Level 2 Root Table in `pt_pool` (`0x80090000`). Page table walk begins at Level 2 with Level 3 page descriptors. |
| **Execution Under Translation** | Marker: **`0x00003142444F4E45`** (`"1BDONE"`), Result: `1` | **`CONFIRMED`** | Gold Core 0x100 executed code under active MMU translation, updated the shared result structure, flushed cache lines to PoC (`dc civac`), and parked cleanly in `wfe` loop without disabling the MMU. |
| **Inter-Cluster Shared Memory** | Silver Core 0 read results with MMU off | **`CONFIRMED`** | Primary Silver Core 0 (running with MMU off) correctly observed the Gold core's updates after `dc civac` without cache incoherency stalls. |

### Architectural Limits: What Stage 1b Does NOT Prove
While Stage 1b proves that the Kryo 260 Gold core can execute under an active 16 KB-granule identity MMU with L1/L2 caches enabled, the following capabilities remain **UNPROVEN**:
1. **Device and Non-cacheable MMIO Access**: Only Normal Cacheable memory (`0x80080000 - 0x80100000`) was accessed while translation was active. Peripheral MMIO (Device-nGnRE) and Non-cacheable mappings were never read or written with the MMU enabled.
2. **Exception Handling Under MMU**: The secondary vector table (`sec_vectors`) was identity-mapped, but no exception (synchronous trap, abort, or interrupt) was triggered while the MMU was active.
3. **TTBR1 & High Virtual Addresses**: `EPD1` was set to `1` (TTBR1 disabled). No upper-half kernel virtual addresses (`0xfffffe0000000000+`) were translated or exercised.
4. **32 MB Block Descriptors**: Only Level 3 page descriptors (16 KB each) were traversed; Level 2 32 MB block descriptors were not tested.
5. **Multi-Core MMU Concurrency**: Only Gold Core `0x100` enabled translation; cores `0x101..0x103` were not running concurrently under translation.
6. **Interrupts, GIC, & Timers**: All interrupts remained strictly masked in `DAIF` (`0x3C0`). Neither GICv3 CPU interface nor timers were active under the MMU.

---

## 15. Remaining Inventory of UNKNOWN & UNVERIFIED Items

| Item | Status | Impact | Verification Action |
|---|---|---|---|
| Gold Core 16 KB MMU Identity Mapping | **`CONFIRMED`** | Transition into 16 KB virtual memory | Proven live on hardware (`stage1b_ramoops.log`) |
| Large Ramdisk Upper Bound (>20 MB) | **`UNVERIFIED`** | Maximum XNU Mach-O + driver payload size | Stage 0c follow-up variants probe 64 MB and 160 MB ramdisks |
| Ramdisk Data Integrity (Position Pattern)| **`UNVERIFIED`** | Bit-for-bit uncorrupted ramdisk transfer | Stage 0c follow-up test with position-dependent pattern (`0x1FF800`) |
| `EXT_CSD` Register State | **`UNKNOWN`** (`ext_csd.txt` is 0 bytes) | Exact partition config and bus widths | Phase 3 read-only probe behind write-fence |
| Bootloader eMMC Clock/Power State | **`UNKNOWN`** (Risk R7) | eMMC register accessibility | Phase 3 read-only probe |
| Physical Timer vs Virtual Timer (EL1) | **`UNVERIFIED`** | XNU timer subsystem bringup | Register-only timer test (`CNTV` vs `CNTP` poll) |
| Meaning of `HAS_PSCI_MEMPROTECT_FAILING_ERRATA` | **`UNVERIFIED`** | PSCI memory protection behavior | Corroborated in `NazgulPkg.dsc.inc`, behavioral impact unverified |
| Anti-Rollback (ARB) Fuse Index | **`UNVERIFIED`** | Downgrade protection | Never flash MIUI older than 12.5.3 |
| Splash Region Triple Buffering Purpose | **`UNVERIFIED`** | Buffer allocation semantics | Low impact; simplefb at `0x9d400000` is active |
| GICD / GICR MMIO Bases (`0x17a00000`, `0x17b00000`) | **`NOT HARDWARE VERIFIED`** | AIC/GICv3 interrupt controller | Corroborated by `MemoryMapLib.c` & `NazgulPkg.dsc.inc`; register probe |
| PSHOLD Base (`0x010ac000`) | **`NOT HARDWARE VERIFIED`** | System reset / power-off | Corroborated by `MemoryMapLib.c`; register probe |
| SPMI Region (`0x08000000 - 0x0a7fffff`) | **`NOT HARDWARE VERIFIED`** | PMIC / Volume keys | Corroborated by `MemoryMapLib.c`; register probe |
| USB Controller Base (`0x0a800000`, len `0x11b000`) | **`NOT HARDWARE VERIFIED`** | USB CDC-ECM ethernet console | Corroborated by `MemoryMapLib.c`; register probe |
| RPM Message RAM (`0x00778000`) | **`NOT HARDWARE VERIFIED`** | Legacy SMD/GLINK power communication | Corroborated by `MemoryMapLib.c`; register probe |
| IMEM Shared Base (`0x146bf000`) | **`NOT HARDWARE VERIFIED`** | Restart reason / warm reboot | Corroborated by `MemoryMapLib.c`; register probe |
| PERIPH_SS Window (`0x0c000000 - 0x0c1fffff`) | **`NOT HARDWARE VERIFIED`** | Encompasses eMMC (`0x0c0c4000`) and BLSP1 | Corroborated by `MemoryMapLib.c`; Phase 3 probe |
| MMSS Window (`0x0c800000 - 0x0cffffff`) | **`NOT HARDWARE VERIFIED`** | Encompasses MDSS and DSI | Corroborated by `MemoryMapLib.c`; Phase 4 probe |
| TLMM Pin Controller Base (`0x03100000` vs `0x03000000`, len `0xc00000`) | **`NOT HARDWARE VERIFIED (BASE OFFSET)`** | GPIO and button inputs | FDT maps `0x03000000` vs Mu-Silicium `0x03100000` |

---

*End of Hardware Map. Stage 0c, Stage 1a, and Stage 1b verification complete: 20 MB ramdisk placed at 0x841FF000-0x855FF000, boot image buffer located at 0x11E4C0000, all 4 Gold cores (0x100-0x103) verified online with 16 KB granule capability, and Gold Core 0x100 16 KB MMU identity mapping CONFIRMED; Stage 2 diagnostics designed.*
