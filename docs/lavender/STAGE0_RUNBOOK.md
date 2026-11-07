# Xiaomi Redmi Note 7 (`lavender`) - Stage 0 Runbook & Verification Protocol

> **Purpose**: Execute the bare-metal diagnostic boot image via temporary RAM boot (`fastboot boot`).  
> **Safety Guarantee**: Does NOT flash any partition. Leaves internal storage (boot, recovery, userdata, system, modemst, persist) completely untouched. Recovery is always a simple 10–15 second Power-button hold.

---

## 1. Preconditions & Safety Checklist

Before connecting the device or running any command, verify every precondition:

1. **Battery Level**:
   - Ensure the battery is charged **above 50%** (prevents power loss or brownout during bare-metal execution).
2. **Backups Verified**:
   - Backups confirmed off-machine for all critical partitions:
     - `persist`
     - `modemst1`, `modemst2`, `fsg`, `fsc` (baseband/NVRAM calibration)
     - `boot`, `dtbo`, `vbmeta`, `recovery`, `splash`
     - `gpt_primary.bin` (verified `"EFI PART"` magic at byte offset 512)
     - `gpt_backup.bin` (verified `"EFI PART"` magic at byte offset 16384)
   - Device dumps and serial numbers kept off git.
3. **Phone State**:
   - Phone powered off, then booted into **Fastboot Mode**:
     - Hold **Volume Down + Power** simultaneously until the orange **FASTBOOT** logo appears on screen.
   - Connect the phone to the host PC via USB.
   - Verify communication in PowerShell:
     ```powershell
     fastboot devices
     ```
     *(Expected output: `<device-serial>    fastboot`)*

---

## 2. Boot Image Variants & Selection Order

The build system creates four distinct boot image variants in `shim/out/`:

| Priority | Image File | Kernel Payload | Ramdisk | Recommended Use |
|---|---|---|---|---|
| **1 (TRY FIRST)** | **`out/stage0-boot-gz-ramdisk.img`** | `Image.gz-dtb` | 44-byte dummy cpio.gz | **RECOMMENDED**: Closest to the proven `inputs/recovery_test.img` template. |
| **2** | **`out/stage0-boot-gz.img`** | `Image.gz-dtb` | None (`ramdisk_size = 0`) | Tests whether ABL accepts gzip kernel without ramdisk. |
| **3** | **`out/stage0-boot-ramdisk.img`** | Raw `Image-dtb` | 44-byte dummy cpio.gz | Tests uncompressed raw ARM64 Image with dummy ramdisk. |
| **4** | **`out/stage0-boot.img`** | Raw `Image-dtb` | None (`ramdisk_size = 0`) | Purest uncompressed payload without ramdisk. |

### How ABL Finds the Appended DTB:
- **Gzip-compressed variants (`Image.gz-dtb`)**: ABL inspects the payload, detects the gzip magic `\x1f\x8b`, and decompresses the stream into RAM. The decompressor reports the number of input bytes consumed; ABL then locates the appended DTB immediately following the compressed stream (or scans the payload buffer for the FDT magic `\xd0\x0d\xfe\xed`), matches `qcom,msm-id` and `qcom,board-id`, and passes its address in `x0`.
- **Raw uncompressed variants (`Image-dtb`)**: ABL detects raw ARM64 `"ARM\x64"` header at offset 0x38, checks `image_size` at offset 0x10, and finds the appended DTB at offset `image_size` (or scans for `\xd0\x0d\xfe\xed`), passing its address in `x0`.

### Refusal Symptoms (What a Rejection Looks Like):
1. **Host terminal refusal**:
   - `fastboot boot` outputs: `FAILED (remote: 'invalid boot image')` or `FAILED (remote: 'dtb not found')` or `FAILED (remote: 'ramdisk size is 0')`.
2. **Bootloader-level refusal**:
   - Host terminal shows `Sending 'boot.img' ... OKAY`, `Booting ... OKAY`, but screen stays off or returns straight back to fastboot within <1 second.
   - If Variant 1 is refused, proceed down the table in order.

---

## 3. HUMAN ONLY Execution Runbook

### Step 1: Boot Stage 0 Diagnostic Image
Run the temporary RAM boot command (do **NOT** run `fastboot flash`):

```powershell
fastboot boot shim/out/stage0-boot-gz-ramdisk.img
```

*(If `stage0-boot-gz-ramdisk.img` is refused, try `out/stage0-boot-gz.img`, then `out/stage0-boot-ramdisk.img`, then `out/stage0-boot.img`)*.

---

## 4. Expected On-Screen Visual Layout

> [!NOTE]
> **ILLUSTRATIVE VALUES ONLY**: The register hex values below illustrate the visual layout and formatting; actual runtime values will be measured and captured from the physical device.

When the bootloader hands off to the shim, the display engine renders the diagnostic output directly from physical framebuffer `0x9d400000`:

