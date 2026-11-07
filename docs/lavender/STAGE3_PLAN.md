# Stage 3 Implementation Plan: Fake-Kernel Handoff & Boot Protocol Verification
**Xiaomi Redmi Note 7 (`lavender`, Snapdragon 660 / SDM660)**

> [!IMPORTANT]
> **Design Document Only**: This document specifies the architectural design, memory map, verification checks, and handoff protocols for Stage 3. No kernel or shim code will be compiled or executed until cleared by the user.

---

## 1. Objective & Scope

Stage 3 bridges the gap between hardware diagnostic shims and the actual Apple XNU kernel (`mach_kernel`). Its primary objective is to prove the end-to-end boot handoff protocol under bare-metal conditions without introducing the full complexity and potential panics of a 40+ MB Mach-O prelinked kernel.

Specifically, Stage 3 proves:
1. **Payload Extraction & Placement**: The shim running on the primary Silver core (CPU 0) locates the test payload in the ABL initrd (`0x841FF000`), verifies its bit-level integrity, and copies it to the kernel DRAM base (`PHYS_BASE = 0xa4000000`).
2. **Boot-Args & Device Tree Synthesis**: The shim synthesizes a valid Apple Device Tree (ADT) and `struct boot_args` (Revision 2, Version 2) conforming to XNU's expected bootstrap memory layout.
3. **Clean Core Handoff**: The Silver core wakes Gold Core `0x100` via PSCI `CPU_ON_64` and parks itself permanently.
4. **XNU Entry Protocol Compliance**: Gold Core `0x100` jumps to the entry point at `0xa4000000` with XNU's exact entry contract:
   - CurrentEL = **EL1**
   - MMU = **OFF** (`SCTLR_EL1.M = 0`)
   - Data & Instruction Caches = **OFF** (`SCTLR_EL1.C = 0`, `SCTLR_EL1.I = 0`)
   - Interrupts = **Masked** (`DAIF = 0x3C0`)
   - Register `x0` = Physical pointer to `struct boot_args` (`ba_pa`)
5. **Standalone Execution & Reporting**: A tiny bare-metal "fake kernel" payload executes on Gold Core `0x100`, validates `struct boot_args`, and reports success to both the **framebuffer** (`0x9d400000`) and the **persistent ramoops buffer** (`0xa0000000`).

---

## 2. Analysis of Prior Art: Topaz Loader Implementation

