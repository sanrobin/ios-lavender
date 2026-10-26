# Phase 2 Implementation Plan: From Stage 0b to the XNU Entry Point

> **Device**: Xiaomi Redmi Note 7 (`lavender`, Snapdragon 660 / SDM660)  
> **Target**: Apple XNU Kernel (iOS 16, D22AP / iPhone X profile)  
> **Status**: Architectural Plan & Specification (**DOCS ONLY**; No XNU Code; Zero eMMC Writes)  
> **Date**: 2026-10-26  

---

## 1. Executive Summary & Verification Context

Physical execution of Stage 0 and Stage 0b on lavender (`stage0b_ramoops.log`, 2026-10-26) established two decisive hardware realities:
1. **ABL enters on Silver Core 0 (`MPIDR 0x80000000`) with `TGran16 = 0`**:
   - The Cortex-A53 Silver cores **cannot** execute 16 KB-granule memory translation in hardware.
   - Any attempt to run Apple XNU on the Silver cores will immediately trap a translation fault.
2. **Gold Core 0x100 (`MPIDR 0x80000100`) supports 16 KB pages (`TGran16 = 1`)**:
   - The Kryo 260 Gold cores (Cortex-A73 derivative, `MIDR 0x51AF8002`) natively support the 16 KB page granule required by XNU.
   - PSCI 1.0 via SMC conduit (`0xc4000003`) powers up Gold Core 0x100 into EL1 with MMU/caches disabled in <10 milliseconds.

**The Phase 2 Objective**:  
Transition execution from the primary Silver Core 0, configure early hardware state, decompress/relocate the XNU Mach-O payload to `PHYS_BASE = 0xa4000000`, construct the Apple Device Tree (ADT), install 16 KB identity page tables, wake Gold Core 0x100, park all Silver cores permanently in low-power `wfe`, and jump into the XNU master kernel entry point (`start_first_cpu`).

---

## 2. Silver -> Gold Handoff Architecture

### 2.1 Comparison: Topaz Shim vs Lavender Verified Handoff

| Architectural Dimension | `ios-topaz` (Snapdragon 680 / SM6225) | `ios-lavender` (Snapdragon 660 / SDM660) |
|---|---|---|
| **Entry Core** | Enters on Core 0 (A53 Little Core) | Enters on Core 0 (Silver, Kryo 260 Silver r0p4) |
| **Initial Exception Level** | EL2 or EL1 | **`EL1`** (`CurrentEL = 0x1`, verified in Stage 0b) |
| **Translation Granule** | Both Little and Big cores support 4K/64K | **Silver cores: 4K only (`TGran16 = 0`)**<br>**Gold cores: 4K + 16K (`TGran16 = 1`)** |
| **XNU Core Participation**| All 8 cores run XNU (`small_cores` patch) | **4 Gold cores only (`cpus=4`, Gold 0x100..0x103)** |
| **Handoff Mechanism** | Little cores drop to EL1 and participate in SMP | **Silver Core 0 acts purely as a bootloader proxy**, wakes Gold Core 0x100 via PSCI, then permanently parks |
| **PSCI Conduit** | SMC conduit | **SMC conduit strictly enforced** (`live.dts` says "smc") |
| **Handoff Verification** | Hyp drop / PSCI | **Verified live**: `CPU_ON_64` returned `0` (SUCCESS) |

### 2.2 Detailed Handoff Sequence