```text
+------------------------------------------------------------------+
| [ RED BAR: 15px tall, full width (1080px)                      ] |
| [ GREEN BAR: 15px tall, full width (1080px)                    ] |
| [ BLUE BAR: 15px tall, full width (1080px)                     ] |
| [ WHITE BAR: 15px tall, full width (1080px)                    ] |
| [ Left: 4bpp Cyan (540px) ] [ Right: 3bpp Magenta (540px)      ] |
| [ White alignment grid on black: vertical lines every 40px     ] |
+------------------------------------------------------------------+
| STAGE 0:  LAVENDER HARDWARE DIAGNOSTIC                           |
| STATUS:   BARE METAL AARCH64 DIAGNOSTIC                          |
|                                                                  |
| ENTRY PC: 0x0000000080080000 (or 0x80008000)                     |
| HANDOFF:  x0=0x80000100 x1=0x00000000                            |
| HANDOFF:  x2=0x00000000 x3=0x00000000                            |
| REGIME:   EL1&0 (KERNEL/USER REGIME) (or EL2 HYPERVISOR)         |
| CPU EL/D: EL=0x00000001 DAIF=0x000003c0                          |
| CPU CTRL: SCTLR_EL1=0x00050838 MPIDR=0x80000000                  |
| SCTLR BITS: M (MMU)=0x00000000 C (Cache)=0x00000000              |
| CPU ID:   MIDR=0x510f2111 TGran16=0x00000000 (or 0x1)           |
| CPU ISAR: ISAR0=0x00011120 ISAR1=0x00010001                      |
|                                                                  |
| FDT:      VALID FDT MAGIC (0xd00dfeed)                           |
| INITRD:   start=0x81000000 end=0x82080000                        |
| FDT MEM:  base=0x80000000 size=0x80000000                        |
| RSV MEM:  base=0x85600000 size=0x00100000                        |
| RSV MEM:  base=0x9d400000 size=0x02300000                        |
| RSV MEM:  base=0xa0000000 size=0x00400000                        |
|                                                                  |
| MEM 0x80000100 (TAGS):                                           |
|   +00: D00DFEED 0007DA46 00000038 00078A14                        |
|   +10: 00000028 00000011 00000010 00000000                        |
| MEM 0x80008000 (KERN): ...                                        |
| MEM 0x80080000 (TEXT): ...                                        |
| MEM 0x81000000 (RAMD): ...                                        |
|                                                                  |
| STAGE 0:  COMPLETE - CAPTURE PHOTO - HOLD POWER TO REBOOT          |
+------------------------------------------------------------------+
```

---

## 5. What to Photograph & Inspect

> [!IMPORTANT]
> **PHOTOGRAPH THE SCREEN FIRST, BEFORE ANY REBOOT!**  
> Always take a clear, focused photograph of the entire phone screen while Stage 0 is displayed, BEFORE attempting any button press or reboot.

Inspect three specific visual areas:
1. **Top Color Bars (Visual Calibration)**:
   - Are Red, Green, Blue, White solid, pure, uniform colors spanning the entire 1080px width?
   - Or are there diagonal rainbow bands, phase shifting, or color bleeding?
2. **Alignment Grid (Stride Check)**:
   - Are the vertical white lines perfectly vertical, razor-sharp, and spaced 40 pixels apart?
   - Or are they sheared diagonally at a 25% angle? (Shearing confirms 24-bit stride 3240 instead of 32-bit stride 4320).
3. **Diagnostic Text Lines**:
   - `ENTRY PC`: Confirms whether ABL entered at `0x80080000` (standard arm64 Linux) or `0x80008000` (LK style).
   - `REGIME`: Confirms whether active regime is EL1&0 or EL2.
   - `SCTLR BITS`: Confirms whether MMU (`M`) and D-cache (`C`) were off at handoff.
   - `MPIDR`: Identifies starting CPU core (Silver Core 0 `0x80000000` vs Gold Core 4 `0x80000100`).
   - `TGran16`: Confirms whether 16 KB page granule is architecturally supported (`1`) or unsupported (`0`).
   - `FDT`: Verifies whether `x0` pointed to a valid Device Tree (`0xd00dfeed`).

---

## 6. Table of Outcomes & Diagnostic Interpretation

| Outcome | Observed Screen / Behavior | Probable Cause | Technical Diagnosis | Next Concrete Action |
|---|---|---|---|---|
| **A** | **Solid RGBW Bars, Vertical Grid, Readable Text** | **Expected Success** | 4 bpp `XRGB8888` confirmed; Stride 4320 confirmed; ABL arm64 handoff working. | Record register values in test template. Proceed to Stage 0b (PSCI Gold core bringup). |
| **B** | **Diagonal Rainbow Bands, Sheared Grid Lines** | **Format Mismatch** | DRAM framebuffer is packed 24-bit `RGB888` (stride 3240), NOT 32-bit `XRGB8888`. | Rebuild shim with `con_bpp = 3` (stride 3240) and test again to confirm 24-bit alignment. |
| **C** | **Black Screen (Backlight on, no text)** | **Link Address or Base Mismatch** | ABL entered at a different base, or splash framebuffer base differs from `0x9d400000`. | Read `/sys/fs/pstore/console-ramoops-0` in recovery to see if shim executed and what entry PC was logged. |
| **D** | **Black Screen (Backlight off, immediate reboot)** | **Image Format or DTB Rejection** | ABL rejected boot image header or failed DTB board-id matching. | Try next image variant in selection table. Compare header fields with `recovery_test.img`. |
| **E** | **Instant Reboot Loop / Maroon Screen** | **Early Trap or Exception** | Exception taken before MMU init, or hardware watchdog triggered. | Maroon panic screen displays `FAR_ELx` and `ESR_ELx`. Read `console-ramoops-0` in recovery. |
| **F** | **Screen Unchanged (still shows FASTBOOT logo or splash)** | **Wrong FB base / Image not run / Early hang** | ABL did not execute payload, or jumped to wrong address, or framebuffer is not at `0x9d400000`. | Read `/sys/fs/pstore/console-ramoops-0` in recovery. If log exists, shim executed (FB issue); if empty, ABL failed to run image. |

---

## 7. Recovery Procedure & Pstore Readback Protocol

> [!CAUTION]
> **DO NOT LET THE PHONE BOOT INTO MIUI!**  
> If the device boots normal MIUI, MIUI's kernel will re-initialize its own logging subsystem, console, and memory allocators, **overwriting the 2 MB ramoops buffer at `0xa0000000`**. You will lose the diagnostic log!

