# Comprehensive Project Breakdown & Technical Implementation Plan: iOS on Xiaomi Redmi Note 7 (lavender)

**Target Device**: Xiaomi Redmi Note 7 (`lavender` / `lavender-user 12.5.3 QKQ1.190910.002 V12.5.3.0.QFGMIXM`)  
**SoC**: Qualcomm Snapdragon 660 (SDM660 / MSM8976 Plus), 8-core Kryo 260 (4x Cortex-A53 Silver + 4x Cortex-A73 Gold)  
**Memory & Storage**: 4 GB LPDDR4X SDRAM, 64/128 GB eMMC 5.1 (SDCC1 at `0x0C0C4000`)  
**Display**: 1080x2340 Shenchao LCD panel (Novatek NT36672A), linear framebuffer at `0x9D400000` (stride 4320)  
**Target Profile**: Apple Darwin 22 / iOS 16.7 profile (iPhone X / `D22AP`, `iPhone10,3`)  
**Current Branch**: `lavender` (Local commits only, zero remote pushes)  
**Document Status**: Complete repository technical breakdown, hardware ground truth catalog, and execution roadmap.

---

## 1. Executive Summary & Repository Lineage

### 1.1 Project Lineage
This repository represents the bare-metal port of the Apple XNU kernel (Darwin 22 / iOS 16.7) to Android hardware, progressing across three Qualcomm platform generations:
1. **Upstream Base (`ios-sweet`)**: Port to the Xiaomi Redmi Note 10 Pro (`sweet`, SM7150 Snapdragon 732G). Achieved full iOS 16.7 SpringBoard home screen, touch input, hardware buttons, USB networking (CDC-ECM), battery monitoring, and UFS root filesystem mounting (`commit 347e190`).
2. **Intermediate Fork (`ios-topaz`)**: Port to the Xiaomi Redmi Note 12 4G (`topaz`, SM6225 Snapdragon 685). Addressed ARMv8.0 architectural constraints, 16 KB page granule adaptation via Gold-core handoff, userland LSE atomic emulation, and modem/Wi-Fi PAS firmware loading (`commit 89451b8`).
3. **Current Target (`ios-lavender`)**: Port to the Xiaomi Redmi Note 7 (`lavender`, Snapdragon 660). Solves legacy Qualcomm platform gaps: eMMC 5.1 storage replacing UFS, Legacy RPM power management replacing RPMh, BLSP QUP I2C replacing GENI SE, and MDP5 display processing replacing DPU/SDE.

```mermaid
flowchart TD
    Sweet["ios-sweet (Redmi Note 10 Pro)<br>SoC: SM7150 | Kryo 470 | UFS 2.2<br>Status: iOS 16.7 SpringBoard Home Screen"]
    --> Topaz["ios-topaz (Redmi Note 12 4G)<br>SoC: SM6225 | Kryo 260 | UFS 2.2<br>Status: ARMv8.0 LSE Emulation & 16 KB Granule"]
    --> Lavender["ios-lavender (Redmi Note 7)<br>SoC: SDM660 | Kryo 260 | eMMC 5.1<br>Status: Stage 1b Confirmed (16 KB MMU Active)"]
```

### 1.2 Core Philosophy & Ground Rules
- **Non-Destructive Device Bringup**: All bring-up stages execute entirely from RAM using temporary `fastboot boot` images. Bootloaders (`xbl`, `abl`), recovery, modem, and persist partitions are strictly preserved.
- **Persistent Partition Backups**: Full raw backups of primary GPT, backup GPT, `boot`, `recovery`, `misc`, `modem`, and `persist` were extracted and verified before hardware bring-up.
- **eMMC Write-Fence**: iOS root filesystem will reside in the existing `userdata` partition without modifying GPT partition tables. All writes outside `userdata` are strictly fenced in software.
- **Dual Telemetry Channels**: Every hardware diagnostic utilizes two independent reporting channels:
  1. *Visual Framebuffer*: Immediate visual feedback via continuous splash linear framebuffer at `0x9D400000`.
  2. *Persistent Ramoops (Pstore)*: Non-volatile console buffer at `0xA0000000` surviving warm reboot into recovery for extraction.
- **Zero Hallucination / Evidence Integrity**: Every hardware address and architectural claim is verified against raw downstream device tree (`live.dts`), memory dumps, or raw Project Mu firmware sources (`NazgulPkg.dsc.inc`, `MemoryMapLib.c`). Unverified claims are explicitly flagged.

---

## 2. Hardware Architecture & Verified Ground Truth

### 2.1 Silicon Subsystems & Memory Map