```mermaid
sequenceDiagram
    autonumber
    participant ABL as Qualcomm ABL
    participant Silver0 as Silver Core 0 (0x000)
    participant TZ as TrustZone (PSCI SMC)
    participant Gold0 as Gold Core 4 (0x100)
    participant XNU as XNU Kernel (start_first_cpu)

    ABL->>Silver0: Jump to 0x80080000 (EL1, MMU/Caches OFF, x0=FDT)
    Note over Silver0: Stage 0b Shim Primary Setup
    Silver0->>Silver0: Initialize pstore (0xa0000000) & Framebuffer (0x9d400000)
    Silver0->>Silver0: Ingest XNU payload from /chosen initrd
    Silver0->>Silver0: Unpack Mach-O kernel & ADT to PHYS_BASE (0xa4000000)
    Silver0->>Silver0: Build 16 KB Page Tables in DRAM (clean to PoC)
    Silver0->>TZ: SMC CPU_ON_64 (target=0x100, entry=gold_entry, ctx=boot_args)
    TZ->>Gold0: Power up core at EL1 (entry=gold_entry, x0=boot_args)
    Note over Gold0: Gold Core Takeover
    Gold0->>Gold0: Set MAIR, TCR_EL1 (TG0=16K), TTBR0_EL1
    Gold0->>Gold0: Enable MMU (SCTLR_EL1.M=1, C=1, I=1)
    Gold0->>Silver0: Store GOLD_ACK in shared struct & send SEV
    Note over Silver0: Master Handoff Complete
    Silver0->>Silver0: Mask all interrupts (DAIF=0x3c0) & loop in WFE
    Gold0->>XNU: Jump to start_first_cpu(boot_args)
```

### 2.3 Core Parking Protocol for Silver Cores (`0x000..0x003`)
- **Primary Core 0**: Once Gold Core 0x100 acknowledges takeover by writing `STG1_XNU_ACK` into the shared handshake struct, Core 0 executes:
  ```assembly
  msr daifset, #0xf     /* Mask all interrupts */
  1:  wfe               /* Wait for event in low-power state */
      b   1b
  ```
- **Companion Silver Cores (`0x001..0x003`)**: Never awakened by PSCI. They remain in hardware-gated low-power retention or power-collapse as left by ABL.
- **Why NOT `PSCI_CPU_OFF`**: In Qualcomm SDM660 firmware, calling `PSCI_CPU_OFF` on Core 0 (the primary architectural boot core) can trigger a system-wide watchdog or power-collapse reset in RPM. Keeping Core 0 parked in `wfe` with MMU off consumes nominal leakage power (<1 mW) and guarantees zero risk to firmware stability.

---

## 3. CPU Execution Topology: Gold-Only SMP (`cpus=4`)

### 3.1 Core Layout
- **Cluster 0 (Silver, Kryo 260 Silver / Cortex-A53)**:
  - `cpu@0` (`0x000`): **PARKED** (`wfe`)
  - `cpu@1` (`0x001`): **OFFLINE** (never woken)
  - `cpu@2` (`0x002`): **OFFLINE** (never woken)
  - `cpu@3` (`0x003`): **OFFLINE** (never woken)
- **Cluster 1 (Gold, Kryo 260 Gold / Cortex-A73 derivative)**:
  - `cpu@100` (`0x100`): **XNU Master Core** (CPU 0 in XNU)
  - `cpu@101` (`0x101`): **XNU Secondary Core** (CPU 1 in XNU)
  - `cpu@102` (`0x102`): **XNU Secondary Core** (CPU 2 in XNU)
  - `cpu@103` (`0x103`): **XNU Secondary Core** (CPU 3 in XNU)

### 3.2 XNU Configuration
- `boot-args`: Includes `cpus=4`.
- Apple Device Tree (`ADT`): Declares exactly 4 `cpu` nodes under `/cpus`:
  - `cpu0`: `reg = <0x100>`
  - `cpu1`: `reg = <0x101>`
  - `cpu2`: `reg = <0x102>`
  - `cpu3`: `reg = <0x103>`
- Secondary Core Wakeup in XNU: XNU's `arm64_cpu_start` invokes standard PSCI `CPU_ON_64` with `0x101`, `0x102`, `0x103`.

---

## 4. Gold Core Early Setup Prior to XNU Entry

Before transferring execution to XNU `start_first_cpu`, Gold Core 0x100 must initialize its architectural state to satisfy the Apple XNU EL1 boot contract:

### 4.1 Memory Attributes: `MAIR_EL1`
- Value: **`0x000000000044FF00`**
  - **Attr0 (`0x00`)**: Device-nGnRnE (MMIO peripherals, GIC, eMMC, Pstore).
  - **Attr1 (`0xFF`)**: Normal Memory, Inner & Outer Write-Back Cacheable, Read & Write Allocate (Kernel code, data, heap, page tables).
  - **Attr2 (`0x44`)**: Normal Memory, Inner & Outer Non-Cacheable (Continuous splash framebuffer).

### 4.2 Translation Control: `TCR_EL1`
- Value: **`0x00000002B51C351C`** (`T0SZ=28`, `TG0=16KB`, `IPS=40bit`, `SH0=Inner`, `IRGN0/ORGN0=WBWA`):
  - `T0SZ = 28`: 36-bit Virtual Address space (`2^(64-28) = 64 GB`). Translation walk starts at **Level 2** (`2048 x 32 MB` blocks).
  - `TG0 = 0b10`: **16 KB translation granule for TTBR0_EL1**.
  - `IPS = 0b010`: 40-bit Physical Address space (matches hardware `PARange = 2`, 1 TB).
  - `SH0 = 0b11`: Inner Shareable coherency.
  - `IRGN0 = 0b01`, `ORGN0 = 0b01`: Normal Write-Back Read-Allocate Write-Allocate Cacheable.
  - `EPD1 = 1`: TTBR1_EL1 translation table walks disabled during early identity stage.

### 4.3 Page Tables (`TTBR0_EL1`)
- Built in DRAM and flushed to Point of Coherency (`dc civac`) before MMU enable.
- Early Identity Map covers:
  1. `0x80080000 - 0x800C0000`: Shim code, stacks, boot_args (Normal WB Inner Shareable).
  2. `0x9D400000 - 0x9F700000`: Display framebuffer (Normal Non-Cacheable).
  3. `0xA0000000 - 0xA03FFFFF`: Persistent ramoops pstore (Device-nGnRnE).
  4. `0xA4000000 - 0x17C000000`: Physical DRAM pool for XNU (Normal WB Inner Shareable).
  5. Peripheral MMIO windows: GIC distributor (`0x17A00000`), SDC1 (`0x0C0C4000`) as Device-nGnRnE.
  - **All other address ranges strictly UNMAPPED (fault)** to eliminate speculative access to Qualcomm secure carveouts.

### 4.4 System Control: `SCTLR_EL1`
- Gold Core enters with `SCTLR_EL1 = 0x00C00800` (MMU, D-Cache, I-Cache off).
- Enable sequence:
  ```c
  uint64_t sctlr = rsr("sctlr_el1");
  sctlr &= ~(SCTLR_A | SCTLR_WXN);    /* Disable strict alignment & WXN */
  sctlr |= SCTLR_M | SCTLR_I | SCTLR_C; /* Enable MMU, I-Cache, D-Cache */
  wsr("sctlr_el1", sctlr);
  __asm__ volatile("isb" ::: "memory");
  ```

### 4.5 Exception Vectors & Stack
- `VBAR_EL1`: Set to early shim exception vectors (`sec_vectors`, 2 KB aligned) before jumping to XNU.
- `SP_EL1`: Configured to top of Gold Core's dedicated 16 KB stack.
- `DAIF`: `0x3C0` (all interrupts masked at entry).

### 4.6 Timer & GIC State
- `CNTFRQ_EL0`: Confirmed at 19.2 MHz (`0x124F800`).
- Virtual vs Physical Timer: Stage 0b verified `CNTVCT_EL0` runs. Register-only timer test will verify `CNTPCT_EL0` access under EL1.
- GIC Configuration: Memory-mapped GICv2/v3 distributor at `0x17A00000`. `ID_AA64PFR0` bit 24 is 0 (ICC system registers not implemented; memory-mapped MMIO access only).

---

## 5. Payload Placement & Ingestion

### 5.1 Packaging via Android Boot Ramdisk
- In Stage 0c, ABL's ability to ingest a ~20 MB payload in the ramdisk slot (`0x81000000`) is validated.
- The monolithic payload `payload.bin` (~16.5 MB) consists of:
  - Apple XNU Mach-O kernel (`mach_kernel`)
  - Mach-O Kernelcache / Prelinked Kernel
  - Apple Device Tree (`ADT.bin`)
  - Static Boot Arguments (`boot_args`)