### Step 1: Force Reboot directly into Fastboot
1. From the diagnostic screen or hang, **hold Power + Volume Down together continuously** until the screen turns off and the orange FASTBOOT logo appears.
   *(Note: This continuous button hold is **`UNVERIFIED`** for direct warm-reboot into fastboot; do not release until the FASTBOOT screen is visible).*
2. Release both buttons once the FASTBOOT screen is visible.

### Step 2: Boot Recovery Image from RAM
Once in fastboot mode, boot the working recovery image (which contains root adb and the pstore driver):

```powershell
fastboot boot inputs/recovery_test.img
```

Wait 15–20 seconds for recovery to boot.

### Step 3: Read and Save the Persistent Ramoops Log
Confirm root adb access and pull the console zone buffer:

```powershell
adb pull /sys/fs/pstore/console-ramoops-0 stage0_ramoops.log
```

Privacy check (never paste its output):
```powershell
Select-String -Path stage0_ramoops.log -Pattern 'serial|imei|PARTUUID|androidboot\.|MAC address'
```

*(Expected size: a few kilobytes containing the `=== LAVENDER STAGE 0 DIAGNOSTIC START ===` banner and identical register values to the on-screen console).*

---

## 8. Redaction Warning (Mandatory Privacy Check)

> [!WARNING]
> **DO NOT PASTE UNREDACTED LOGS!**  
> Ramoops dumps (`console-ramoops-0`) and recovery `dmesg` contain unique device identifiers, including:
> - Device serial number (`androidboot.serialno=...`)
> - Baseband / modem serials and MEID/IMEI
> - Storage partition UUIDs (`PARTUUID=...`)
> - Wi-Fi and Bluetooth MAC addresses
>
> **Before pasting or committing any log**:
> 1. Open `stage0_ramoops.log` in a text editor.
> 2. Search for and replace serial numbers and unique hashes with `[REDACTED]`.
> 3. Verify that only diagnostic hardware parameters (addresses, registers, sizes) remain.

---

## 9. Stage 0 Live Hardware Execution Report (`CONFIRMED`)

- **Execution Date**: 2026-10-24
- **Image Variant Tested**: `shim/out/stage0-boot-gz-ramdisk.img` (532,480 bytes)
- **Host-side fastboot result**: `PASS` (Image sent and booted via temporary RAM boot).
- **Visual Inspection (Photos)**:
  - Top Color Bars (Red/Green/Blue/White): **Pure, solid, uniform colors across the entire 1080px panel**.
  - Alignment Grid: **Razor-sharp vertical lines spaced exactly 40px apart**, zero diagonal shearing.
  - Visual format conclusion: **`CONFIRMED 4 bpp XRGB8888 (stride 4320)`**.
- **Diagnostic Register Measurements (Screen & Pstore Log)**:
  - `ENTRY PC`: `0x0000000080080000` (ABL honours arm64 Image text_offset `0x80000`).
  - `x0 (FDT pointer)`: `0x853FD000` (valid FDT magic `0xd00dfeed`).
  - `x1`: `0x00000000` | `x2`: `0x00000000` | `x3`: `0x00000000`
  - `CurrentEL`: `EL1` (Kernel regime).
  - `REGIME`: `EL1&0 (KERNEL/USER REGIME)`
  - `DAIF`: `0x000003C0` (all interrupts D, A, I, F masked).
  - `SCTLR_EL1`: `0x00C00800` (MMU `M = 0`, D-Cache `C = 0`, I-Cache `I = 0` are completely OFF).
  - `MIDR_EL1`: `0x51AF8014` (Kryo 260 Silver, Cortex-A53 r0p4).
  - `MPIDR_EL1`: `0x80000000` (CPU0, Silver cluster).
  - `ID_AA64MMFR0_EL1`: `TGran16 = 0` (**16 KB page granule NOT supported on Silver core!**).
  - `ID_AA64ISAR0_EL1`: `0x00011120` | `ID_AA64ISAR1_EL1`: `0x00000000` (ARMv8.0-A baseline, no LSE atomics).
- **FDT Inspection**:
  - `linux,initrd-start`: `0x855FE000` | `linux,initrd-end`: `0x855FE02C` (44 bytes). ABL places ramdisk dynamically in low RAM and ignores header `ramdisk_addr 0x81000000`.
  - Reserved memory: exact match to `live.dts` carveouts (display `0x9D400000`, pstore `0xA0000000`).
- **Pstore Recovery Channel**:
  - Recovery kernel parsed the persistent ramoops buffer at `0xa0000000` as `/sys/fs/pstore/console-ramoops-0` (1,955 bytes).
  - Memory survived `Power + VolumeDown` warm reboot into fastboot and `fastboot boot inputs/recovery_test.img`.
- **Low RAM Scrubbing**:
  - `0x80000100`, `0x80008000`, and `0x81000000` held residual data in run 1 and high-entropy data in run 2, proving low RAM is **NOT** scrubbed between boots. Do not use these addresses as markers of our image.

---

## 10. Stage 0b Runbook & Execution Protocol