| Subsystem | Hardware Specification | Lavender Base Address | Status | Verification Source / Evidence |
|---|---|---|---|---|
| **CPU Cluster 0 (Silver)** | 4x Kryo 260 Silver (Cortex-A53 derived, r0p2) | MPIDR `0x80000000 - 0x80000003` | **`CONFIRMED`** | Boot core in Stage 0/0b/1a. `TGran16 = 0` (4 KB only). |
| **CPU Cluster 1 (Gold)** | 4x Kryo 260 Gold (Cortex-A73 derived, r0p2) | MPIDR `0x80000100 - 0x80000103` | **`CONFIRMED`** | Cores 0x100..0x103 verified online; **`TGran16 = 1`** on all 4 cores. |
| **Interrupt Controller (GICD)** | ARM Generic Interrupt Controller v3 Distributor | `0x17A00000` (Size: 64 KB) | **`KNOWN`** | Corroborated by `live.dts:1603`, `NazgulPkg.dsc.inc:125`, `MemoryMapLib.c:34`. |
| **Interrupt Controller (GICR)** | ARM GICv3 Redistributors (Stride: 128 KB) | `0x17B00000` (Size: 1 MB) | **`KNOWN`** | Corroborated by `live.dts:1604`, `NazgulPkg.dsc.inc:126`, `MemoryMapLib.c:35`. |
| **Architectural Timer** | ARM Generic Counter / Virtual Timer (`CNTV`) | Frequency: 19.2 MHz | **`CONFIRMED`** | Stage 0b readback `CNTFRQ_EL0 = 0x0124F800` (19,200,000 Hz). |
| **Physical DRAM Bank 1** | LPDDR4X Low Memory Window (2.0 GB) | `0x80000000 - 0x100000000` | **`CONFIRMED`** | Physical memory scan in Stage 0c; contains carveouts and shim. |
| **Physical DRAM Bank 2** | LPDDR4X High Memory Window (1.97 GB) | `0x100000000 - 0x17E4C0000` | **`CONFIRMED`** | Total RAM = 4 GB (Top of RAM: `0x17E4C0000`). |
| **Continuous Splash Framebuffer** | 1080x2340 32-bit linear XRGB, stride 4320 B | `0x9D400000` (Size: 35 MB) | **`CONFIRMED`** | Stage 0 RGBW test pattern & on-screen text verified by user photos. |
| **Persistent Ramoops (Pstore)** | Linux ramoops buffer (`DBGC` console zone) | `0xA0000000` (Size: 4 MB) | **`CONFIRMED`** | Survives warm reboot; extracted via recovery kernel `/sys/fs/pstore/`. |
| **Kernel Managed DRAM Base** | Free DRAM window for Apple XNU bootstrap | `0xA4000000` (`PHYS_BASE`) | **`KNOWN`** | Sits immediately above 4 MB pstore; provides ~3.375 GB contiguous RAM. |
| **Fastboot Download Buffer** | ABL transient image buffer | `0x11E4C0000` (DDR Bank 2) | **`CONFIRMED`** | Located via `"ANDROID!"` magic scan in Stage 0c; fully reclaimable. |
| **Internal Storage (eMMC)** | Qualcomm SDCC1 (SDHCI 5.1 host controller) | `0x0C0C4000` (Size: 4 KB) | **`KNOWN`** | Corroborated by `live.dts:9753`, `iomem.txt`, `MemoryMapLib.c:44`. |
| **Power-Hold Reset** | Qualcomm PSHOLD register | `0x010AC000` (Size: 4 KB) | **`KNOWN`** | Corroborated by `live.dts:9161`, `MemoryMapLib.c:36`. |
| **Warm Boot Restart Reason** | Qualcomm MSM IMEM restart reason | `0x146BF65C` (Offset: `0x65C`) | **`KNOWN`** | Corroborated by `live.dts:9152`, `MemoryMapLib.c:42`. Matches Sweet. |
| **PMIC SPMI Arbiter** | Qualcomm SPMI Controller (PM660 + PM660L) | `0x08000000` (Size: 40 MB) | **`KNOWN`** | Corroborated by `live.dts:9260`, `MemoryMapLib.c:37`. |
| **Power Management (RPM)** | Qualcomm Legacy Message RAM (SMD / GLINK) | `0x00778000` (Size: 32 KB) | **`KNOWN`** | Corroborated by `live.dts:9081`, `MemoryMapLib.c:41`. SDM660 uses Legacy RPM. |
| **USB 3.0 Controller** | Synopsys DesignWare DWC3 Primary Core | `0x0A800000` (Size: 1.1 MB) | **`KNOWN`** | Corroborated by `live.dts:9516`, `MemoryMapLib.c:39`. Length: `0x0011B000`. |
| **USB Wrapper / QSCRATCH** | Qualcomm USB PHY & VBUS Control | `0x0A8F8800` (Offset: `0xF8800`) | **`KNOWN`** | Replaces Sweet `0x0a6f8800`. |

---

## 3. Detailed Progress Across Bring-Up Stages

