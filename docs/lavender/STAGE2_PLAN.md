# Stage 2 Implementation Plan: Register-Only Diagnostics & XNU Entry Gates
**Xiaomi Redmi Note 7 (`lavender`, Snapdragon 660)**

> [!IMPORTANT]
> **Implementation Status**: Stage 1b is physically **`CONFIRMED`** on device hardware (Kryo 260 Gold Core 0x100 enabled 16 KB identity MMU, `SCTLR_EL1 = 0x00C01805`, `TCR = 0x2759CB51C`). Stage 2a diagnostic shim is fully implemented and compiled (`stage2a-boot-gz-ramdisk.img`, SHA-256 `d001669962c2c1c591d6c5828c216e8b760e4ff2685da9a65307777543e76c6b`), ready for hardware execution. Stages 2b, 2c, and 3/4 remain sequential future gates.

---

## 1. Objective & Scope

Stage 2 bridges the gap between basic core initialization (Stage 1) and the Apple XNU Mach-O entry point. Its objectives are:
1. **Non-Destructive Register Probes**: Read-only verification of the ARM GICv3 interrupt controller and ARM Architectural Timers at EL1 under the Kryo 260 Gold core environment.
2. **Exception Containment**: Formal definition of fault behavior, synchronous and asynchronous trap handling, and phone safety guarantees.
3. **Entry Gates**: Clear ordering of remaining milestones (MMU verification, payload unpacking, Apple Device Tree synthesis, and entry jump).

---

## 2. Subsystem 1: ARM GICv3 Register-Only Probe