Stage 0b evaluates CPU capabilities on the performance cluster (Kryo 260 Gold / Cortex-A73 derivative) and probes PSCI CPU bringup:
1. **Display fixes**: Strict 43-column wrapping (no text running past right edge), 64-bit MPIDR and cache bit, cell-aware FDT memory parsing (Bank 1 reads `0x0000000100000000`).
2. **Boot core registers**: `ID_AA64PFR0_EL1`, `ID_AA64MMFR0/1/2_EL1` (decoding PARange, TGran4/16/64), `CTR_EL0`, `CLIDR_EL1`, `CNTFRQ_EL0`, and `CNTVCT_EL0` twice (proving timer runs).
3. **PSCI probe**: Inspects `/psci` and `/cpus/cpu@*` nodes; calls `PSCI_VERSION` (`0x84000000`) via detected conduit (`smc #0`).
4. **Gold core wake**: Issues ONE `CPU_ON_64` (`0xC4000003`) call for `cpu@100` (`reg = 0x100`). Secondary entry (`secondary_entry`) configures its own stack, sets VBAR, reads CurrentEL, MIDR, MPIDR, MMFR0/1/2 (checking `TGran16`), ISAR0/1, SCTLR, writes to shared struct using aligned stores (Device memory rule), cleans to PoC (`dc civac` + `dsb sy`), sends `sev`, and parks in `wfe`.
5. **Bounded timeout**: Primary waits up to ~3 seconds using `CNTVCT_EL0` (never hangs indefinitely).
6. **Progress markers**: Emits `[0B:1]`, `[0B:2]`, `[0B:3]`, and `=== STAGE 0B DONE ===`.

### 10.1 Image Variants Available for Stage 0b

| Priority | Image File | Payload | Ramdisk | Size (Bytes) | SHA-256 |
|---|---|---|---|---|---|
| **1 (TRY FIRST)** | **`shim/out/stage0b-boot-gz-ramdisk.img`** | `Image_0b.gz-dtb` | 44-byte dummy | 536,576 | `6a2671e0cc4416a89206bb69a3bc69b48714ac2067a6061c92becf4efce6f8a3` |
| **2** | **`shim/out/stage0b-boot-gz.img`** | `Image_0b.gz-dtb` | None | 532,480 | `299dddbced10174e3d18c873ac9afb57f0432cb26a5c282dd7aef282a9ba3d78` |
| **3** | **`shim/out/stage0b-boot-ramdisk.img`** | Raw `Image-dtb_0b` | 44-byte dummy | 647,168 | `f88688601ce1d94a887c4774588f596cc414acb16d4fe803f4ac34fb1cb05ba5` |
| **4** | **`shim/out/stage0b-boot.img`** | Raw `Image-dtb_0b` | None | 643,072 | `2568aba4980ba97cbd8e13bebaf0103735584053cc1458ffa22d5da205fda302` |

### 10.2 HUMAN ONLY Execution Command

Put the phone in Fastboot mode (Hold Volume Down + Power) and run:

```powershell
fastboot boot shim/out/stage0b-boot-gz-ramdisk.img
```

*(If refused by ABL, try `stage0b-boot-gz.img`, then `stage0b-boot-ramdisk.img`)*.

### 10.3 What to Do on Specific Failure Modes & PSCI Return Decoding

1. **PSCI Return Value Decoding (`CPU_ON_64 RET`)**:
   Standard PSCI error return codes (signed 32-bit return values in 64-bit register `x0`):
   - `0x0000000000000000` (`0`): **`PSCI_SUCCESS`** — Firmware accepted the request and released the target core from reset.
   - `0xFFFFFFFFFFFFFFFF` (`-1`): **`PSCI_NOT_SUPPORTED`** — Function ID (`0xC4000003`) not implemented or disallowed by EL3 secure monitor.
   - `0xFFFFFFFFFFFFFFFE` (`-2`): **`PSCI_INVALID_PARAMETERS`** — Affinity/MPIDR target (`0x100`) or entry point address rejected.
   - `0xFFFFFFFFFFFFFFFD` (`-3`): **`PSCI_DENIED`** — Access denied or core cannot be turned on in current security state.
   - `0xFFFFFFFFFFFFFFFC` (`-4`): **`PSCI_ALREADY_ON`** — **INFORMATIVE (NOT FAILURE)**. The target core is already awake or out of reset. The shim treats this as informative and waits for the shared struct anyway.
   - `0xFFFFFFFFFFFFFFFB` (`-5`): **`PSCI_ON_PENDING`** — Target core is transitioning state.
   - `0xFFFFFFFFFFFFFFFA` (`-6`): **`PSCI_INTERNAL_FAILURE`** — Power controller / firmware internal error.

2. **On TIMEOUT (`GOLD CORE STATUS: TIMEOUT`)**:
   - The primary core waited ~3 seconds (timed via `CNTVCT_EL0` using `CNTFRQ_EL0` or FDT clock-frequency `0x124f800`) but the secondary core did not set `STG0B_GOLD_MAGIC` (`0x5354473042474c44`).
   - If `CPU_ON_64 RET` was `0` or `-4` (`ALREADY_ON`), check whether `magic` was set to `STG0B_EXC_MAGIC` (`0x5354473042455843`). If the secondary core took an early exception trap, its dedicated vector handler recorded `exc_slot`, `exc_esr`, `exc_far`, and `exc_elr` into the shared struct.
   - Photograph the screen and proceed immediately to Pstore Readback (§10.4).

3. **On a PANIC (Maroon Screen on Primary Core)**:
   - Indicates an unexpected exception was caught by the primary core vector table.
   - Note the displayed `FAR_ELx`, `ESR_ELx`, and `SLOT`.
   - Hold Power + Volume Down into fastboot, boot recovery, and pull the log.

4. **On Screen Blank / Unchanged**:
   - Hold Power + Volume Down continuously until the orange FASTBOOT logo appears.
   - Boot recovery (`fastboot boot inputs/recovery_test.img`) and check if `console-ramoops-0` exists. If it exists, the shim executed but display failed; if absent, ABL did not execute the image.

### 10.4 Pstore Readback Protocol (CRITICAL RULES)

> [!CAUTION]
> 1. **NEVER let MIUI boot between the test and readback!** MIUI's kernel overwrites the 2 MB buffer at `0xa0000000`.
> 2. **Pull into a NEW filename each time** (`stage0b_ramoops.log`).
> 3. **Compare file size before opening**: expected size is a few kilobytes (~2–4 KB). If size is ~230 KB, MIUI booted and overwritten the buffer.
> 4. **Grep for identifiers and NEVER paste grep output!**