- The shim dynamically locates the payload in RAM using FDT `/chosen` properties:
  - `linux,initrd-start`
  - `linux,initrd-end`
  *(Proven reliable in Stage 0: ABL placed ramdisk at `0x855fe000`)*.

### 5.2 Relocation to `PHYS_BASE = 0xa4000000`
- Target Physical Base: **`0xa4000000`** (64 MB and 32 MB L2 block aligned).
- Physical Memory Size: **`0xd8000000`** (3,456 MB = 3.375 GB).
- Range: `0xa4000000` to `0x17c000000` (well within physical DDR ceiling `0x17e4bffff`).
- The shim decompresses and relocates the Mach-O segments directly to `0xa4000000`.

---

## 6. Apple Device Tree (`mkadt.py`) Constants for Lavender

The Apple Device Tree generator (`tools/mkadt.py`) constructs the serialized binary ADT passed in `boot_args->deviceTreeP`. For lavender, the hardware constants are:

| ADT Node / Property | Lavender Target Value | Verification Status | Source & Justification |
|---|---|---|---|
| `/model` | `"Qualcomm Technologies, Inc. SDM660 lavender"` | **`CONFIRMED`** | Derived from `live.dts` top-level model. |
| `/target-type` | `"D22AP"` (iPhone X) | **`CONFIRMED`** | Matches userspace root filesystem profile. |
| `/cpus/cpu@100` | `reg = <0x100>`, `efficiency = <0x666>` | **`CONFIRMED`** | Gold Core 4 (`MPIDR 0x80000100`, Kryo 260 Gold). |
| `/cpus/cpu@101` | `reg = <0x101>`, `efficiency = <0x666>` | **`UNVERIFIED`** | Gold Core 5 (to be verified in Stage 1). |
| `/cpus/cpu@102` | `reg = <0x102>`, `efficiency = <0x666>` | **`UNVERIFIED`** | Gold Core 6 (to be verified in Stage 1). |
| `/cpus/cpu@103` | `reg = <0x103>`, `efficiency = <0x666>` | **`UNVERIFIED`** | Gold Core 7 (to be verified in Stage 1). |
| `/arm-io/aic` (Interrupts) | `reg = <0x17a00000 0x10000>` | **`UNVERIFIED`** | SDM660 GIC distributor base (needs live probe). |
| `/arm-io/timer` | `clock-frequency = <19200000>` | **`CONFIRMED`** | 19.2 MHz (`0x124f800`), verified in Stage 0b. |
| `/arm-io/framebuffer` | `reg = <0x9d400000 0x02300000>` | **`CONFIRMED`** | 1080x2340 32-bit XRGB, stride 4320, verified in Stage 0. |
| `/arm-io/storage` | `reg = <0x0c0c4000 0x1000>` | **`CONFIRMED`** | SDC1 eMMC controller (`bootdevice.txt`, `iomem.txt`). |
| `/memory` | `reg = <0xa4000000 0xd8000000>` | **`CONFIRMED`** | 3.375 GB contiguous pool above pstore. |

---

## 7. Boot Arguments (`boot-args`)

The boot string passed to `boot_args->command_line` contains:

```text
debug=0x14e serial=0x0 cpus=4 -v keepsyms=1 rd=emmcroot0 fb=0x9d400000:1080:2340:4320
```

### Argument Breakdown & Rationale:
1. `debug=0x14e`:
   - `DB_HALT` (`0x01`): Do not reboot automatically on kernel panic.
   - `DB_PRT` (`0x02`): Print panic strings to console.
   - `DB_LOG_PI_REQ` (`0x04`): Log panic info.
   - `DB_SLOG` (`0x08`): Output kernel printfs to system log.
   - `DB_PANICLOG_DUMP` (`0x40`): Write panic log to persistent ramoops.
   - `DB_VERBOSE` (`0x100`): Verbose boot logging.