### 2.1 Hardware Ground Truth & Memory Map
On Snapdragon 660, the ARM Generic Interrupt Controller v3 (GICv3) registers reside in peripheral MMIO space, corroborated by downstream `live.dts` (`intc@17a00000`), Project Mu [`NazgulPkg.dsc.inc`](https://raw.githubusercontent.com/Project-Silicium/Mu-Silicium/main/Silicon/Qualcomm/NazgulPkg/NazgulPkg.dsc.inc) (`[PcdsFixedAtBuild]`), and [`MemoryMapLib.c`](https://raw.githubusercontent.com/Project-Silicium/Mu-Silicium/main/Platforms/Xiaomi/lavenderPkg/Library/MemoryMapLib/MemoryMapLib.c):
- **GIC Distributor (`GICD`)**: Base `0x17A00000` (Length `0x00010000` = 64 KB).
- **GIC Redistributors (`GICR`)**: Base `0x17B00000` (Length `0x00100000` = 1 MB).
  - Each core redistributor occupies two contiguous 64 KB frames:
    - `RD_base`: offset `+0x00000` (Redistributor control, wake, and affinity)
    - `SGI_base`: offset `+0x10000` (Software Generated Interrupts and SGIs/PPIs)
  - Core redistributor stride: **`0x20000`** (128 KB per core).
  - Cluster 0 (Silver Cores 0..3): frames `0x17B00000`, `0x17B20000`, `0x17B40000`, `0x17B60000`.
  - Cluster 1 (Gold Cores 4..7): frames `0x17B80000`, `0x17BA0000`, `0x17BC0000`, `0x17BE0000`.

### 2.2 Probed Registers (Strictly Read-Only)

| Target Register | Physical Address / Instruction | Access Width | Expected / Target Value | Architectural Meaning |
|---|---|---|---|---|
| **`GICD_TYPER`** | `0x17A00004` | 32-bit read | `ITLinesNumber >= 15` (>= 512 SPIs), `SecurityExtn` | Informs XNU AIC driver of maximum interrupt lines and security capabilities. |
| **`GICD_PIDR2`** | `0x17A0FFE8` | 32-bit read | Bits [7:4] = `0x3` (ArchRev GICv3) | Confirms physical silicon implements ARM GICv3 architecture (not GICv2 legacy compatibility mode). |
| **`GICR_TYPER` (Gold 0..3)** | `0x17B80000 + n * 0x20000 + 0x08` ($n = 0..3$) | 64-bit read | Aff3=0, Aff2=0, Aff1=1, Aff0=$n$, Processor_Num=$4+n$ | Verifies that redistributor frames match the hardware MPIDRs of Gold Cores (`0x100..0x103`). Bit 4 (`Last`) must be 1 on core 7 (`0x17BE0008`). |
| **`GICR_WAKER` (Gold 0..3)** | `0x17B80000 + n * 0x20000 + 0x14` ($n = 0..3$) | 32-bit read | `ProcessorSleep` (bit 1), `ChildrenAsleep` (bit 2) | Probes power controller handshake state for redistributors. |
| **`ICC_SRE_EL1`** | `mrs x0, S3_0_C12_C12_5` | System Register | Bit 0 (`SRE`) = 1 | Validates that System Register Interface for GICv3 CPU interface is readable and enabled by EL2/EL3 secure monitor. |

> [!CAUTION]
> **Zero GIC Writes**: The diagnostic must NEVER write to `GICD_CTLR` (enabling distributor), `GICD_ISENABLER` (unmasking interrupts), `GICR_WAKER`, or `GICD_SGIR`. Modifying interrupt routing while XNU's interrupt vectors are uninstalled risks triggering unhandled physical interrupts and hardware watchdog reboots.

---

## 3. Subsystem 2: ARM Architectural Timers Probe

### 3.1 Hardware Ground Truth
Stage 0b confirmed that `CNTFRQ_EL0` runs at **19.2 MHz** (`0x0124F800`), matching `/clocks/xo_board` in `live.dts`.
Project Mu [`NazgulPkg.dsc.inc`](https://raw.githubusercontent.com/Project-Silicium/Mu-Silicium/main/Silicon/Qualcomm/NazgulPkg/NazgulPkg.dsc.inc) defines:
- `USE_PHYSICAL_TIMER = 1`
- `PcdArmArchTimerSecIntrNum = 17` (PPI 1)
- `PcdArmArchTimerIntrNum = 18` (PPI 2, non-secure)

### 3.2 Comparison of Virtual (`CNTV`) vs Physical (`CNTP`) Timers
Apple XNU traditionally utilizes the ARM Generic Physical Timer (`CNTP`) on hardware where EL2 is absent, but falls back to Virtual Timer (`CNTV`) if physical timer registers trap at EL1. The probe tests both:

1. **Virtual Timer Probe**:
   - Read `CNTVCT_EL0` (virtual counter).
   - Read `CNTV_CTL_EL0` (control register).
2. **Physical Timer Probe**:
   - Attempt read of `CNTPCT_EL0` (physical counter).
   - Attempt read of `CNTP_CTL_EL0` (physical control register).
3. **ISTATUS Countdown Polling (Interrupts Strictly Masked)**:
   - Interrupts are kept fully masked in `DAIF` (`msr daifset, #0xf`).
   - Program a short countdown into `CNTV_TVAL_EL0` (e.g. 19,200 ticks = 1.0 ms).
   - Enable timer in `CNTV_CTL_EL0` with interrupt output masked (`ENABLE = 1, IMASK = 1`).
   - Poll `CNTV_CTL_EL0` until `ISTATUS` (bit 2) asserts from 0 to 1.
   - Disable timer (`ENABLE = 0`).
   - Repeat for `CNTP_TVAL_EL0` and `CNTP_CTL_EL0` if physical timer access is untrapped.
   - **Verification Verdict**: Proves whether physical timer countdown functions at EL1 or traps, establishing whether XNU should use `CNTP` or `CNTV`.

---

## 4. Fault Behavior, Exception Catching, & Phone Safety

### 4.1 Access Failure Modes

| Access Type | Trigger Condition | Hardware Fault Type | Architectural Syndrome (`ESR_EL1`) |
|---|---|---|---|
| **GIC MMIO Read** | Address unclocked, unpowered, or disallowed by TrustZone | Synchronous Data Abort | `EC = 0x25` (Data Abort from current EL), `DFSC = 0x10` (Synchronous External Abort) |
| **GIC MMIO Bus Trap** | AXI interconnect timeout on invalid offset | Asynchronous SError | `EC = 0x2F` (SError interrupt), `DFSC = 0x11` (Asynchronous External Abort) |
| **`ICC_SRE_EL1` Read** | EL2/EL3 has disabled SRE access (`ICC_SRE_EL2.Enable = 0`) | Synchronous Trap | `EC = 0x18` (MSR/MRS system register trap) |
| **`CNTP_*` Read** | EL2 hypervisor traps physical timer (`CNTHCTL_EL2.EL1PCEN = 0`) | Synchronous Trap | `EC = 0x18` (System register trap) or `EC = 0x00` (Undefined instruction) |

### 4.2 How the Vector Tables Catch Faults
1. **Installed Vector Table**: Both primary core (`vectors` in `start_stage1b.S`) and secondary cores (`sec_vectors`) install 2,048-byte aligned vector tables at `VBAR_EL1`.
2. **Synchronous Exception Vector** (`offset 0x200`):
   - Catches Data Aborts and System Register traps.
   - Dispatches to `exc_handler` / `sec_exc_handler`.
   - Reads:
     - `ESR_EL1`: Decodes Exception Class (`EC`), Instruction Length (`IL`), and Instruction Specific Syndrome (`ISS`).
     - `FAR_EL1`: Holds the exact faulting physical or virtual address.
     - `ELR_EL1`: Holds the exact PC where the fault occurred.
3. **Pstore & Framebuffer Recovery**:
   - The maroon panic screen displays `PANIC: EXCEPTION TRAP`, the slot, `FAR_EL1`, and `ESR_EL1`.
   - The fault details are written into the 2 MB persistent ramoops buffer at `0xA0000000` and flushed to PoC via `dc civac`.
   - The diagnostic halts cleanly in an infinite `wfe` loop, completely preventing boot loops or reboot cycles.

### 4.3 Risk to the Phone
- **Zero Flash Impact**: All operations are read-only and execute from RAM via transient `fastboot boot`. No partitions (`boot`, `recovery`, `system`, `userdata`) are touched or modified.
- **Zero Power Disruption**: GIC distributor and redistributor write enables are strictly omitted; interrupt controller power state remains intact.
- **Benign Failure Profile**: If an external abort or trap occurs, it is caught locally by our software vector table, logged to pstore, and parked in WFE. It is completely recoverable by holding Power + Volume Down into fastboot.

---

## 5. Remaining Gates Before XNU Entry Point

To advance from the diagnostic shims to a live booting Apple XNU Mach-O kernel, the following gates must be cleared in strict sequential order:

```mermaid
flowchart TD
    G1["Gate 1: Stage 1b (Gold Core 16 KB MMU on Core 0x100)"] --> G2["Gate 2: Stage 2a (GICv3 & Timer Register-Only Probe)"]
    G2 --> G3["Gate 3: Stage 2b (Ramdisk Integrity & Memory Decompression under MMU)"]
    G3 --> G4["Gate 4: Stage 2c (Apple Device Tree & Boot-Args Synthesis)"]
    G4 --> G5["Gate 5: XNU Entry Handoff (Primary Gold Core Jump to mach_kernel)"]
```

### Detailed Gate Specifications

#### Gate 1: Stage 1b (Gold Core 16 KB MMU Diagnostic) — **CONFIRMED ON SILICON**
- Executed `stage1b-boot-gz-ramdisk.img` (`3774105b...`).
- Gold Core `0x100` built 16 KB page tables (Root L2 + 4 L3 tables, 80 KB in `pt_pool`).
- Cleans table pool to PoC (`dc civac` loop + `dsb sy`).
- Installed `MAIR_EL1` (`0x44ff00`), `TCR_EL1` (`0x2759cb51c`), `TTBR0_EL1` (`0x80090000`).
- Activated MMU under `SCTLR_EL1 = 0x00C01805` (`M=1, C=1, I=1`).
- Verified execution under active translation, wrote `"1BDONE"` marker and `mmu_test_result = 1` into shared struct, and parked permanently in assembly `wfe` loop (zero MMU teardown). Read cleanly by Silver Core 0.

#### Gate 2: Stage 2a (GICv3 & Timer Register-Only Probe) — **IMPLEMENTED & COMPILED**
- Prebuilt bootable artifact: `stage2a-boot-gz-ramdisk.img` (536,576 B, SHA-256 `d001669962c2c1c591d6c5828c216e8b760e4ff2685da9a65307777543e76c6b`).
- Gold Core 0x100 executes probes under 16 KB MMU with GICD (`0x17A00000`, 64 KB) and GICR (`0x17B00000`, 1 MB) mapped as Device-nGnRnE (Attr0).
- Dedicated EL1 vector table captures synchronous aborts/traps, logs ESR/FAR to `g_fault_rec` and emergency pstore buffer (`0xA01FFF00`), advances `ELR += 4`, and `eret`s to continue without hanging.
- Probes `GICD_CTLR`, `GICD_TYPER`, `GICD_PIDR2` (ArchRev == 3).
- Probes `GICR_TYPER` and `GICR_WAKER` for Gold Cores 0..3 (`0x17B80000 + n * 0x20000`).
- Probes CPU interface system registers `ICC_SRE_EL1`, `ICC_PMR_EL1`, `ICC_CTLR_EL1` (read-only).
- Probes `CNTFRQ_EL0` (19.2 MHz), performs 1 ms countdown on `CNTV` (`ISTATUS` polling with interrupts masked in `DAIF 0x3C0`), and repeats for `CNTP` with fault containment.
- Probes `GICR_ISENABLER0`, `GICR_IGROUPR0`, `GICR_ICFGR1` on Gold Core 0 SGI/PPI frame (`0x17B90000`).
- Telemetry reported to Framebuffer (`0x9D400000`) and Pstore (`0xA0000000`, 'DBGC'). Detailed comparison template authored at `docs/lavender/STAGE2A_RESULTS_TEMPLATE.md`.

#### Gate 3: Stage 2b (Ramdisk Upper Bound & Memory Decompression under 16 KB MMU)
- Probe ABL ramdisk ingestion limits using the rebuilt 64 MB and 160 MB pattern variants.
- Verify bit-for-bit uncorrupted ramdisk data transfer using the verified `0x1FF800` pattern formula.
- Under active 16 KB MMU on Core `0x100`, decompress and relocate the Mach-O kernel segments (`__TEXT`, `__DATA`, `__KLD`, `__PRELINK_TEXT`) directly to `PHYS_BASE = 0xa4000000`.
- Reclaim the `0x11E4C0000` fastboot download buffer as general DRAM.

#### Gate 4: Stage 2c (Apple Device Tree & Boot-Args Synthesis)
- Author `tools/mkadt.py` profile for SDM660:
  - `/model`: `"Qualcomm Technologies, Inc. SDM660 lavender"`
  - `/target-type`: `"D22AP"`
  - `/cpus`: 4 active Gold cores (`reg = <0x100>`, `<0x101>`, `<0x102>`, `<0x103>`, `efficiency = <0x666>`)
  - `/arm-io/aic`: GIC distributor MMIO `reg = <0x17a00000 0x10000>`
  - `/arm-io/timer`: `clock-frequency = <19200000>` (19.2 MHz)
  - `/arm-io/framebuffer`: `reg = <0x9d400000 0x02300000>`, resolution 1080x2340, stride 4320
  - `/memory`: `reg = <0xa4000000 0xd8000000>` (3.375 GB pool)
- Assemble `struct boot_args` (Version 2):
  - `CommandLine`: `"debug=0x14e serial=0x0 cpus=4 -v keepsyms=1 rd=emmcroot0"`
  - `Video`: 1080x2340 32-bit linear framebuffer base `0x9d400000`.
  - `deviceTreeP` and `deviceTreeLength`: Pointing to relocated ADT buffer.
  - `topOfKernelData`: Aligned to 16 KB boundary above prelinked kernel and bootstrap data structures.

#### Gate 5: XNU Entry Handoff (Primary Gold Core Jump to `mach_kernel`)
- Secondary Gold cores `0x101..0x103` held in low-power WFE spin loop until awakened by XNU `start_cpu` via PSCI.
- Primary Gold Core `0x100` prepares registers:
  - Register `x0` = physical pointer to `struct boot_args`.
  - Registers `x1..x30` = zeroed.
  - Stack pointer `sp` = set to initial bootstrap stack in memory pool.
- Absolute branch to Mach-O kernel entry point (`entry_point(boot_args)`).

---

*End of Stage 2 Implementation Plan.*