Steps:
1. From the Stage 0b screen, **hold Power + Volume Down** until the orange FASTBOOT screen appears.
2. Boot recovery from RAM:
   ```powershell
   fastboot boot inputs/recovery_test.img
   ```
3. Once booted into recovery, pull the log to a **new file**:
   ```powershell
   adb pull /sys/fs/pstore/console-ramoops-0 stage0b_ramoops.log
   ```
4. Verify file size:
   ```powershell
   (Get-Item stage0b_ramoops.log).Length
   ```
   *(Expected: ~2,000 to ~4,000 bytes)*.
5. Privacy check (never paste its output):
   ```powershell
   Select-String -Path stage0b_ramoops.log -Pattern 'serial|imei|PARTUUID|androidboot\.|MAC address'
   ```
   *(Confirm zero unexpected leaks; NEVER paste this grep output).*

---

## 11. Stage 0c Overview & Prebuilt Artifacts

Stage 0c is built in `shim/out/`:
- Fills ramdisk with a position-dependent test pattern (`word[i] = byte_offset_i = i * 4` in 32-bit LE words).
- Validates ABL ingestion and placement in `/chosen` (`linux,initrd-start`, `linux,initrd-end`).
- Computes expected vs observed checksums for First 4 KB, Middle 4 KB, and Last 4 KB:
  $$\text{expected\_csum} = (O \ll 10) + 2095104 = (O \ll 10) + \text{0x1FF800}$$
  Evaluated strictly via formula arithmetic in the shim (`calc_expected_4k_csum`) without hex literals.