```mermaid
flowchart LR
    S0["Stage 0: Bootloader & Display<br>(CONFIRMED)"]
    --> S0b["Stage 0b: PSCI & TGran16<br>(CONFIRMED)"]
    --> S0c["Stage 0c: 20MB Ramdisk & DRAM Scan<br>(CONFIRMED)"]
    --> S1a["Stage 1a: 4-Core Gold SMP Wakeup<br>(CONFIRMED)"]
    --> S1b["Stage 1b: 16 KB Granule MMU<br>(CONFIRMED)"]
    --> S2["Stage 2: GICv3 & Timers<br>(PLANNED)"]
    --> S3["Stage 3: Fake Kernel Handoff<br>(PLANNED)"]
    --> S4["Stage 4: Mach-O XNU Bootstrap<br>(PLANNED)"]
```

### 3.1 Stage 0: Bootloader Contract, Display, and Pstore Telemetry (`CONFIRMED`)
- **Objective**: Verify that stock UEFI ABL accepts our custom arm64 boot image format, preserves display scanout, and retains DRAM contents across warm reset.
- **Image Variant**: `stage0-boot-gz-ramdisk.img` (gzip compressed Image.gz + appended DTB + dummy ramdisk, header v0).
- **Observed Hardware Results**:
  - Entry point PC: `0x80080000` (`base 0x80000000` + `text_offset 0x80000`).
  - CPU State: `CurrentEL = 1` (EL1), `DAIF = 0x3C0` (Interrupts fully masked), `SCTLR_EL1 = 0x00C00800` (MMU and caches off).
  - Register `x0` = `0x853FD000` (Valid device tree pointer passed by ABL).
  - Framebuffer: Display remained lit at `0x9D400000`. Tested 4-band RGBW pattern; confirmed 32-bit linear XRGB format with stride 4320 bytes (`1080 * 4`).
  - Pstore Communication: Initialized 2 MB console buffer at `0xA0000000` with `'DBGC'` signature (`0x43474244`). After rebooting phone into recovery, pulled `/sys/fs/pstore/console-ramoops-0` (1,955 bytes) matching console text identically.

### 3.2 Stage 0b: PSCI Firmware Interface & CPU Architecture Discovery (`CONFIRMED`)
- **Objective**: Query PSCI version, discover CPU architectural capabilities, and attempt bringup of Gold Core 4 (`0x100`).
- **Image Variant**: `stage0b-boot-gz-ramdisk.img`.
- **Observed Hardware Results** (Source: `stage0b_ramoops.log`):
  - PSCI Interface: Version `0x00010000` (PSCI 1.0), conduit `smc`.
  - Silver Boot Core (Core 0): `MIDR = 0x51AF8014` (Kryo 260 Silver / Cortex-A53), `MPIDR = 0x80000000`, `ID_AA64MMFR0 = 0x00001122` (**`TGran16 = 0`**, lacks 16 KB granule support). `CNTFRQ_EL0 = 19.2 MHz`.
  - Gold Core 4 (`0x100`) Bringup: Invoked PSCI function `CPU_ON_64` (`0xc4000003`) targeting MPIDR `0x100`. Return code = `0` (Success).
  - Gold Core Architecture: Entered at `CurrentEL = 1`, `SCTLR_EL1 = 0x00C00800`. Reported `MIDR = 0x51AF8002` (Kryo 260 Gold / Cortex-A73), `ID_AA64MMFR0 = 0x00101122` (**`TGran16 = 1`**).
  - **Milestone Confirmation**: Proved that while the boot Silver core cannot run Apple XNU, the Gold cluster has hardware support for the mandatory 16 KB translation granule.