2. `serial=0x0`: Disable serial console output (UART not initialized; display console and pstore are active).
3. `cpus=4`: Restricts XNU to the 4 Gold cores (`0x100..0x103`).
4. `-v`: Verbose boot mode (text output rendered to framebuffer).
5. `keepsyms=1`: Retains kernel symbol names in memory for readable panic stack traces.
6. `rd=emmcroot0`: Designates internal eMMC partition (`userdata`) as the root filesystem.
7. `fb=0x9d400000:1080:2340:4320`: Passes physical framebuffer base, resolution, and row stride.

---

## 8. Artifact & Code Reuse from `ios-topaz` and `ios-sweet`

| Subsystem / Utility | Upstream Source | Lavender Adaptation | Status |
|---|---|---|---|
| **`tools/mkadt.py`** | `ios-topaz` / `ios-sweet` | Replace SM6225/SM7150 hardware nodes with SDM660 constants (19.2 MHz timer, 4 Gold cores `0x100..0x103`, SDC1 eMMC at `0x0c0c4000`). | Reusable |
| **`tools/mkpayload.py`** | `ios-topaz` | Compute `virt_base` and `phys_base` aligned to 32 MB boundaries for `PHYS_BASE = 0xa4000000`. | Reusable |
| **`tools/mkbootimg_v0.py`**| `ios-lavender` | Standard Android boot image v0 packaging tool with dummy or 20 MB ramdisk. | Ready & Proven |
| **`tools/extract_dtb.py`** | `ios-lavender` | Single-DTB extraction tool from known-good recovery image. | Ready & Proven |
| **`shim/loader.c`** | `ios-topaz` | Mach-O segment loading and relocation logic; adapted for Gold-only takeover. | Adaptable |
| **`shim/console.c`** | `ios-lavender` | Paging/clearing console and 2 MB persistent ramoops writer. | Ready & Proven |
| **`bsd/dev/sweet_ufs.c`** | `ios-sweet` | Contrast model for Phase 3 bare-metal SDHCI driver (`sdhc_lavender.c`). | Reference |

---

## 9. Comprehensive Matrix of UNVERIFIED Items & Risk Gates

| Item / Subsystem | Status | Risk Assessment | Verification Gate / Action |
|---|---|---|---|
| **Gold Companion Cores (`0x101..0x103`)** | **`UNVERIFIED`** | Low: Qualcomm firmware typically treats all Gold cores identically. | **Stage 1 (Phase 2)**: Wake Cores 0x101..0x103 via PSCI and verify `MIDR` and `TGran16`. |
| **Gold Core 16 KB MMU Transition** | **`UNVERIFIED`** | Medium: Page table descriptors or cache flushes could fault if incorrectly configured. | **Stage 1 (Phase 1)**: Identity MMU test with strict unmapping of firmware carveouts. |
| **Large 20 MB Ramdisk Ingestion** | **`UNVERIFIED`** | Medium: ABL could reject ramdisks >16 MB or relocate them over image buffers. | **Stage 0c**: Boot `stage0c-boot-gz-ramdisk.img` and inspect `/chosen` bounds. |
| **Physical Timer Access at EL1** | **`UNVERIFIED`** | Low: If physical timer traps, virtual timer (`CNTVCT_EL0`) is proven functional. | Register-only timer diagnostic: poll `CNTV` vs `CNTP` ISTATUS. |
| **GIC Distributor / Redistributor Base** | **`UNVERIFIED`** | Medium: Incorrect GIC base will stall XNU interrupt initialization. | Live register probe in shim or DTS cross-check. |
| **SDC1 Clock & Power State** | **`UNVERIFIED`** | High: eMMC registers at `0x0c0c4000` could bus-fault if unclocked. | **Phase 3 Gate**: Read-only SDHCI version register probe behind write-fence. |
| **Anti-Rollback (ARB) Fuse Index** | **`UNVERIFIED`** | Critical: Downgrading bootloader could brick device. | **Rule**: Device is booted via temporary `fastboot boot` only; never flash MIUI < 12.5.3. |

---

*End of Phase 2 Implementation Plan.*