- Host-side validation test added in [`tools/test_pattern_csum.py`](file:///c:/Users/Phoenix/Documents/ios-lavender/tools/test_pattern_csum.py) to independently verify the formula and generated binary files for 20 MB, 64 MB, and 160 MB sizes.
- Prints Device Tree base pointer `x0` and total DTB size (`fdt_totalsize`).
- Performs a READ-ONLY scan in 4 KB steps (aligned 8-byte reads) for `"ANDROID!"` (`0x2144494F52444E41ULL`) across 6 free DRAM ranges (~3.5 GB).
- Builds 20 MB (baseline), 64 MB (upper bound test 1), and 160 MB (upper bound test 2) variants to probe ABL limits.

### Stage 0c Built Artifacts:
- `out/stage0c-boot-gz-20m.img` (or `stage0c-boot-gz-ramdisk.img`): 21,499,904 bytes | SHA-256: `b4bf8ff6e74582cf4383597c2fdda32a294afcd8e31850e2b07257f7de1d2829`
- `out/stage0c-boot-gz-64m.img`: 67,637,248 bytes | SHA-256: `b3b88faeb909c8267e1b9dfcbe8a7e46b060639e7a5a7d1f3b1e6548b0f00677`
- `out/stage0c-boot-gz-160m.img`: 168,300,544 bytes | SHA-256: `29be2af1e7c8b1e6adef89cd8ccc1b0fe671e66e0a284e7875f95b8646ae8ce0`
- `out/stage0c-boot-gz.img`: 528,384 bytes | SHA-256: `fcc9bd690aa1d2413228ecc046f4f8ffe62045ffe48459a4ad1147433f8a9fe1`
- `out/stage0c-boot-ramdisk.img`: 21,598,208 bytes | SHA-256: `b6f254064fc6b73f09e717b1eacd65a694542a3eecc14e4dffe262d9145e77c5`
- `out/stage0c-boot.img`: 626,688 bytes | SHA-256: `6bece85b2b37acffbc481115c98996ef059b7098552f4a108321488ea4f4e7e5`

---

## 12. Verified Stage 0b Hardware Test Report (`CONFIRMED`)

Source: `stage0b_ramoops.log` (2,622 bytes, 77 lines) read back from `/sys/fs/pstore/console-ramoops-0`:

```markdown
### Stage 0b Hardware Test Report
- **Date / Time**: 2026-10-26
- **Image Variant Booted**: stage0b-boot-gz-ramdisk.img (Recommended Variant 1)
- **Visual Display Check**:
  - Any text running past right edge: NO (all labels and hex values aligned within 43 columns)
  - Second memory bank displayed as: 0x0000000100000000 (Base: 0x100000000, Size: 0x7E4C0000)
  - Screen Overflow: Overflowed after line ~45 ("PSCI METHOD: smc"); pstore log had 100% of the output.
- **Boot Core Architectural Registers (Core 0, Silver)**:
  - `EL`: 0x00000001, `DAIF`: 0x000003C0, `SCTLR`: 0x00C00800
  - `MPIDR_EL1`: 0x0000000080000000
  - `MIDR_EL1`: 0x0000000051AF8014 (part 0x801, Kryo 260 Silver r0p4)
  - `ID_AA64PFR0_EL1`: 0x0000000001002222 (all ELs AArch64+AArch32, FP/AdvSIMD implemented, GIC sysreg = 1)
  - `ID_AA64MMFR0_EL1`: 0x0000000000001122 (PARange: 2 = 40-bit, TGran16: 0 = UNSUPPORTED, TGran4: 0, TGran64: 0)
  - `ID_AA64MMFR1_EL1`: 0x0000000000000000
  - `ID_AA64MMFR2_EL1`: 0x0000000000000000
  - `ID_AA64ISAR0_EL1`: 0x0000000000011120
  - `ID_AA64ISAR1_EL1`: 0x0000000000000000 (ARMv8.0-A baseline: no PAN, VHE, LSE atomics, HAFDBS)
  - `CTR_EL0`: 0x0000000084448004 (64-byte lines)
  - `CLIDR_EL1`: 0x000000000A200023
  - `CNTFRQ_EL0`: 0x000000000124F800 (19.2 MHz)
  - `CNTVCT_EL0 (vct0 / vct1 / delta)`: 0x2EA8DD73 / 0x2EB532BB / 0x000C5548
  - Timer advancing confirmed: YES (CNTVCT RUNS PROVEN)
- **PSCI & FDT Probing**:
  - `/psci` compatible: arm,psci-1.0
  - `/psci` method: smc
  - CPU nodes: cpu@0-3 and cpu@100-103 all specify enable-method = "psci"
  - `PSCI_VERSION` return: 0x0000000000010000 (PSCI 1.0)
- **Gold Core (Core 4, reg 0x100) Bringup**:
  - `CPU_ON_64` return code: 0x0000000000000000 (0: PSCI_SUCCESS)
  - Wakeup status: WAKEUP SUCCESS
  - `GOLD CURRENTEL`: 0x0000000000000001 (EL1)
  - `GOLD MIDR`: 0x0000000051AF8002 (part 0x800, Kryo 260 Gold r0p2)
  - `GOLD MPIDR`: 0x0000000080000100
  - `GOLD SCTLR`: 0x0000000000C00800 (MMU and caches off)
  - `GOLD MMFR0`: 0x0000000000101122
  - `GOLD TGran16`: 0x0000000000000001 (**CONFIRMED: 16KB GRANULE SUPPORTED ON GOLD CORE!**)
  - `GOLD ISAR0 / ISAR1`: 0x0000000000011120 / 0x0000000000000000
- **Pstore Readback Verification**:
  - Pulled into new filename (`stage0b_ramoops.log`): YES
  - File size: 2,622 bytes (expected ~2–4 KB)
  - Identifiers verified redacted: YES (Select-String privacy check clean)
  - Final marker `=== STAGE 0B DONE ===` present: YES
```

---

## 12b. Verified Stage 0c Hardware Test Report (`CONFIRMED`)

Source: `stage0c_ramoops.log` (2,342 bytes, 53 lines) read back from `/sys/fs/pstore/console-ramoops-0`:

```markdown
### Stage 0c Hardware Test Report
- **Date / Time**: 2026-11-05
- **Image Variant Booted**: stage0c-boot-gz-ramdisk.img (20 MB dummy ramdisk variant)
- **Phase 1: Chosen Initrd Inspection & Bounds**:
  - `INITRD BOUNDS`: start = 0x841FF000, end = 0x855FF000
  - `INITRD SIZE`: 0x0000000001400000 (20,971,520 bytes = 20.0 MB)
  - `RAMDISK SIZE`: ACCEPTED (LARGE 20MB PLACED BY ABL)
- **Phase 2: Ramdisk Checksums (Placement & Ingestion)**:
  - `INITRD CSUM`: first_4k = 0x0601FC00, last_4k = 0x0601FC00
  - Status: Placement and bounds confirmed. Note caveat: identical first/last checksums result from the 4 KB repeating pattern in `ramdisk_20m.img`; data integrity across ingestion is unproven until tested with the position-dependent pattern (`word[i] = byte_offset_i`).
- **Phase 3: Read-Only Scan for 'ANDROID!' Magic Across Free DRAM (~3.5 GB)**:
  - Range 1 (`0x80000000 - 0x855FFFFF`, Bank 1 Low): 0 hits
  - Range 2 (`0x88F00000 - 0x8ABFFFFF`, Bank 1 Mid): 0 hits
  - Range 3 (`0x95000000 - 0x9D3FFFFF`, Bank 1 High): 0 hits
  - Range 4 (`0x9F700000 - 0x9F8FEFFF`, Bank 1 DFPS): 0 hits
  - Range 5 (`0xA0400000 - 0xFFFFFFFF`, Bank 1 Up): 0 hits
  - Range 6 (`0x100000000 - 0x17E4BFFFF`, Bank 2 High): **1 hit** at `0x000000011E4C0000`
  - Total Ranges Scanned: 6 (completed with zero page faults / data aborts)
  - Total Magic Hits: 1
  - Scan Result: `BOOT IMAGE BUFFER LOCATED IN RAM` at `0x11E4C0000`
- **Pstore Log Verification**:
  - Log captured completely in `stage0c_ramoops.log` (53 lines)
  - Final marker `=== STAGE 0C DONE ===` present: YES
```

---

## 13. Stage 1a Overview & Rebuilt Artifacts (Companion Cores Wakeup, No MMU)

Stage 1a is designed and built in `shim/out/`:
- Primary Silver Core 0 wakes companion Gold cores `0x101`, `0x102`, and `0x103` sequentially via PSCI `CPU_ON_64` (conduit: `smc`).
- Cores execute at EL1 with MMU and caches disabled.
- **Companion Core Isolation**:
  - Each core has its own dedicated 4 KB stack: `_sec_stack_core101`, `_sec_stack_core102`, `_sec_stack_core103`.
  - Each core has its own dedicated 64-byte result slot in `stage1a_shared` (`slots[0]`, `slots[1]`, `slots[2]`).
  - Primary Silver core clears the specific slot and flushes to PoC before calling `CPU_ON_64`.
  - Each companion core writes its own `slot_index` (0, 1, or 2) and `reported_mpidr` (read from `mpidr_el1`), along with `midr`, `mmfr0`, `tgran16`, `current_el`, and `sctlr`.
  - Primary core prints both the slot index and reported MPIDR from the core itself, cross-verifying them against target MPIDRs so results cannot be misattributed.
- **MPIDR RES1 Bug Fix**: AArch64 `MPIDR_EL1` has bit 31 set (`RES1` = `0x80000000`). Comparing raw `slot->reported_mpidr == mpidr` failed. Fixed by comparing masked affinity fields (`slot->reported_mpidr & 0x000000ff00ffffffULL`).
- Uses console paging with at least 8.0-second pauses; finishes with a final summary page that stays on screen indefinitely.

### Rebuilt Stage 1a Artifacts (Post-Fix):
- `out/stage1a-boot-gz-ramdisk.img`: 536,576 bytes | SHA-256: `8b4b138e856d5cb29cd112e2d391bb0255b446eb112deb63f1a9f29366f853e3` (Recommended #1)
- `out/stage1a-boot-gz.img`: 532,480 bytes | SHA-256: `3569aca888a4d7d302b731a48cdf3d53a9dbdea1f074cf668a02b8c44b38e38d`
- `out/stage1a-boot-ramdisk.img`: 647,168 bytes | SHA-256: `925d5736082730bc0f36669b1e1379d8e8307cad9890fb4781162569e5a2c21d`
- `out/stage1a-boot.img`: 643,072 bytes | SHA-256: `14f7a9e78f7878c745a25d6bb92ed02f14db6b78ab748f9445184ff09f1da00d`

### Historic Stage 1a Evidence Artifact (Tested on Hardware):
- `out/stage1a-boot-gz-ramdisk.img`: 536,576 bytes | SHA-256: `570e65feae2703f2c6183b452dd4e299f76aa2337f824e745c0ff2ed53047899`

---

## 13b. Verified Stage 1a Hardware Test Report (`CONFIRMED`)

Source: `stage1a_ramoops.log` (2,534 bytes, 71 lines) read back from `/sys/fs/pstore/console-ramoops-0`:

```markdown
### Stage 1a Hardware Test Report
- **Date / Time**: 2026-11-05
- **Image Variant Booted**: stage1a-boot-gz-ramdisk.img (SHA-256: 570e65feae2703f2c6183b452dd4e299f76aa2337f824e745c0ff2ed53047899)
- **PSCI Conduit**: `smc` (verified from `/psci` FDT node)
- **Core 0x101 (Gold Core 5) Bringup**:
  - `CPU_ON_64` return: 0x0000000000000000 (PSCI_SUCCESS)
  - `CORE SLOT`: slot index 0, expected 0 (no slot collision)
  - `REPORTED MPIDR`: 0x0000000080000101 (Aff1=0x01 Gold cluster, Aff0=0x01 Core 1, Bit 31 RES1 set)
  - `CORE MIDR`: 0x0000000051AF8002 (Kryo 260 Gold r0p2)
  - `CORE EL`: 1 (EL1)
  - `CORE SCTLR`: 0x0000000000C00800 (MMU and caches off)
  - `CORE MMFR0`: 0x0000000000101122
  - `CORE TGRAN16`: 1 (**CONFIRMED: 16 KB Granule Supported**)
- **Core 0x102 (Gold Core 6) Bringup**:
  - `CPU_ON_64` return: 0x0000000000000000 (PSCI_SUCCESS)
  - `CORE SLOT`: slot index 1, expected 1
  - `REPORTED MPIDR`: 0x0000000080000102 (Aff1=0x01, Aff0=0x02, Bit 31 RES1 set)
  - `CORE MIDR`: 0x0000000051AF8002 (Kryo 260 Gold r0p2)
  - `CORE EL`: 1 (EL1)
  - `CORE SCTLR`: 0x0000000000C00800 (MMU and caches off)
  - `CORE MMFR0`: 0x0000000000101122
  - `CORE TGRAN16`: 1 (**CONFIRMED: 16 KB Granule Supported**)
- **Core 0x103 (Gold Core 7) Bringup**:
  - `CPU_ON_64` return: 0x0000000000000000 (PSCI_SUCCESS)
  - `CORE SLOT`: slot index 2, expected 2
  - `REPORTED MPIDR`: 0x0000000080000103 (Aff1=0x01, Aff0=0x03, Bit 31 RES1 set)
  - `CORE MIDR`: 0x0000000051AF8002 (Kryo 260 Gold r0p2)
  - `CORE EL`: 1 (EL1)
  - `CORE SCTLR`: 0x0000000000C00800 (MMU and caches off)
  - `CORE MMFR0`: 0x0000000000101122
  - `CORE TGRAN16`: 1 (**CONFIRMED: 16 KB Granule Supported**)
- **Summary & SMP Readiness**:
  - All four Gold cores (0x100 from Stage 0b, and 0x101..0x103 from Stage 1a) are confirmed functional, independently wakeable via standard PSCI 1.0 SMC calls, and support 16 KB pages.
  - The false negative verdict on screen ("ONE OR MORE COMPANION CORES FAILED") was caused by comparing unmasked MPIDR `0x80000101 != 0x101`. Hardware bringup was 100% successful.
```

---

## 14. Stage 1b Overview & Prebuilt Artifacts (Gold Core 16 KB MMU Diagnostic)

Stage 1b is designed and built in `shim/out/` (DO NOT RUN until approved):
- Tests 16 KB translation granule identity MMU operation exclusively on Gold Core `0x100`.
- Gate: Checks `TGran16` first; if 0, aborts immediately with `STAGE_1B_ABORT_NO_TG16` marker without touching MMU registers.
- Builds 16 KB page tables (Root L2 table + 4 L3 page tables) identity-mapping ONLY:
  - Shim image, stacks, and shared struct (`0x80080000 - 0x800C0000`, Normal WB Inner Shareable)
  - Continuous splash framebuffer (`0x9D400000 - 0x9F700000`, Normal Non-Cacheable)
  - Persistent ramoops pstore (`0xA0000000 - 0xA0400000`, Device-nGnRnE)
  - All other 32 MB blocks are UNMAPPED (fault) to eliminate any speculative access to firmware carveouts.
- Installs `MAIR_EL1` (`0x000000000044ff00`), `TCR_EL1` (`0x00000002759cb51c`, `T0SZ=28`, `TG0=16KB`, `EPD1=1`, `TG1=16KB`, `IPS=40bit`), `TTBR0_EL1`.
- Stepwise progression markers and register read-backs in `stage1b_shared`:
  - Step A: Tables built and flushed to PoC (`STAGE_1B_TABLES_BUILT`)
  - Step B: Registers programmed and read back (`STAGE_1B_REGS_SET`)
  - Step C: MMU enabled (`SCTLR_EL1 = 0x00C01805`, `I=1, C=1, M=1`), execution under translation verified, `sctlr_after_mmu` and `mmu_test_result = 1` written (`STAGE_1B_DONE`)
  - **Zero MMU Teardown**: Gold Core 0x100 stays permanently in MMU-enabled mode. It flushes `stage1b_shared` to PoC via `dc civac`, signals `sev`, and branches directly into an assembly `wfe` loop (`gold_mmu_park`). No MMU disable, no return to C.
- Protected by active `sec_vectors` identity-mapped in L3 page tables.
- Uses console paging with at least 8.0-second pauses; finishes with a final summary page that stays on screen indefinitely.

### Stage 1b Built Artifacts:
- `out/stage1b-boot-gz-ramdisk.img`: 536,576 bytes | SHA-256: `3774105b03ca6355ed5bb61d9ef6df377633ef6aa2e22d328c4848273c9205ec` (Recommended #1)
- `out/stage1b-boot-gz.img`: 532,480 bytes | SHA-256: `0f831e7d35d9aff9b656f4c86b9ccf455bd10434a5ef773e5a6d3ee50fc6d1be`
- `out/stage1b-boot-ramdisk.img`: 741,376 bytes | SHA-256: `0437a7fc3d011f549b1c65821ad66e24e341c96e748916a3fe9de10b76be47fc`
- `out/stage1b-boot.img`: 737,280 bytes | SHA-256: `ddd6362c474ef2891c67d6455ecc6d816fbe4794ba6f3b99bd6657fd3d124c12`

---

## 14b. Verified Stage 1b Hardware Test Report (`CONFIRMED`)

Source: `stage1b_ramoops.log` (39 lines) read back from `/sys/fs/pstore/console-ramoops-0`:

```markdown
### Stage 1b Hardware Test Report
- **Date / Time**: 2026-11-06
- **Image Variant Booted**: stage1b-boot-gz-ramdisk.img (SHA-256: 3774105b03ca6355ed5bb61d9ef6df377633ef6aa2e22d328c4848273c9205ec)
- **Target Core**: Kryo 260 Gold Core 4 (MPIDR `0x80000100`, reg `0x100`)
- **TCR Configuration & Verification**:
  - `TCR DECODE`: 0x00000002759CB51C (16 KB translation granule)
  - `T0SZ / TG0`: T0SZ = 28 (0x1C), TG0 = 16 KB (0b10)
  - `IRGN0 / ORGN0`: IRGN0 = WBWA (0x1), ORGN0 = WBWA (0x1)
  - `SH0 / IPS`: SH0 = Inner Shareable (0x3), IPS = 40-bit (0b010)
  - `T1SZ / TG1`: T1SZ = 28 (0x1C), TG1 = 16 KB (0b01)
  - `EPD1 / SH1`: EPD1 = 1 (TTBR1 walks disabled), SH1 = Inner Shareable
- **SCTLR Configuration**:
  - Init SCTLR: 0x00C00800 (MMU off, C off, I off)
  - Target SCTLR: 0x00C01805 (M=1, C=1, I=1)
- **Execution & Register Readbacks on Gold Core 0x100**:
  - `CPU_ON_64 RET`: 0x0000000000000000 (PSCI_SUCCESS)
  - `GOLD CURRENTEL`: 1 (EL1)
  - `GOLD MIDR`: 0x51AF8002 (Kryo 260 Gold r0p2)
  - `GOLD MPIDR`: 0x80000100 (Core 0x100)
  - `GOLD MMFR0`: 0x00101122 (TGran16 = 1)
  - `GOLD TGRAN16`: 1
  - `SCTLR BEFORE`: 0x00C00800
  - `MAIR READBACK`: 0x000000000044FF00
  - `TCR READBACK`: 0x00000002759CB51C
  - `TTBR0 READBACK`: 0x0000000080090000
  - `SCTLR AFTER MMU`: 0x0000000000C01805
  - `MMU RESULT`: 0x0000000000000001
  - `STAGE MARKER`: 0x00003142444F4E45 ("1BDONE")
  - `MMU TRANSLATION`: ACTIVE & PRESERVED (NO TEARDOWN)
  - `GOLD CORE 0x100`: Parked in MMU-enabled assembly WFE loop (`gold_mmu_park`)
- **Shared Memory Readback (MMU Off -> On Coherency)**:
  - Primary Silver Core 0 (running with MMU and caches disabled) read all results, markers, and register values correctly from `stage1b_shared` after Gold Core's `dc civac` and `sev`.
- **Verdict**:
  - 16 KB MMU IDENTITY TRANSLATION PROVEN ON HARDWARE!
- **Architectural Scope Limits (What Stage 1b Does NOT Prove)**:
  - Device and Non-cacheable mappings were never accessed under the MMU.
  - The exception handler was never exercised with the MMU on.
  - TTBR1 (EPD1=1) and high virtual addresses were not tested.
  - 32 MB block descriptors were not tested (Level 3 16 KB page descriptors only).
  - Multi-core MMU concurrency was not tested.
  - Interrupts, GIC, and timers were not active.
```



