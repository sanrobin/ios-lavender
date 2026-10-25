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
  - **Redwood (Snapdragon 778G / SM7325)**: Cores are ARMv8.2-A / ARMv8.4-A (Cortex-A78 and Cortex-A55). In ARMv8.2+, the 16 KB granule (`TGran16`) is mandatory. Thus, both big and small cores support 16 KB pages natively.
  - **Lavender (Snapdragon 660 / SDM660)**: Cores are ARMv8.0-A (Kryo 260 Silver based on Cortex-A53, Kryo 260 Gold based on Cortex-A73).
  - **Confirmed Lavender Live Ground Truth**: Stage 0 on hardware proved `TGran16 = 0` on Core 0 (`0x80000000`). Silver cores **cannot** execute 16 KB page tables!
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

## 7. Status of Mu-Silicium Support for SDM660 / lavender

- **Upstream Repository Investigation**:
  - Investigation of `Project-Silicium/Mu-Silicium` and `Project-Silicium/Device-Binaries` reveals that **Xiaomi Redmi Note 7 (`lavender`, SDM660)** has an existing port branch (`Mu-Silicium-lavender` / `lavenderPkg`).
  - **Verified Working Components in Mu-Silicium Lavender**:
    - Display output (NT36672A Shenchao panel via GOP framebuffer at `0x9d400000`).
    - Internal storage access (eMMC MMC host controller).
    - Hardware volume/power buttons.
  - **Unsupported / Known Broken in Mu-Silicium Lavender**:
    - USB Host / Device Mode is unstable or unsupported in the lavender UEFI drivers.
    - Status is marked as "Inactive Preview".
  - **Assessment**: While Mu-Silicium lavender exists, its USB device stack is unstable, which would negate HackiOS's primary benefit (the fastboot USB command channel).

---

## 8. Strategic Recommendation for `ios-lavender`

### Comparison Matrix

| Metric | Route A: `ios-topaz` Bare-Metal Shim | Route B: HackiOS UEFI Route | Route C: Hybrid (Recommended) |
|---|---|---|---|
| **Architecture** | Pure bare-metal AArch64 shim | Mu-Silicium UEFI + resident `xnuloader` | Bare-metal shim + HackiOS XNU scheduler patches |
| **Complexity** | Minimal (~2,000 lines C/ASM) | High (EDK2 build system + vendor UEFI blobs) | Moderate |
| **Hardware Fit (SDM660)** | Perfect fit for ARMv8.0-A ABL handoff | High risk on SDM660 UEFI USB stability | Perfect fit |
| **Memory Overhead** | ~120 KB RAM total | ~64 MB RAM (UEFI runtime + drivers) | ~120 KB RAM total |
| **Vendor Blob Reliance** | Zero (only stock DTB needed) | High (`xbl.img` UEFI drivers via UEFIReader) | Zero |
| **Pstore / Log Channel** | **`CONFIRMED`** working on lavender hardware | Requires working UEFI USB stack | **`CONFIRMED`** pstore + USB CDC-ECM |
| **SMP & Big Cores** | Stage 0b testing PSCI CPU_ON | PSCI CPU_ON on bootcpu=N | PSCI CPU_ON on bootcpu=N |
| **16 KB Granule Feasibility** | Subject to Stage 0b Gold core verdict | Subject to Stage 0b Gold core verdict | Subject to Stage 0b Gold core verdict |

### Concrete Recommendation: Route C (Hybrid Approach)

1. **Stay on the Bare-Metal Boot Shim for Lavender Phase 2 & Phase 3**:
   - The bare-metal boot shim is already **`CONFIRMED`** working on physical lavender hardware.
   - Pstore readback (`0xa0000000`, 2 MB) is proven reliable and survives warm fastboot reboots.
   - Mu-Silicium for lavender has broken USB device support and depends on vendor DXE blobs extracted from `xbl.img`, introducing substantial unnecessary instability.
2. **Adopt Selected HackiOS Kernel Innovations into XNU**:
   - **SMT Little Core Isolation**: Adopt the `small_cores` logic from `osfmk/arm64/machine_routines.c` to bind Kryo 260 Silver cores as low-priority SMT companions so they don't bottleneck Kryo 260 Gold cores.
   - **Linux-Based Kernel Build System**: Adopt HackiOS's Theos/Clang build environment for compiling `xnu-8796` directly under Linux/WSL without requiring macOS or Xcode.
   - **Boot-argument Parsing Patterns**: Use HackiOS's `bootcpu=` convention if Stage 0b proves that XNU must be booted directly on Gold Core 4.

---

## 9. References & Source Locations

| Topic | Reference File in `oosexgang/hackios-xnu-kernel` |
|---|---|
| Overview & Supported Hardware | `README.md` |
| New Device Porting Workflow | `docs/PORTING.md` |
| Methodology & False Failure Modes | `docs/checks.md` |
| Mu-Silicium Port & BootShim.S | `uefi/README.md`, `uefi/mu-silicium.patch` |
| XNU Kernel Build & Theos Setup | `xnu/README.md`, `xnu/apply.sh` |
| POCO X5 Pro Target Profile | `common/devices/redwood.conf` |
| Surrogate iBoot Application | `xnuloader/loader.c` |
| Core SMT Pairing & Little Cores | `xnu/redwood.patch` (`osfmk/arm64/machine_routines.c`) |
| Project-Silicium Lavender Port | `Project-Silicium/Mu-Silicium` (`lavenderPkg`), `Project-Silicium/Device-Binaries` |

*End of HackiOS Comparative Analysis.*