### 3.3 Stage 0c: Large Ramdisk Ingestion & DRAM Layout Scan (`CONFIRMED`)
- **Objective**: Prove ABL accepts large (~20 MB) ramdisks and map all unreserved DRAM ranges.
- **Image Variant**: `stage0c-boot-gz-20m.img` (20 MB ramdisk payload).
- **Observed Hardware Results** (Source: `stage0c_ramoops.log`):
  - Ramdisk Placement: ABL accepted the 20 MB payload and placed it at `0x841FF000 - 0x855FF000` (length `0x01400000` = 20.0 MB).
  - DRAM Memory Scan: Scanned 6 free DRAM ranges (~3.5 GB) with zero translation faults or data aborts.
  - Download Buffer Discovery: Discovered fastboot boot image buffer at `0x11E4C0000` in DDR Bank 2 (exactly `0x60000000` below RAM top `0x17E4C0000`), proving it is inside reclaimable DRAM.
  - Checksum Formula Verification: Corrected 4 KB block checksum formula to $\text{sum}(O) = (O \ll 10) + 2095104 = (O \ll 10) + \text{0x1FF800}$. Authored host test [`tools/test_pattern_csum.py`](file:///c:/Users/Phoenix/Documents/ios-lavender/tools/test_pattern_csum.py) verifying 20 MB, 64 MB, and 160 MB pattern binaries.

### 3.4 Stage 1a: Multi-Core Gold Cluster SMP Bringup (`CONFIRMED`)
- **Objective**: Concurrently wake all secondary Gold cores (`0x101`, `0x102`, `0x103`) and verify 16 KB granule across the entire cluster.
- **Image Variant**: `stage1a-boot-gz-ramdisk.img`.
- **Observed Hardware Results** (Source: `stage1a_ramoops_1.log`):
  - Companion Core Waking: Cores `0x101`, `0x102`, and `0x103` each woke via PSCI `CPU_ON_64` (return 0).
  - Isolation & Stacks: Dedicated 4 KB stacks (`_sec_stack_core101..103`) and 64-byte result slots (`slots[0..2]`) isolated core execution with zero cross-talk.
  - Register Readbacks: All companion cores reported `CurrentEL = 1`, `SCTLR_EL1 = 0x00C00800`, `MIDR = 0x51AF8002`, and `ID_AA64MMFR0 = 0x00101122` (**`TGran16 = 1`**).
  - Software Fix: Masked `MPIDR_EL1` bit 31 (`RES1` = `0x80000000`) via `0x000000ff00ffffffULL` to resolve false-negative comparison bug. Rebuilt all Stage 1a variants.
  - **Milestone Confirmation**: **All four Gold cores (`0x100..0x103`) are proven functional with 16 KB page support**, clearing the path for 4-core SMP (`cpus=4`).

### 3.5 Stage 1b: Gold Core 16 KB Identity MMU & Translation (`CONFIRMED`)
- **Objective**: Transition Gold Core `0x100` into active 16 KB virtual memory with L1/L2 caches enabled under strict memory attributes.
- **Image Variant**: `stage1b-boot-gz-ramdisk.img`.
- **Observed Hardware Results** (Source: `stage1b_ramoops.log`):
  - Page Table Construction: Built 16 KB page tables (Root L2 Table + 4 L3 Tables, 80 KB total in `pt_pool` at `0x80090000`). Identity-mapped shim code, framebuffer (`0x9D400000`), and pstore (`0xA0000000`); unmapped all firmware carveouts. Cleaned tables to PoC (`dc civac` loop + `dsb sy`).
  - MMU Activation: Transitioned `SCTLR_EL1` from `0x00C00800` to **`0x00C01805`** (`M=1, C=1, I=1`).
  - Register Readbacks:
    - `MAIR_EL1 = 0x000000000044FF00` (Attr0 Device-nGnRnE, Attr1 Normal WBWA, Attr2 Normal Non-Cacheable).
    - `TCR_EL1 = 0x00000002759CB51C` (`T0SZ=28`, `TG0=16KB`, `IRGN0=ORGN0=1`, `SH0=3`, `EPD1=1`, `TG1=16KB`, `IPS=40bit`).
    - `TTBR0_EL1 = 0x0000000080090000`.
  - Execution Under Translation: Executed code with translation active, wrote stage marker `0x00003142444F4E45` (`"1BDONE"`) and `mmu_test_result = 1` into shared memory, flushed to PoC (`dc civac`), and parked in permanent assembly WFE loop (`gold_mmu_park`) with **zero MMU teardown**.
  - Inter-Cluster Coherency: Primary Silver Core 0 (MMU off) read all results cleanly without incoherency stalls.

---

## 4. XNU Patch Triage & Source Tree Status

The repository contains 137 patches in `xnu/patches` originally developed for `ios-sweet` and `ios-topaz`. The complete analysis in [`docs/lavender/XNU_PATCH_TRIAGE.md`](file:///c:/Users/Phoenix/Documents/ios-lavender/docs/lavender/XNU_PATCH_TRIAGE.md) classifies all patches for `lavender`:

### 4.1 Subsystem Classification Matrix

| Subsystem | Patches | Primary Classification | Key Technical Delta for Lavender |
|---|---|---|---|
| **1. Platform Expert & Early Console** | `0003`, `0010`, `0012`, `0016`, `0043`, `0044`, `0047`, `0048`, `0067`, `0095`, `0112`, `0120` | **`REQUIRED`** (8)<br>**`REWRITE`** (3)<br>**`OPTIONAL`** (2) | Re-target early debug console base from Sweet `0x9c000000` to Lavender `0x9d400000`. Match `xiaomi,lavender` in `SweetPlatformExpert.cpp`. Write persistent log to pstore `0xa0000000`. |
| **2. GIC & Timers** | `0017` | **`REQUIRED`** (1) | Dynamic virtual-timer PPI interrupt routing from device tree `/arm-io/gic` node (`virtual-timer-intid`). |
| **3. PSCI, SMP & CPU Startup** | `0018`, `0065`, `0078`, `0080`, `0082`, `0094` | **`REQUIRED`** (2)<br>**`REWRITE`** (3)<br>**`DISABLE`** (1) | Enforce 4-core SMP running exclusively on Gold cluster `0x100..0x103` (`cpus=4`). Disable SM6225 cpufreq-hw MMIO `0094` (SDM660 uses Legacy RPM/CPR3). |
| **4. 16 KB Granule & ARMv8.0** | `0004`, `0005`, `0006`, `0008`, `0011`, `0081` | **`REQUIRED`** (4)<br>**`REWRITE`** (2) | **MANDATORY**: Patch `0081` emulates ARMv8.1 LSE atomics (`CAS`, `LDADD`, `SWP`) in `sleh.c` for iOS binaries. Re-target memory bounds in `SWEET.h` to Lavender DRAM (`0xa4000000`). |
| **5. Ramdisk & Filesystem Root** | `0021`, `0022`, `0024`, `0026`, `0029`, `0031`, `0037`, `0041`, `0052`, `0070` | **`REQUIRED`** (7)<br>**`OPTIONAL`** (3) | Built-in HFS+ filesystem driver (`0026`) enables root mount from unsealed volume (`0029`). `0070` implements `pid_hibernate` syscall (435) preventing SpringBoard crashes. |
| **6. Storage: UFS to eMMC Rewrite** | `0028`, `0030`, `0034`, `0069`, `0088` | **`REWRITE`** (5) | **CORE DRIVER REWRITE**: Replace `sweet_ufs.c` with `lavender_emmc.c` targeting SDCC1 (`0x0C0C4000`). Adapt GPT watchdog `0088` to monitor eMMC GPT CRCs with strict `userdata` write-fence. |
| **7. Display Subsystem** | `0046`, `0056`, `0061`, `0068`, `0079`, `0085`, `0092-0107`, `0110`, `0111`, `0114`, `0127`, `0131-0139` | **`REQUIRED`** (18)<br>**`REWRITE`** (2)<br>**`DISABLE`** (11)<br>**`OPTIONAL`** (2) | **DIRECT MDP SCANOUT DISABLED**: Patches `0092`, `0093`, `0096-0098`, `0100`, `0102-0106` disabled. Lavender uses simplefb CPU blit path. Adapt canvas centering (`0061`, `0114`) to 1080x2340. Retain SweetSurface CoreAnimation emulation (`0131-0139`). |
| **8. Touchscreen Drivers** | `0060`, `0063`, `0071`, `0083`, `0084`, `0086`, `0087`, `0089`, `0090` | **`REQUIRED`** (1)<br>**`REWRITE`** (1)<br>**`DISABLE`** (7) | Goodix GENI touch (`0063`) and FocalTech QUP0 touch (`0083-0090`) disabled. Touch driver rewritten for Shenchao NT36672A panel over BLSP QUP I2C. `0071` retained for home swipe gesture. |
| **9. Wi-Fi & Baseband Modem** | `0113`, `0115-0119`, `0121-0126`, `0129`, `0130` | **`DISABLE`** (14) | TopazModem TrustZone PAS boot, GLINK, QRTR, and WCN3988 WLAN drivers disabled. Out of scope for initial kernel and userspace bring-up. |
| **10. PMIC, Keys & Battery** | `0058`, `0062`, `0091` | **`REQUIRED`** (1)<br>**`REWRITE`** (1)<br>**`DISABLE`** (1) | `0058` compiles Apple IOHIDFamily-1915 event services. `0062` rewritten to read PM660 SPMI registers (`0x08000000`) and issue Legacy RPM votes (`0x00778000`). |
| **11. USB Subsystem** | `0072`, `0073`, `0074`, `0075`, `0076`, `0077` | **`REWRITE`** (2)<br>**`OPTIONAL`** (4) | Re-target DWC3 base from `0x0a600000` to `0x0A800000` and QSCRATCH to `0x0A8F8800`. Optional CDC-ECM ethernet provides live UDP logging over `192.168.7.1:5140`. |
| **12. Core Kernel, Crypto, AMFI & Userspace** | `0001`, `0002`, `0007`, `0009`, `0013-0015`, `0019`, `0020`, `0023`, `0025`, `0027`, `0032`, `0033`, `0035`, `0036`, `0038-0040`, `0042`, `0045`, `0049-0051`, `0053-0055`, `0057`, `0059`, `0064`, `0066`, `0128` | **`REQUIRED`** (22)<br>**`OPTIONAL`** (10) | BearSSL cryptographic primitives (AES, SHA256, MD5), AMFI entitlement bypass, dummy AppleKeyStore, dummy IOWatchDog, and iPhone X system identity (`hw.product = D22AP`). |

---

## 5. Technical Implementation Plan: Upcoming Milestones

```mermaid
flowchart TD
    subgraph Cleared ["Confirmed Hardware Foundation"]
        S1B["Stage 1b: 16 KB MMU on Gold Core 0x100 (CONFIRMED)"]
    end

    subgraph Phase2 ["Phase 2: Diagnostic & Handoff Shims"]
        S2A["Stage 2a: GICv3 & Timer Register Probes"]
        S2B["Stage 2b: Ramdisk Ingestion Upper Bound (64/160 MB)"]
        S3["Stage 3: Fake-Kernel Handoff Protocol"]
    end

    subgraph Phase2XNU ["Phase 2 Final: Live XNU Bootstrap"]
        S4["Stage 4: Mach-O XNU mach_kernel Jump"]
    end

    subgraph Phase3 ["Phase 3: Storage & Filesystem"]
        P3A["eMMC SDHCI Read-Only Probe"]
        P3B["UserData HFS+ Root Mount (Write-Fenced)"]
    end

    subgraph Phase4 ["Phase 4: Userspace & Peripherals"]
        P4A["launchd & System Daemons"]
        P4B["SpringBoard UI & Touch/Keys"]
    end

    S1B --> S2A
    S2A --> S2B
    S2B --> S3
    S3 --> S4
    S4 --> P3A
    P3A --> P3B
    P3B --> P4A
    P4A --> P4B
```

### 5.1 Stage 2: Register-Only Diagnostics & Fault Containment ([`STAGE2_PLAN.md`](file:///c:/Users/Phoenix/Documents/ios-lavender/docs/lavender/STAGE2_PLAN.md))
- **Stage 2a (GICv3 MMIO & Architectural Timers)**:
  - Read-only probe of GIC Distributor (`GICD_TYPER`, `GICD_PIDR2` at `0x17A00000`).
  - Read-only probe of Gold Core Redistributors (`GICR_TYPER`, `GICR_WAKER` at `0x17B80000 + n * 0x20000`).
  - System register probe of GIC CPU interface: `mrs x0, ICC_SRE_EL1` (verifies SRE enabled by TrustZone).
  - Comparison of Virtual Timer (`CNTV`) vs Physical Timer (`CNTP`): read counter registers, program 1.0 ms countdown into `TVAL`, poll `ISTATUS` with interrupts masked in `DAIF`.
  - Zero GIC writes: No interrupts unmasked, preventing unhandled interrupt storms.
- **Stage 2b (Ramdisk Upper Bound & Decompression)**:
  - Boot rebuilt 64 MB (`stage0c-boot-gz-64m.img`) and 160 MB (`stage0c-boot-gz-160m.img`) pattern variants.
  - Verify ABL ramdisk ingestion capacity for multi-megabyte kernelcaches.
  - Verify bit-for-bit transfer integrity via formula `(O << 10) + 0x1FF800`.

### 5.2 Stage 3: Fake-Kernel Handoff Protocol ([`STAGE3_PLAN.md`](file:///c:/Users/Phoenix/Documents/ios-lavender/docs/lavender/STAGE3_PLAN.md))
- **Payload Extraction & Placement**: Primary Silver Core 0 locates payload in initrd (`0x841FF000`), verifies 32-bit checksum, and copies payload to `PHYS_BASE = 0xa4000000`.
- **ADT & Boot-Args Synthesis**: Silver Core 0 serializes minimal Apple Device Tree at `0xa4010000` and constructs `struct boot_args` (Revision 2, Version 2) at `0xa4020000`.
- **Cache Clean & Waking**: Silver Core flushes memory to PoC (`dc civac`), issues PSCI `CPU_ON_64` to wake Gold Core `0x100`, and enters permanent WFE park.
- **XNU Entry Protocol**: Gold Core `0x100` jumps to `0xa4000000` under exact XNU entry contract:
  - `CurrentEL = 1`
  - `SCTLR_EL1.M = 0` (MMU off)
  - `SCTLR_EL1.C = 0, I = 0` (Caches off)
  - `DAIF = 0x3C0` (Interrupts masked)
  - `x0 = 0x00000000a4020000` (Physical pointer to `struct boot_args`)
  - `sp = 0x00000000a4030000` (Bootstrap stack pointer)
- **Reporting**: Tiny test kernel inspects `boot_args`, prints bold green confirmation box on screen (`0x9D400000`), logs `[STAGE3]` confirmation to pstore (`0xA0000000`), and parks in WFE.

### 5.3 Stage 4: Live XNU Mach-O Kernel Bootstrap
- **Device Tree Generation (`tools/mkadt.py`)**: Author SDM660 device tree profile with 4 Gold CPU nodes (`0x100..0x103`), GICv3 interrupt controller (`0x17A00000`), 19.2 MHz timer, simplefb framebuffer (`0x9D400000`), and 3.375 GB DRAM range (`0xa4000000 - 0x17c000000`).
- **Mach-O Payload Construction (`tools/mkpayload.py`)**: Pack prelinked Mach-O kernel segments (`__TEXT`, `__DATA`, `__KLD`, `__PRELINK_TEXT`) aligned to 32 MB boundaries with serialized ADT.
- **Boot Arguments**: `debug=0x14e serial=0x0 cpus=4 -v keepsyms=1 rd=emmcroot0 fb=0x9d400000:1080:2340:4320`.
- **Early Console**: Simplefb driver paints kernel boot messages directly to display; console muted via `sweetfb_noconsole=1` once userspace starts.

### 5.4 Phase 3: eMMC Storage Bringup & Root Filesystem Mount ([`EMMC_DESIGN_PREP.md`](file:///c:/Users/Phoenix/Documents/ios-lavender/docs/lavender/EMMC_DESIGN_PREP.md))
- **Controller Probe**: Read-only probe of SDCC1 SDHCI registers at `0x0C0C4000` (vendor version, capabilities, clock divider).
- **EXT_CSD Extraction**: Extract `EXT_CSD` register block to establish bus width (8-bit DDR50/HS200/HS400) and partition configuration.
- **Write-Fence Architecture**: Software boundary ensures all write commands outside the `userdata` sector bounds panic the kernel immediately, protecting bootloaders, modem, and recovery partitions.
- **Root Filesystem Mount**: Mount unsealed HFS+ volume from `userdata` as BSD root device (`rd=emmcroot0`).

### 5.5 Phase 4: iOS Userspace Initialization & Peripherals
- **System Daemons**: Launch `launchd` (PID 1), parse plists, initialize `devfs`, mount bindfs paths.
- **Security & AMFI Bypass**: Relaxes entitlement checks (`0025`, `0035`), forces `CS_SIGNED` (`0036`), and provides dummy `AppleKeyStore` (`0038`) allowing systembag decryption without Apple Secure Enclave (SEP).
- **SpringBoard & UI**: Start `backboardd` and `SpringBoard`. SweetSurface wraps client memory into software OpenGL surfaces (`0131-0139`) with empty `IOAcceleratorES` (`0138`).
- **Peripherals**: PM660 SPMI physical keys (`sweet_keys.c`), Shenchao touch over BLSP QUP I2C (`sweet_touch.c`), and USB networking (`0072-0077`).

---

## 6. Prebuilt Artifacts & Hardware Verification Inventory

### 6.1 Complete Bootable Artifact Checklist (`shim/out/`)

| Image Artifact | Size (Bytes) | SHA-256 Hash | Target Phase / Purpose | Clearance Status |
|---|---|---|---|---|
| `stage1b-boot-gz-ramdisk.img` | 536,576 | `3774105b03ca6355ed5bb61d9ef6df377633ef6aa2e22d328c4848273c9205ec` | **Stage 1b**: 16 KB MMU Identity Test | **`CONFIRMED (PASSED)`** |
| `stage1b-boot-gz.img` | 532,480 | `0f831e7d35d9aff9b656f4c86b9ccf455bd10434a5ef773e5a6d3ee50fc6d1be` | Stage 1b (no ramdisk variant) | Prebuilt / Verified |
| `stage1b-boot-ramdisk.img` | 741,376 | `0437a7fc3d011f549b1c65821ad66e24e341c96e748916a3fe9de10b76be47fc` | Stage 1b (uncompressed variant) | Prebuilt / Verified |
| `stage1b-boot.img` | 737,280 | `ddd6362c474ef2891c67d6455ecc6d816fbe4794ba6f3b99bd6657fd3d124c12` | Stage 1b (raw Image variant) | Prebuilt / Verified |
| `stage1a-boot-gz-ramdisk.img` (Tested) | 536,576 | `570e65feae2703f2c6183b452dd4e299f76aa2337f824e745c0ff2ed53047899` | **Stage 1a**: Gold SMP Wakeup | **`CONFIRMED (PASSED)`** |
| `stage1a-boot-gz-ramdisk.img` (Rebuilt) | 536,576 | `8b4b138e856d5cb29cd112e2d391bb0255b446eb112deb63f1a9f29366f853e3` | Stage 1a (post-mask bug fix) | Prebuilt / Verified |
| `stage0c-boot-gz-20m.img` (Rebuilt) | 21,499,904 | `b4bf8ff6e74582cf4383597c2fdda32a294afcd8e31850e2b07257f7de1d2829` | **Stage 0c**: 20 MB Pattern Ramdisk | Ready for Hardware Boot |
| `stage0c-boot-gz-64m.img` | 67,637,248 | `b3b88faeb909c8267e1b9dfcbe8a7e46b060639e7a5a7d1f3b1e6548b0f00677` | **Stage 2b**: 64 MB Upper Bound Probe | Ready for Hardware Boot |
| `stage0c-boot-gz-160m.img` | 168,300,544 | `29be2af1e7c8b1e6adef89cd8ccc1b0fe671e66e0a284e7875f95b8646ae8ce0` | **Stage 2b**: 160 MB Upper Bound Probe | Ready for Hardware Boot |
| `stage0b-boot-gz-ramdisk.img` | 536,576 | `9cb55877c229db9b9f712f5a04f05151527fc897d28c346aa0a0dfc039dbbc21` | **Stage 0b**: PSCI & Gold Core 4 | **`CONFIRMED (PASSED)`** |
| `stage0-boot-gz-ramdisk.img` | 536,576 | `24bf30062bc44fb5eec3291255da1fa1146747bc561fa56d8126e84db8e3f421` | **Stage 0**: Display & Pstore Baseline | **`CONFIRMED (PASSED)`** |

### 6.2 Hardware Knowledge Matrix: Confirmed vs Unverified vs Unknown

```
CONFIRMED (Hardware Proven):
├── ABL Bootloader Format: v0/v1/v2 accepted via fastboot boot; entry PC 0x80080000 at EL1
├── Continuous Splash FB: 0x9D400000, 1080x2340, 32-bit linear XRGB, stride 4320 bytes
├── Persistent Ramoops: 0xA0000000 (4 MB, console zone base 0xa0000000, 'DBGC' signature)
├── Architectural Counter: CNTFRQ_EL0 = 19.2 MHz (0x0124F800), runs at EL1
├── PSCI Firmware: Version 1.0 (0x10000), conduit smc, CPU_ON_64 functional
├── Boot Silver Core 0: MIDR 0x51AF8014, TGran16 = 0 (4 KB only)
├── Gold Cluster (0x100..0x103): All 4 cores functional, MIDR 0x51AF8002, TGran16 = 1
├── 16 KB Granule MMU: SCTLR_EL1 0x00C01805, TCR 0x2759CB51C, TTBR0 0x80090000 active on Gold 0x100
├── Large Ramdisk Ingestion: 20 MB accepted by ABL at 0x841FF000 - 0x855FF000
└── Boot Image Buffer: Discovered in RAM at 0x11E4C0000 (reclaimable DRAM)

UNVERIFIED (Pending Register / Hardware Diagnostic):
├── Large Ramdisk Ingestion Upper Bound (>20 MB): Stage 2b probe (64 MB / 160 MB)
├── Ramdisk Data Integrity (Position Pattern): Stage 0c test with 0x1FF800 formula
├── GICv3 MMIO Access: GICD 0x17A00000, GICR 0x17B00000 (Stage 2a probe)
├── GIC CPU System Register Interface: ICC_SRE_EL1 readability (Stage 2a probe)
├── Physical vs Virtual Timer at EL1: CNTP vs CNTV ISTATUS countdown (Stage 2a probe)
├── Timer PPI Routing: PPI 18 vs PPI 19 (Stage 2a probe)
├── Meaning of HAS_PSCI_MEMPROTECT_FAILING_ERRATA: Present in NazgulPkg.dsc.inc, impact unverified
└── Anti-Rollback (ARB) Fuse Index: Never flash MIUI < 12.5.3

UNKNOWN (To Be Probed in Phase 3):
├── EXT_CSD Register State: eMMC partition configuration & bus widths (ext_csd.txt is 0 B)
└── Bootloader eMMC Clock & Power State: SDCC1 register accessibility (Risk R7)
```

---

## 7. Next Concrete Actions

1. **Review & Approval of Stage 2 Plan**: User reviews [`docs/lavender/STAGE2_PLAN.md`](file:///c:/Users/Phoenix/Documents/ios-lavender/docs/lavender/STAGE2_PLAN.md) covering GICv3 and Architectural Timer read-only diagnostic specifications.
2. **Execution of Stage 2a Diagnostic Shim**: Upon clearance, compile and build `stage2a-boot-gz-ramdisk.img` to probe `GICD_TYPER`, `GICD_PIDR2`, `GICR_TYPER`, `ICC_SRE_EL1`, and `CNTV` vs `CNTP` countdown behavior.
3. **Optional Stage 0c Ingestion Upper Bound Boot**: Boot `stage0c-boot-gz-20m.img` (`b4bf8ff6...`) or upper-bound variants (64 MB / 160 MB) to verify bit-level ramdisk transfer integrity via formula `(O << 10) + 0x1FF800`.
4. **Execution of Stage 3 Fake-Kernel Handoff**: Implement and build Stage 3 payload handoff shim based on [`docs/lavender/STAGE3_PLAN.md`](file:///c:/Users/Phoenix/Documents/ios-lavender/docs/lavender/STAGE3_PLAN.md) to prove end-to-end bootstrap protocol prior to compiling XNU.

---

*Document compiled from verified hardware logs, commit history, and technical plans on branch `lavender`.*