### 2.1 Code Citation & Architecture
On the Redmi Note 12 4G (`topaz`), the boot handoff was implemented across two files:
- **Core Waking & Delegation (`shim/shim.c`)**:
  - [Lines 513-529](file:///c:/Users/Phoenix/Documents/ios-lavender/shim/shim.c#L513-L529): The primary Silver core checks `ID_AA64MMFR0_EL1` for `TGran16`. Finding `TGran16 == 0`, it writes the DTB address to `gold_dtb`, calls PSCI `CPU_ON_64` for Gold Core `0x100` (`smc(PSCI_CPU_ON, 0x100, (uintptr_t)secondary_entry, 4)`), and immediately enters a permanent `wfi` parking loop.
  - [Lines 297-301](file:///c:/Users/Phoenix/Documents/ios-lavender/shim/shim.c#L297-L301): Gold Core `0x100` boots via `secondary_entry`, enters `secondary_main`, detects `gold_dtb != 0`, and branches to `gold_main(gold_dtb)`.
  - [Lines 284-291](file:///c:/Users/Phoenix/Documents/ios-lavender/shim/shim.c#L284-L291): In `gold_main`, the Gold core configures the GIC distributor/redistributors (`test_gic()`, `gold_gicr_prepare()`), writes cpufreq registers (`gold_cpufreq_max()`), and invokes `loader_boot(dtb)`.
- **Payload Extraction & Kernel Handoff (`shim/loader.c`)**:
  - [Lines 82-128](file:///c:/Users/Phoenix/Documents/ios-lavender/shim/loader.c#L82-L128): Reads `/chosen` for `linux,initrd-start` and `linux,initrd-end`, searches the initrd for the 8-byte magic `"SWEETXNU"`, and aligns the payload down to an 8-byte boundary.
  - [Lines 133-149](file:///c:/Users/Phoenix/Documents/ios-lavender/shim/loader.c#L133-L149): Computes physical load delta (`pa_of_va_base = phys_base - virt_base`), iterates over payload segments, copies each segment to `s->vmaddr + pa_of_va_base` via `copy64()`, and zeroes uninitialized memory.
  - [Lines 152-176](file:///c:/Users/Phoenix/Documents/ios-lavender/shim/loader.c#L152-L176): Copies the serialized ADT behind the kernel (`adt_pa = p->kernel_end + pa_of_va_base`), allocates a 16 KB-aligned page for `struct boot_args` (`ba_pa`), sets `topOfKernelData = ba_pa + PAGE_16K`, initializes framebuffer dimensions (`1080x2400`), sets `deviceTreeP` (as virtual address `adt_pa - pa_of_va_base`), and copies the command line string.
  - [Lines 182-185](file:///c:/Users/Phoenix/Documents/ios-lavender/shim/loader.c#L182-L185): Executes memory synchronization and instruction cache invalidation:
    ```assembly
    dsb sy
    ic iallu
    dsb sy
    isb
    ```
    Then casts `entry_pa` to function pointer `typedef void (*xnu_entry_t)(uint64_t boot_args_pa)` and jumps with `((xnu_entry_t)entry_pa)(ba_pa)`.

### 2.2 Key Differences Between Topaz and Lavender Stage 3

| Feature / Step | Topaz Implementation (`shim/loader.c`) | Lavender Stage 3 Design (`STAGE3_PLAN.md`) | Technical Justification |
|---|---|---|---|
| **Copy Execution Core** | Executed by **Gold Core `0x100`** in `gold_main`. | Executed by **Silver Core 0** in `stage3_main`. | Minimizes the responsibility of Gold Core `0x100` prior to kernel entry. All memory copying, validation, and layout preparation occur on the boot core before waking Gold. |
| **Payload Integrity** | Only checked 8-byte `"SWEETXNU"` magic string. | Verifies **bit-level checksum** across entire payload prior to waking Gold. | Prevents jumping to truncated or corrupted payloads caused by ABL ingestion failures. |
| **Payload Nature** | Full ~40 MB XNU prelinked Mach-O kernelcache. | **Tiny bare-metal test kernel** (~16-64 KB). | Isolates handoff mechanics from XNU's internal bootstrap drivers, eliminating early kernel panics. |
| **Framebuffer Base** | `0x5C000000` (Topaz `cont_splash`, 1080x2400). | **`0x9D400000`** (Lavender `cont_splash`, 1080x2340, stride 4320). | Matches confirmed physical hardware ground truth (`CONFIRMED` in Stage 0/0b/1a). |
| **Kernel DRAM Base** | `0xB0000000` (Topaz). | **`0xA4000000`** (Lavender). | Sits immediately above Lavender's 4 MB persistent ramoops buffer (`0xa0000000-0xa0400000`). |
| **Logging & Telemetry** | Screen only; no pstore readback in loader. | Dual-channel: **Framebuffer AND Persistent Ramoops** (`0xa0000000`). | Enables post-mortem diagnosis via `fastboot boot recovery.img` even if display backlight fails. |
| **GIC Configuration** | Directly configured GICD/GICR registers in loader. | Omitted in Stage 3 (deferred to Stage 2a / XNU AIC). | Prevents unhandled interrupt storms on unconfigured secondaries. |

---

## 3. Physical Memory Layout

Below is the verified physical DRAM layout for Stage 3 execution:

```
+-------------------------------------------------------------------------+ 0x17E4C0000 (Top of 4 GB DRAM)
| DDR Bank 2 (Upper DRAM Window, ~1.97 GB)                                |
|   - Reclaimable download buffer at 0x11E4C0000                          |
+-------------------------------------------------------------------------+ 0x100000000
| DDR Bank 1 (Lower DRAM Window)                                          |
|                                                                         |
|   +-----------------------------------------------------------------+ 0x0A4030000
|   | Bootstrap Stack for Fake Kernel (sp = 0xa4030000)                |
|   +-----------------------------------------------------------------+ 0x0A4024000 (topOfKernelData)
|   | struct boot_args (Revision 2, Version 2, 736 B, 16 KB aligned)  |
|   +-----------------------------------------------------------------+ 0x0A4020000
|   | Serialized Apple Device Tree (ADT) Buffer                       |
|   +-----------------------------------------------------------------+ 0x0A4010000
|   | Fake Kernel Code & Data (__TEXT + __DATA, entry at 0xa4000000)  |
|   +-----------------------------------------------------------------+ 0x0A4000000 (PHYS_BASE)
|                                                                         |
|   +-----------------------------------------------------------------+ 0x0A0400000
|   | Persistent Ramoops Buffer (4 MB, console zone 0x200000, 'DBGC') |
|   +-----------------------------------------------------------------+ 0x0A0000000
|                                                                         |
|   +-----------------------------------------------------------------+ 0x09F700000
|   | Framebuffer cont_splash (0x02300000 B, 1080x2340, stride 4320)  |
|   +-----------------------------------------------------------------+ 0x09D400000
|                                                                         |
|   +-----------------------------------------------------------------+ 0x09D400000
|   | Qualcomm Firmware Carveouts (TZ, modem, venus, audio, etc.)     |
|   | >>> STRICTLY RESERVED / NEVER ACCESSED <<<                      |
|   +-----------------------------------------------------------------+ 0x085600000
|                                                                         |
|   +-----------------------------------------------------------------+ 0x0855FF000
|   | ABL Ingested Ramdisk (Initrd with Stage 3 Payload)              |
|   +-----------------------------------------------------------------+ 0x0841FF000
|                                                                         |
|   +-----------------------------------------------------------------+ 0x080100000
|   | Stage 3 Boot Shim Code, BSS, Stacks, and Vector Tables          |
|   +-----------------------------------------------------------------+ 0x080080000 (text_offset)
|   | ABL / Primary Core Exception Vectors & Boot Stacks              |
+---+-----------------------------------------------------------------+ 0x080000000 (DRAM Base)
```

---

## 4. Required Mappings for Gold Core `0x100`

### 4.1 Entry State: Identity / MMU Off
Under the standard XNU handoff contract, Gold Core `0x100` enters with the MMU **disabled** (`SCTLR_EL1.M = 0`).
In this state, all memory accesses behave as **Device-nGnRnE** or **Normal Non-cacheable** (depending on hardware defaults), and all pointers correspond directly to physical DRAM addresses.
- All instructions execute directly from physical address `0xa4000000`.
- Register `x0` holds physical address `0xa4020000` (`struct boot_args`).
- Stack pointer `sp` points to physical address `0xa4030000`.

### 4.2 Translation Table Mappings (If Fake Kernel Tests 16 KB MMU)
If the fake kernel exercises MMU activation (as verified in Stage 1b), its Level 2/Level 3 page tables must configure the following identity-mapped descriptors:

| Physical Address Range | Size | Memory Type & Attributes | Access Permissions | Architectural Purpose |
|---|---|---|---|---|
| **`0xA4000000 - 0xA4030000`** | 192 KB | Normal Memory, Inner/Outer WBWA, Outer Shareable (`MAIR` attr 0 = `0xFF`) | Read/Write/Execute (`AP[2:1] = 00`) | Fake kernel code, data, ADT, boot_args, and execution stack. |
| **`0x9D400000 - 0x9F700000`** | 35 MB | Normal Non-Cacheable (`MAIR` attr 1 = `0x44`) or Device-nGnRE (`0x04`) | Read/Write, Execute-Never (`UXN=1, PXN=1`) | Linear display framebuffer for on-screen status rendering. |
| **`0xA0000000 - 0xA0400000`** | 4 MB | Normal Non-Cacheable (`MAIR` attr 1 = `0x44`) or Device-nGnRE (`0x04`) | Read/Write, Execute-Never (`UXN=1, PXN=1`) | Persistent ramoops console buffer for post-mortem log extraction. |
| **`0x80080000 - 0x80100000`** | 512 KB | Normal Memory, Inner/Outer WBWA (`MAIR` attr 0 = `0xFF`) | Read-Only, Execute-Never | Shim resident memory and secondary vector tables. |
| **`0x85600000 - 0x9D400000`** | ~382 MB | **UNMAPPED (Faulting)** | **None** | Qualcomm firmware carveouts. Translation fault (`ESR_EL1` EC `0x25`) triggered on any speculative or illegal access. |

---

## 5. Execution Flow & Handoff Protocol

```mermaid
sequenceDiagram
    autonumber
    participant ABL as UEFI ABL
    participant Silver as Silver Core 0 (Shim)
    participant DRAM as DRAM (0xa4000000)
    participant Gold as Gold Core 0x100
    participant Screen as Framebuffer (0x9d400000)
    participant Pstore as Pstore (0xa0000000)

    ABL->>Silver: Jump to text_offset (0x80080000), MMU off, EL1, x0 = DTB
    Note over Silver: Locate initrd (0x841FF000 - 0x855FF000)
    Silver->>DRAM: Copy Fake Kernel to 0xa4000000
    Silver->>DRAM: Synthesize ADT at 0xa4010000
    Silver->>DRAM: Synthesize boot_args at 0xa4020000
    Note over Silver: Compute & verify 32-bit payload checksum
    Silver->>Pstore: Log "[STAGE3] Payload verified at 0xa4000000"
    Silver->>Gold: PSCI CPU_ON_64 (0xc4000003, target=0x100, entry=stage3_gold_entry)
    Silver->>Silver: Enter permanent WFE park loop
    Gold->>Gold: Enter stage3_gold_entry (EL1, MMU off, DAIF=0x3c0)
    Gold->>Gold: Set sp = 0xa4030000, x0 = 0xa4020000 (boot_args)
    Gold->>DRAM: Branch to entry_point (0xa4000000)
    Note over Gold: Execute Fake Kernel Main
    Gold->>Gold: Validate boot_args (Revision=2, physBase=0xa4000000)
    Gold->>Pstore: Write "[STAGE3] Fake kernel successfully entered on Gold Core 0x100!"
    Gold->>Screen: Render "STAGE 3: XNU ENTRY TEST PASSED!"
    Gold->>Gold: Permanent WFE park loop
```

### Detailed Sequence Steps:
1. **ABL Initialization**: ABL boots `stage3-boot-gz-ramdisk.img`, loads ramdisk at `0x841FF000`, and transfers execution to `start.S` on Silver Core 0.
2. **Payload Verification & Placement**:
   - Silver Core 0 inspects ramdisk for `"FAKEXNU\0"` header signature.
   - Computes expected checksum:
     $$\text{csum} = \sum_{i=0}^{N-1} \text{word}[i]$$
   - Copies payload to physical address `0xa4000000`.
   - Validates checksum of copied destination memory.
3. **Bootstrap Structure Synthesis**:
   - Serializes minimal Apple Device Tree at `0xa4010000`.
   - Constructs `struct boot_args` at `0xa4020000`:
     - `Revision = 2`, `Version = 2`
     - `virtBase = 0xfffffe0007004000`, `physBase = 0x00000000a4000000`
     - `memSize = 0x00000000d8000000` (3.375 GB)
     - `topOfKernelData = 0x00000000a4024000`
     - `Video.v_baseAddr = 0x000000009d400000`, `v_rowBytes = 4320`, `v_width = 1080`, `v_height = 2340`, `v_depth = 32`
     - `deviceTreeP = 0x00000000a4010000`
     - `deviceTreeLength = length of ADT`
     - `CommandLine = "debug=0x14e serial=0x0 cpus=4 -v keepsyms=1"`
4. **Cache Clean & Pipeline Sync**:
   - Silver Core 0 executes `clean_and_invalidate_range` (`dc civac` loop) across `0xa4000000 - 0xa4030000` to push all writes to Point of Coherency (PoC).
   - Emits memory barrier `dsb sy` and instruction synchronization `isb`.
5. **Secondary Waking via PSCI**:
   - Silver Core calls PSCI function `CPU_ON_64` (`0xc4000003`) with target core `0x100`, context argument pointing to `stage3_shared`.
   - Silver parks itself in an interrupt-masked assembly loop: `wfe; b .`.
6. **Gold Core Trampoline (`stage3_gold_entry`)**:
   - Gold Core `0x100` wakes up at EL1 with MMU and caches disabled.
   - Clears registers `x1..x30`.
   - Sets bootstrap stack pointer: `mov sp, #0xa4030000`.
   - Sets boot argument pointer: `mov x0, #0xa4020000`.
   - Direct branch to test kernel entry point: `br x19` (where `x19 = 0xa4000000`).

---

## 6. Fake Kernel Reporting Protocols

### 6.1 Pstore Ramoops Telemetry (`0xA0000000`)
The fake kernel directly addresses the 4 MB persistent RAM zone at `0xA0000000`:
- **Buffer Header**: Points to `struct persistent_ram_buffer`:
  - `sig = 0x43474244` (`'DBGC'`)
  - `start`: Current write cursor offset within buffer.
  - `size`: Cumulative written byte length.
- **Log Payload**:
  ```
  === FAKE KERNEL ENTRY SUCCESSFUL ===
  CORE: Kryo 260 Gold (MPIDR 0x80000100)
  CURRENT_EL: 1
  DAIF: 0x3C0 (All Interrupts Masked)
  SCTLR_EL1: 0x00C00800 (MMU=0, C=0, I=0)
  BOOT_ARGS PA: 0x00000000A4020000
  BOOT_ARGS REVISION: 2
  BOOT_ARGS VERSION: 2
  PHYS_BASE: 0x00000000A4000000
  FRAMEBUFFER BASE: 0x000000009D400000 (1080x2340, stride 4320)
  COMMAND LINE: debug=0x14e serial=0x0 cpus=4 -v keepsyms=1
  [STAGE3] Fake kernel successfully entered on Gold Core 0x100 via XNU boot_args protocol!
  === FAKE KERNEL PARKED ===
  ```
- **Flushing**: The log region and header are flushed to PoC using `dc civac` instructions.

### 6.2 Framebuffer On-Screen Display (`0x9D400000`)
The fake kernel initializes a minimal linear framebuffer console targeting `0x9D400000` (stride 4320, 1080x2340):
1. **Background**: Fills an 800x400 status rectangle with dark navy blue (`0x00102040`).
2. **Text Lines** (Rendered in bright green `0x0000FF66` and white `0x00FFFFFF`):
   - `[ PASS ] XNU BOOT PROTOCOL HANDOFF`
   - `CORE: KRYO 260 GOLD 0x100 (Aff1=1, Aff0=0)`
   - `EL: EL1 | MMU: OFF | CACHES: OFF | DAIF: MASKED`
   - `BOOT_ARGS: 0x00000000A4020000 (REV 2 VER 2)`
   - `CMDLINE: debug=0x14e serial=0x0 cpus=4 -v`
   - `STATUS: PARKED IN SAFE WFE LOOP`
3. **Visual Confirmation**: Taking a photo of the phone screen immediately validates successful XNU entry without needing to pull logs.

---

## 7. Exit Gates & Verification Criteria

Stage 3 is deemed **`CONFIRMED`** only when all of the following conditions are met:
1. **Payload Transfer Integrity**: Silver core copies payload to `0xa4000000` and validates identical checksum.
2. **Correct Core Entry**: Gold Core `0x100` executes code at `0xa4000000` (proven by `MPIDR_EL1` readback `0x80000100` and `MIDR_EL1` `0x51AF8002`).
3. **XNU Contract Verification**: Fake kernel observes `CurrentEL == 1`, `SCTLR_EL1 == 0x00C00800`, `DAIF == 0x3C0`, and `x0 == 0xa4020000`.
4. **Boot-Args Parsed**: Fake kernel reads `Revision == 2`, `Version == 2`, `physBase == 0xa4000000`, and `v_baseAddr == 0x9d400000`.
5. **Dual Telemetry**: On-screen green status box appears on the phone screen AND the pstore log extracted from `/sys/fs/pstore/console-ramoops-0` contains the `[STAGE3]` confirmation marker.

---

*End of Stage 3 Implementation Plan. Authored for Xiaomi Redmi Note 7 (`lavender`).*
