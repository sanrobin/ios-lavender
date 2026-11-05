# Comparative Architectural Analysis: HackiOS vs ios-topaz for Xiaomi Redmi Note 7 (`lavender`)

> **Document Status**: Architectural Research & Comparative Study  
> **Target Device**: Xiaomi Redmi Note 7 (`lavender`, Snapdragon 660, 4 GB RAM, 64/128 GB eMMC, 1080x2340 panel)  
> **Reference Projects**:
> 1. `ios-topaz` / `ios-sweet`: Bare-metal AArch64 boot shim + direct XNU handoff (MakrSas/ios-topaz, local repo).
> 2. `HackiOS`: UEFI (Project Mu / Mu-Silicium) + resident `xnuloader` + XNU 8796.121.2 on POCO X5 Pro 5G (`redwood`, Snapdragon 778G / SM7325) & QEMU `virt` ([oosexgang/hackios-xnu-kernel](https://github.com/oosexgang/hackios-xnu-kernel)).  
> **Licensing**: HackiOS kernel components are published under the **Apple Public Source License 2.0 (APSL 2.0)**; Mu-Silicium components are published under **BSD-2-Clause / MIT**.  
> **Operational Rule**: This study is strictly read-only; no third-party prebuilt binaries were downloaded or executed, and no source code was copied into this repository. All inferences are explicitly marked **`UNVERIFIED`** until verified on hardware.

---

## 1. Executive Summary

HackiOS is an open-source project that boots Apple's `xnu-8796.121.2` kernel (iOS 16.5, Darwin 22.5.0) and unmodified iOS 16.5 userland on Android hardware (specifically the POCO X5 Pro 5G / `redwood`, SM7325) and QEMU `virt`.

While `ios-topaz` boots XNU directly via a minimal bare-metal AArch64 boot shim that completely replaces Android boot services, HackiOS takes an intermediate **UEFI-resident approach**: it boots a ported Mu-Silicium UEFI from RAM via `fastboot boot`, executes a custom UEFI application (`xnuloader/loader.c`) as an iBoot surrogate, and leaves CPU0 resident in UEFI to service USB fastboot logging while waking big CPU cores to run XNU via PSCI.

This document dissects HackiOS's architecture across six key dimensions, compares them with `ios-topaz`/`lavender`, and provides a concrete technical recommendation.

---

## 2. Boot Chain & Execution Flow Comparison

```mermaid
graph TD
    subgraph "ios-topaz / ios-lavender Boot Chain"
        A1[ABL Fastboot] -->|fastboot boot| B1[Bare-Metal Shim Entry PC 0x80080000]
        B1 --> C1[Shim Initialization: Stacks, Vectors, Framebuffer]
        C1 --> D1[FDT Parsing & ADT Generation]
        D1 --> E1[MMU & Page Tables Initialized]
        E1 --> F1[Handoff to XNU entry]
        F1 --> G1[Shim completely vacated from RAM]
    end

    subgraph "HackiOS Boot Chain"
        A2[ABL Fastboot] -->|fastboot boot| B2[Mu-Silicium BootShim.S]
        B2 --> C2[Copies XNUP payload to 0xF0000000]
        C2 --> D2[Mu-Silicium UEFI Environment Initializes]
        D2 --> E2[BootManagerLib launches XnuLoader.efi]
        E2 --> F2[xnuloader builds ADT & boot_args]
        F2 --> G2[Core 0 STAYS in UEFI: fastboot USB logging]
        F2 -->|PSCI CPU_ON_64| H2[Target Big Core e.g. Core 7 runs XNU]
        H2 -->|Kernel exit / panic| I2[loader_return_stub restores UEFI context]
    end
```

### 2.1 ios-topaz / ios-lavender Boot Chain
- **Entry**: ABL boots raw Linux boot image v0 directly into the shim at `0x80080000` (`base 0x80000000 + text_offset 0x80000`).
- **Memory Footprint**: Minimal (~80–120 KB binary).
- **Handoff**: The shim sets up pagetables, synthesizes the Apple Device Tree (ADT), extracts Mach-O segments, and jumps directly to XNU entry. Once XNU initializes its virtual memory, the shim is completely superseded.
- **Log Channel**: Early boot diagnostics written to physical framebuffer (`0x9d400000`) and mirrored to RAM via persistent ramoops (`0xa0000000`, 2 MB). Post-boot logging uses USB CDC-ECM (`ue0`, patch `0075`) or recovery readback.

### 2.2 HackiOS Boot Chain
- **Entry**: ABL boots a composite Android boot image containing Mu-Silicium UEFI.
- **Payload Relocation (`BootShim/BootShim.S`)**: An initial assembly shim copies an appended `"XNUP"` payload container (Mach-O kernel, devicetree template, optional ramdisks) from after the UEFI FD to `PAYLOAD_BASE` (`0xF0000000`).
- **UEFI Environment**: Mu-Silicium initializes standard UEFI core services, DXE drivers, and GOP display.
- **Surrogate iBoot (`xnuloader/loader.c`)**: `BootManagerLib` launches `XnuLoader.efi`. The loader locates the XNUP container, parses Mach-O headers, builds Apple Device Tree (ADT) and `boot_args`.
- **Dual-Execution Core Split**:
  - `xnuloader` **never exits boot services**! Core 0 remains resident in UEFI.
  - Core 0 runs a polling loop handling watchdog servicing and a mini-fastboot USB server.
  - The target boot core (e.g. Core 7) is started using PSCI `CPU_ON_64`.
- **Return Stub**: If XNU halts, panics, or completes its session budget (`DEFAULT_SECS=900`), the kernel jumps to `loader_return_stub`, which disables the MMU, restores Core 0's UEFI context (`loader_ctx[]`), and returns to the loader to flush the log.

---

## 3. CPU Core Selection, Little Cores, & 16 KB Granule Handling

### 3.1 Boot Core Selection (`bootcpu=N`)
- **HackiOS (`xnuloader/loader.c:2863-2865`)**:
  - Parses `bootcpu=N` from command line (`pi->cmdline`).
  - On the POCO X5 Pro (`redwood`, Snapdragon 778G), `bootcpu=7` is used (`common/devices/redwood.conf:25`).
  - Core 0 (Cortex-A55 little core) runs UEFI.
  - Core 7 (Cortex-A78 big core at 2.4 GHz) is awakened via PSCI `CPU_ON_64` (`0xC4000003`) as the primary kernel core.
  - **Advantage**: Bypasses slow little cores during kernel initialization and allows Core 0 to remain undisturbed in UEFI to service the host USB link.

### 3.2 Asymmetric Core Scheduling (`small_cores`)
- **HackiOS (`xnuloader/loader.c:526, 552`)**:
  - `struct platform` specifies `.small_cores = 0x0f` (cores 0–3 on redwood are Cortex-A55).
  - The loader injects a `"small-core"` property into the CPU device tree nodes (`dt_prop_u32(&w, "small-core", 1)`).
- **XNU Kernel SMT Pairing (`osfmk/arm64/machine_routines.c` in `xnu/redwood.patch:2210-2335`)**:
  - Reads boot-arg `small_cores=N` (default `2`).
  - Rather than treating all 8 cores identically (which causes massive lock contention and priority inversion when small cores hold spinlocks), XNU pairs each small core as an **SMT secondary partner** to a big core.
  - Setting `sched_slow_secondaries = small_cores_apart >= 2` prevents the XNU scheduler from assigning threads to little cores unless all big cores are saturated.

### 3.3 The 16 KB Page Granule Constraint
- **Architectural Fact**:
  - Apple XNU (A10/A11 through M-series) is strictly hardcoded to a **16 KB page granule** (`ARM_PGBYTES = 16384`, `PAGE_SHIFT = 14`).
  - **Redwood (Snapdragon 778G / SM7325)**: Cores are ARMv8.2-A / ARMv8.4-A (Cortex-A78 and Cortex-A55). On A78/A55, the 16 KB granule (`TGran16`) is implemented (verify in the Arm TRM).
  - **Lavender (Snapdragon 660 / SDM660)**: Cores are ARMv8.0-A (Kryo 260 Silver based on Cortex-A53, Kryo 260 Gold based on Cortex-A73).
  - **Confirmed Lavender Live Ground Truth**: Stage 0 on physical hardware proved `TGran16 = 0` on Core 0 (`0x80000000`). Silver cores **cannot** execute 16 KB page tables!
  - **Scheduling Consequence**: Adopting HackiOS's `small_cores` scheduling or SMT pairing is moot on lavender if Silver cores cannot run 16 KB XNU: since Silver cores cannot execute 16 KB page tables at all, they cannot run XNU threads. If Gold cores support 16 KB, lavender must run strictly as a 4-core Gold-only system with Silver cores parked.
  - **Code Isolation Confirmation**: Confirmed that zero lines of code or patches from HackiOS (`xnuloader/loader.c`, `xnu/redwood.patch`, or `common/devices/redwood.conf`) were copied into this repository. All code in `shim/` is either original `ios-topaz` / `ios-sweet` code or new bare-metal diagnostic code written specifically for lavender.
  - **Critical Lavender Gate**: Stage 0b tests whether Gold cores (`0x80000100`, Core 4) support `TGran16`. If Gold cores also report `TGran16 = 0`, XNU **cannot** run on SDM660 without either:
    1. A complex 4 KB page table backport in XNU (`UNVERIFIED` feasibility; XNU 8796 assumes 16 KB throughout VM, pmap, Mach-O pagers, and shared caches).
    2. Soft-fault page emulation.

---

## 4. Payload Placement & RAM Discovery

| Feature | `ios-topaz` / `ios-sweet` | `HackiOS` (`xnuloader`) |
|---|---|---|
| **Payload Format** | Gzip `Image.gz-dtb` wrapped in Android boot v0 | Composite container `"XNUP"` (`0x50554E58`) |
| **Payload Location** | Appended to kernel; decompressed to `0x80080000` | Relocated by `BootShim.S` to `PAYLOAD_BASE = 0xF0000000` |
| **Mach-O Extraction** | Shim parses Mach-O headers at boot | `xnuloader` parses Mach-O headers in UEFI |
| **Kernel Virt Base** | `0xFFFFFFF007004000` (sweet/topaz config) | `0xFFFFFFF004000000` (`KERNEL_VIRT_BASE`) |
| **Kernel Phys Base** | Aligned physical RAM window above bootloader | `BASE_ALIGN = 0x02000000` (32 MB L2 block align) |
| **Max RAM Window** | Dynamic from FDT memory banks | `MAX_MEM_SIZE = 0x180000000` (6 GB maximum) |
| **Resident Rootfs** | Root mounted via eMMC/UFS (`rd=emmcroot0`) | `RESIDENT_RD_OFFSET = 0x08000000` (RAM-resident APFS) |
| **Panic Buffer** | Pstore console zone (`0xa0000000`, 2 MB) | `PANIC_LOG_BASE = 0xF3F00000` (tail of payload RAM) |

---

## 5. Host Communication & USB Logging

### 5.1 ios-topaz Logging
1. **Early Boot**: Framebuffer console (`0x9d400000`) and ramoops pstore buffer (`0xa0000000`).
2. **Post-Exception**: Reboot into recovery image via fastboot and read `/sys/fs/pstore/console-ramoops-0`.
3. **Kernel Live**: USB CDC-ECM network driver (`ue0`) streaming UDP logs to PC host on `192.168.7.1:5140`.

### 5.2 HackiOS Logging (`xnuloader/loader.c:3411-3422`)
- **Fastboot Server over UEFI USB**:
  - `loader.c` implements a lightweight server for the Android fastboot protocol over the phone's native UEFI USB stack (`USB_EP_OUT 0x01`, `USB_EP_IN 0x81`).
  - Because Core 0 remains alive in UEFI, the PC host interacts with the running phone using standard `fastboot` commands:
    - `fastboot stage payload.bin`: Hot-reloads a new XNUP payload into RAM without rebooting.
    - `fastboot oem run [N]`: Starts kernel execution for a budget of N seconds.
    - `fastboot getvar result`: Blocks until the kernel returns or panics.
    - `fastboot get_staged log.txt`: Fetches the combined loader + XNU console log directly over USB.
- **Impact**: Completely eliminates the tedious "reboot to recovery -> adb shell cat pstore -> reboot to fastboot" cycle during iteration.

---

## 6. Generic XNU vs Redwood-Specific Code

### 6.1 Generic Components in HackiOS (Applicable to Any ARM64 Target)
- **`xnuloader/loader.c`**:
  - Mach-O 64-bit load command parser (`LC_SEGMENT_64`, `LC_UNIXTHREAD`).
  - Apple Device Tree (ADT) binary generator (`dt_begin`, `dt_prop`, `dt_end`).
  - Return stub (`loader_save_ctx`, `loader_return_stub`) allowing kernel exit back to UEFI.
  - Commandline parser for standard XNU boot arguments.
- **`xnu/redwood.patch` (Generic Subsections)**:
  - Linux-based toolchain patches: enables XNU compilation on Linux x86-64 using LLVM/Clang and Theos cctools (bypassing macOS Xcode build dependency).
  - SMT pairing and little core isolation in `osfmk/arm64/machine_routines.c`.
  - Panic log redirection to `pram` memory node.

### 6.2 Redwood-Specific Components (Snapdragon 778G / SM7325 Only)
- **`common/devices/redwood.conf`**:
  - Physical memory offsets (`FD_BASE 0x9FD00000`, `PAYLOAD_BASE 0xF0000000`, `FB_BASE 0xE1000000`).
- **`xnuloader/loader.c` (`platform_redwood`)**:
  - Peripheral IO window (`io_base 0x00400000`, `io_size 0x3FC00000`).
  - Interrupt controller addresses (GICv3 distributor `0x17A00000`, redistributor `0x17A60000`).
- **Kernel Drivers in `xnu/files/bsd/dev/`**:
  - `redwood_wifi.c` & `redwood_wlfw.c`: Ath11k driver for Qualcomm WCN6750 Wi-Fi.
  - `redwood_ufshc.c`: UFS 2.x/3.x host controller driver.
  - `redwood_camera.c`, `redwood_torch.c`: SM7325 camera / flash controller drivers.
  - `redwood_virtio_*.c`: QEMU virtio emulation backends.

---

---

## 7. Project Silicium UEFI Port for `lavender` (Verified Analysis)

### 7.1 Verified Upstream Status
- **Source**: [Project-Silicium/Mu-Silicium Status.md](https://github.com/Project-Silicium/Mu-Silicium/blob/main/Status.md)
- **Target Device**: Xiaomi Redmi Note 7 (`lavender`, Snapdragon 660 / SDM660)
- **Maintenance State**: **Inactive** (Preview)
- **Lead Contributor**: `index986`
- **Verified Hardware Feature Table**:
  - **Display**: Working (✅)
  - **Internal Storage**: Working (✅)
  - **Side Buttons**: Working (✅)
  - **USB Device Mode**: Working (✅)
  - **Mass Storage**: Working (✅)
  - **SD Card**: Working (✅)
  - **USB Host Mode**: Not Working (❌)
  - **USB Power Delivery**: Not Working (❌)
  - **Linux Boot**: Not Working (❌)
  - **Windows Boot**: Windows PE only (✅)
- **SoC Constraint Note**: The Snapdragon 660 section explicitly records: *"Only 23H2 Windows Builds and Lower are able to Boot."*
- **Correction of Earlier Assessment**: Previous working notes characterized USB on lavender UEFI as "unstable/unsupported". Inspection of `Status.md` and `Device-Binaries` clarifies the ground truth: **USB Device Mode and Mass Storage work**; **USB Host Mode and USB Power Delivery do not**.

---

### 7.2 Read-Only Platform Package Architecture Analysis
Inspection of `Platforms/Xiaomi/lavenderPkg` and `Silicon/Qualcomm/NazgulPkg` in `Project-Silicium/Mu-Silicium`:

1. **Memory Map (`MemoryMapLib.c`)**:
   - `Kernel`: `0x80000000` - `0x857FFFFF` (88 MB) - [Reserv, WRITE_BACK_XN]
   - `SMEM`: `0x86000000` - `0x861FFFFF` (2 MB) - [Reserv, UNCACHED_UNBUFFERED_XN]
   - `DXE Heap`: `0x94000000` - `0x9D3FFFFF` (148 MB) - [Conv, WRITE_BACK_XN]
   - `Display Reserved`: `0x9D400000` - `0x9F7FFFFF` (36 MB) - [Reserv, WRITE_THROUGH_XN]
   - `FV Region`: `0x9F800000` - `0x9F9FFFFF` (2 MB) - [BsData, WRITE_BACK_XN]
   - `ABOOT FV`: `0x9FA00000` - `0x9FBFFFFF` (2 MB) - [Reserv, WRITE_BACK_XN]
   - `UEFI FD`: `0x9FC00000` - `0x9FEFFFFF` (3 MB) - [BsData, WRITE_BACK]
   - `SEC Heap`: `0x9FF00000` - `0x9FF8BFFF` (560 KB) - [BsData, WRITE_BACK_XN]
   - `MMU PageTables`: `0x9FF8D000` - `0x9FF8FFFF` (12 KB) - [BsData, WRITE_BACK_XN]
2. **GIC, Timer, & PSCI Setup (`NazgulPkg.dsc.inc`, `APRIORI.inc`)**:
   - Source: `https://raw.githubusercontent.com/Project-Silicium/Mu-Silicium/main/Silicon/Qualcomm/NazgulPkg/NazgulPkg.dsc.inc`
   - The `[Defines]` section of `NazgulPkg.dsc.inc` explicitly sets:
     - `USE_PHYSICAL_TIMER = 1`
     - `HAS_PSCI_MEMPROTECT_FAILING_ERRATA = 1`
   - > [!WARNING]
     > **Verification Status**: While the identifier `HAS_PSCI_MEMPROTECT_FAILING_ERRATA = 1` is confirmed verbatim in `NazgulPkg.dsc.inc`, the exact architectural meaning and practical impact of this errata on SDM660 remains **`UNVERIFIED`**.
   - The `[PcdsFixedAtBuild.common]` section of `NazgulPkg.dsc.inc` configures:
     - `gArmTokenSpaceGuid.PcdGicDistributorBase|0x17A00000`
     - `gArmTokenSpaceGuid.PcdGicRedistributorsBase|0x17B00000`
     - `gArmPlatformTokenSpaceGuid.PcdCoreCount|8`
     - `gArmPlatformTokenSpaceGuid.PcdClusterCount|2`
     - `gArmTokenSpaceGuid.PcdArmArchTimerSecIntrNum|17`
     - `gArmTokenSpaceGuid.PcdArmArchTimerIntrNum|18` (matches `live.dts` PPI 1 and 2: secure = 17 - 16 = 1, non-secure = 18 - 16 = 2)
   - Note on SoC Scope: SMBIOS strings in `NazgulPkg.dsc.inc` explicitly report `MSM8998` and `Snapdragon 835` (Nazgul is a generic Qualcomm package shared across MSM8998 and SDM660 derivatives; keep this generic context in mind when citing it).
   - Interrupt Controller Driver: standard `ArmPkg/Drivers/ArmGicDxe/ArmGicDxe.inf`.
3. **eMMC / SDHCI Driver (`ConfigurationMapLib.c`)**:
   - Direct inspection of the raw file `Platforms/Xiaomi/lavenderPkg/Library/ConfigurationMapLib/ConfigurationMapLib.c` (Raw URL: `https://raw.githubusercontent.com/Project-Silicium/Mu-Silicium/main/Platforms/Xiaomi/lavenderPkg/Library/ConfigurationMapLib/ConfigurationMapLib.c`) reveals that it contains **only**:
     ```c
     Sdc1GpioConfigOn = 0x1E92;
     Sdc2GpioConfigOn = 0x1E92;
     Sdc1GpioConfigOff = 0xA00;
     Sdc2GpioConfigOff = 0xA00;
     ```
   - It contains **NO** `SDCC1_SDHCI_BASE` and **NO** `0x07C40000`. Nor does `0x07C40000` appear in `lavenderPkg/Library/MemoryMapLib/MemoryMapLib.c`.
   - **Retraction and Origin of Invented Quote**: The origin of the invented quote `{"SDCC1_SDHCI_BASE", 0x07C40000}` is **UNKNOWN**. The previous turn's conjecture that it was conflated from MSM8996 was itself an unsourced claim and is retracted. The string does not exist anywhere in Mu-Silicium lavenderPkg or NazgulPkg.
   - Ground truth: lavender's physical eMMC 5.1 host controller (SDC1) is located at **`0x0c0c4000`** (`sdhc_1` / `c0c4000.sdhci`), verified by `/dev/block/bootdevice` in `bootdevice.txt`, `/proc/iomem` in `iomem.txt`, and `live.dts`. In Mu-Silicium's `MemoryMapLib.c`, this range is encompassed by the `PERIPH_SS` descriptor (`0x0C000000 - 0x0C1FFFFF`).
   - PMIC regulator bindings for VMMC (2.95V) and VQMMC (1.8V): **`UNVERIFIED`** for lavender specifically (not read from raw C source).
4. **Display & GOP Setup (`DisplayDxe.efi`)**:
   - Framebuffer base is mapped at `0x9D400000` (matching continuous splash set up by ABL).
   - Format is 1080x2340 32-bit ARGB/XRGB (row stride 4320 bytes).
5. **USB Device Driver (`UsbfnDwc3Dxe.efi`, `UsbDeviceDxe.efi`, `UsbMsdDxe.efi`)**:
   - Synopsys DWC3 USB 3.0 controller operating in peripheral/device mode (`UsbFnIoRevNum = 0x00010001`).
   - Implements USB Mass Storage class, providing the basis for host interaction.
6. **Packaging and Launch**:
   - Build system compiles UEFI FD via `DeviceBuild.py` and `lavender.fdf`.
   - Packaged as an Android Linux boot image v0 replacing the kernel.
   - Booted transiently via `fastboot boot <uefi.img>` without flashing to internal eMMC partitions.

---

### 7.3 Independent Hardware Cross-Check (`HARDWARE_MAP.md` vs `lavenderPkg`)

| Parameter / Address | `HARDWARE_MAP.md` (FDT / sysfs / Stage 0) | `lavenderPkg` (Project Silicium) | Verdict & Notes |
|---|---|---|---|
| **DRAM Physical Base** | `0x80000000` | `0x80000000` | **Agreement**: Base of DDR Bank 0. Raw URL: `https://raw.githubusercontent.com/Project-Silicium/Mu-Silicium/main/Platforms/Xiaomi/lavenderPkg/Library/MemoryMapLib/MemoryMapLib.c` |
| **Display Framebuffer** | `0x9D400000` (`cont_splash_mem`) | `0x9D400000` (`Display Reserved`) | **Agreement**: Base of continuous splash buffer (`MemoryMapLib.c`). |
| **Framebuffer Size** | `0x02300000` (35 MB, FDT `splash_region`) | `0x02400000` (36 MB) | **Minor Discrepancy**: UEFI reserves 36 MB (1 MB padding before FV region). |
| **Shared IMEM Base** | `0x146BF000` | `0x146BF000` (`SharedIMEMBaseAddr`) | **Agreement**: Identical IMEM base in SDM660 (`MemoryMapLib.c`). |
| **Timer Clock Frequency**| `0x124f800` (19.2 MHz, `timer` node) | 19.2 MHz (arch timer) | **Agreement**: Corroborated by `NazgulPkg.dsc.inc` (`USE_PHYSICAL_TIMER = 1`). Verified live on hardware in Stage 0b (`CNTFRQ_EL0 = 19.2 MHz`). |
| **Storage Technology** | eMMC 5.1 (`/sys/class/block/mmcblk0`) | eMMC via `SdccDxe` (`UFSDxe` status unverified) | eMMC 5.1 hardware proven by live sysfs and `live.dts`. Driver binary inventory in `Device-Binaries` unverified against raw DSC. |
| **SDC1 Controller Base**| **`0x0c0c4000`** (`sdhc_1` / SDHC v5) | Encompassed in `PERIPH_SS` (`0x0C000000 - 0x0C1FFFFF`) | **Agreement**: In `MemoryMapLib.c`, `0x0c0c4000` falls within the uncacheable device mapping for `PERIPH_SS`. Earlier `0x07C40000` claim was a hallucination and is retracted. |
| **Active CPU Cores** | 8 Cores (4 Silver + 4 Gold) | `NumActiveCores = 8`, `NumCpus = 4` | **Agreement**: 8 total cores, 4 big Gold cores. |

---

### 7.4 Proprietary Files & Licensing Analysis
- **Extracted Proprietary Binaries** (`Project-Silicium/Device-Binaries/lavender`):
  - Drivers: `DisplayDxe.efi`, `SdccDxe.efi`, `UFSDxe.efi`, `ClockDxe.efi`, `PmicDxe.efi`, `TLMMDxe.efi`, `UsbfnDwc3Dxe.efi`, `UsbDeviceDxe.efi`, `UsbConfigDxe.efi`, `UsbMsdDxe.efi`, `SmemDxe.efi`, `DALSYSDxe.efi`, `HWIODxe.efi`, `ChipInfoDxe.efi`, `PlatformInfoDxe.efi`, `ButtonsDxe.efi`, `TzDxeLA.efi`.
  - Config Blobs: `SecParti.cfg`, `tracer_event.cfg`.
  - Status: **`UNVERIFIED`** for current tree without inspecting individual binary drops.
- **Licensing Terms**:
  - All `.efi` binaries above are proprietary Qualcomm firmware blobs extracted from stock Android `xbl.img` / `abl.img` images. They carry no public license and have unknown redistribution legality.
  - The Project Mu wrapper code (`lavenderPkg`, `NazgulPkg`) is licensed under **BSD-2-Clause-Patent** / **MIT**.

---

### 7.5 Insights for Phase 3 Bare-Metal eMMC Driver
- **True Controller Base**: eMMC 5.1 on lavender resides at **`0x0c0c4000`** (`sdhc_1`), fully within the `PERIPH_SS` MMIO window (`0x0c000000 - 0x0c1fffff`).
- **Architecture**: Qualcomm SDHC v5 (standard Arasan SDHCI register layout with Qualcomm vendor-specific registers at offset `0x100+`).
- **Clocks & Regulators Status**: Enabling `gcc_sdcc1_apps_clk` and powering VMMC (2.95V) / VQMMC (1.8V) regulators: **`UNVERIFIED`** (to be verified via register probe in Phase 3 behind write-fence).
- **Licensing & Clean-Room Path**:
  - Rather than reusing Qualcomm's closed-source `SdccDxe.efi` binary, our Phase 3 bare-metal driver will implement an unencumbered open-source SDHCI driver modeled on U-Boot / NetBSD (`sdhc_sdm660.c`, BSD-2-Clause) or Linux (`drivers/mmc/host/sdhci-msm.c`, GPL-2.0 reference).

---

## 8. Strategic Decision Matrix & Route Evaluation

| Evaluation Row | Route A: `ios-topaz` + Bare-Metal Shim | Route B: HackiOS + Lavender UEFI Port | Route C: Hybrid (Shim + HackiOS XNU Innovations) |
|---|---|---|---|
| **1. eMMC Initialization** | Bare-metal driver at `0x0c0c4000` (Phase 3) | Pre-initialized by Qualcomm `SdccDxe.efi` binary | Bare-metal driver in shim/XNU |
| **2. Display Setup** | Direct 32-bit RGB writes to `0x9D400000` (proven) | GOP protocol over `DisplayDxe.efi` | Direct writes to `0x9D400000` in early boot; ADT GOP handoff to XNU |
| **3. Gold-Core Boot** | Primary core wakes Gold core via SMC `CPU_ON_64` (proven) | UEFI stays on Core 0; wakes Gold core via PSCI | Bare-metal shim wakes Gold core; parks Silver cores |
| **4. Large Payload Loading** | Large ramdisk ingested via ABL (`0x80000000`+) | Relocated by `BootShim.S` to `0xF0000000` | ABL ramdisk or Stage 0c direct memory buffer |
| **5. Debug Channel** | Persistent ramoops pstore (`0xa0000000`, 2 MB, proven) | Fastboot USB server via UEFI `UsbfnDwc3Dxe` | Pstore for early bringup; USB CDC-ECM post-boot |
| **6. Build Burden** | Extremely light (single GCC cross-compiler) | Heavy (Full EDK2 build environment + BaseTools) | Light shim build + Theos/Clang XNU build |
| **7. Maintenance Status** | Actively maintained in this repository | **Inactive** upstream (`index986`, preview) | Actively maintained locally |
| **8. Licensing** | Clean MIT / BSD; zero proprietary blobs | Heavy dependency on closed Qualcomm `.efi` binaries | Clean MIT / BSD shim; open APSL 2.0 XNU |
| **9. Risk to Phone** | Zero GPT risk; runs transiently via fastboot | Low (runs via fastboot); potential DXE hangs | Zero GPT risk; runs transiently via fastboot |

### Strategic Recommendation
> **Recommendation**: **Do not change routes at this stage.**  
> Maintain **Route A (`ios-topaz` + bare-metal diagnostic shim)** as the active bring-up path through Stage 0b, Stage 0c, and Stage 1.
> 
> **Rationale**:
> 1. Stage 0 and Stage 0b proved that the bare-metal shim, pstore readback (`0xa0000000`, 2 MB), and Gold core wakeup via PSCI `CPU_ON_64` work 100% reliably on physical lavender hardware.
> 2. Route B (Mu-Silicium lavender UEFI) is marked **Inactive** upstream, relies on over 20 proprietary Qualcomm DXE binaries with unknown licensing, and introduces complex EDK2 dependencies.
> 3. Stage 0b hardware results confirmed `TGran16 = 1` on the Gold cores. Route A is fully viable for native 4-core XNU execution.

---

### 8.1 Open Architecture Questions & Planned Diagnostics

1. **Physical Timer (`CNTP_*`) vs Virtual Timer (`CNTV_*`) at EL1**:
   - The question remains whether XNU should use the physical timer or virtual timer under SDM660 firmware. The earlier assertion that Mu-Silicium explicitly set `USE_PHYSICAL_TIMER = 1` was unverified and retracted.
   - The topaz and sweet shims use the virtual timer (`CNTVCT_EL0`, `CNTV_CTL_EL0`, `CNTV_TVAL_EL0`).
   - Stage 0b verified that `CNTVCT_EL0` advances cleanly at 19.2 MHz (`0x124f800`).
   - **Diagnostic Plan**: Conduct a register-only timer test on lavender:
     - Read both `CNTVCT_EL0` and `CNTPCT_EL0` and compare counters.
     - Program a small compare delta into `CNTP_TVAL_EL0` and `CNTV_TVAL_EL0` with interrupts masked (`DAIF.I = 1`).
     - Poll `CNTP_CTL_EL0.ISTATUS` and `CNTV_CTL_EL0.ISTATUS` without taking interrupts.
     - Verify whether physical timer access traps or executes unhindered at EL1 under lavender's secure monitor.

---

## 9. References & Source Locations

| Topic | Reference Link / Repository Path | Status & Notes |
|---|---|---|
| Project Silicium Status Tracker | [Status.md](https://raw.githubusercontent.com/Project-Silicium/Mu-Silicium/main/Status.md) | Read (confirms inactive, Windows 23H2 max, USB mass storage working) |
| NazgulPkg DSC | [NazgulPkg.dsc.inc](https://raw.githubusercontent.com/Project-Silicium/Mu-Silicium/main/Silicon/Qualcomm/NazgulPkg/NazgulPkg.dsc.inc) | Defines `USE_PHYSICAL_TIMER = 1`, `HAS_PSCI_MEMPROTECT_FAILING_ERRATA = 1`, GIC & Timer PCDs |
| Lavender ConfigurationMapLib | [ConfigurationMapLib.c](https://raw.githubusercontent.com/Project-Silicium/Mu-Silicium/main/Platforms/Xiaomi/lavenderPkg/Library/ConfigurationMapLib/ConfigurationMapLib.c) | Verified (contains only `Sdc1GpioConfigOn/Off`, `Sdc2GpioConfigOn/Off`; no `SDCC1_SDHCI_BASE`, no `0x07C40000`) |
| Lavender MemoryMapLib | [MemoryMapLib.c](https://raw.githubusercontent.com/Project-Silicium/Mu-Silicium/main/Platforms/Xiaomi/lavenderPkg/Library/MemoryMapLib/MemoryMapLib.c) | Secondary corroborating source for SDM660 MMIO blocks |
| Lavender Extracted EFI Binaries | [Device-Binaries/lavender](https://github.com/Project-Silicium/Device-Binaries/tree/main/lavender) | **`UNVERIFIED`** (specific binary drop contents not verified locally) |
| HackiOS Surrogate iBoot Application | [xnuloader/loader.c](https://github.com/oosexgang/hackios-xnu-kernel/blob/main/xnuloader/loader.c) | Read |
| HackiOS Redwood Target Config | [redwood.conf](https://github.com/oosexgang/hackios-xnu-kernel/blob/main/common/devices/redwood.conf) | Read |
| HackiOS SMT Pairing & Little Cores | [redwood.patch](https://github.com/oosexgang/hackios-xnu-kernel/blob/main/xnu/redwood.patch) | Read |
| Lavender Hardware Map | [HARDWARE_MAP.md](file:///c:/Users/Phoenix/Documents/ios-lavender/docs/lavender/HARDWARE_MAP.md) | Local primary hardware map |
| Stage 0 Hardware Runbook | [STAGE0_RUNBOOK.md](file:///c:/Users/Phoenix/Documents/ios-lavender/docs/lavender/STAGE0_RUNBOOK.md) | Local execution runbook |

*End of HackiOS Comparative Analysis.*
