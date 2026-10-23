# Xiaomi Redmi Note 7 (`lavender`) - Stage 0 Runbook & Verification Protocol

> **Purpose**: Execute the bare-metal diagnostic boot image (`stage0-boot.img`) via temporary RAM boot (`fastboot boot`).  
> **Safety Guarantee**: Does NOT flash any partition. Leaves internal storage (boot, recovery, userdata, system, modem, persist) completely untouched. Recovery is always a simple 10–15 second Power-button hold.

---

## 1. Preconditions & Safety Checklist

Before connecting the device or running any command, verify every precondition:

1. **Battery Level**:
   - Ensure the battery is charged **above 50%** (prevents power loss or brownout during bare-metal execution).
2. **Backups Verified**:
   - Primary GPT dump (`gpt_primary.bin`) verified: contains `"EFI PART"` magic at byte offset 512.
   - Secondary GPT dump (`gpt_backup.bin`) verified: contains `"EFI PART"` magic at byte offset 16384.
   - Stock partitions (`boot.img`, `recovery.img`, `modem.img`, `persist.img`, `misc.img`) copied off-machine to safe storage.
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

## 2. Boot Image Variants & Selection

The build system creates two distinct boot image variants in `shim/out/`:

| Image File | Description | Ramdisk Size | When to Use |
|---|---|---|---|
| **`out/stage0-boot.img`** | Pure bare-metal diagnostic image | `0` bytes (no ramdisk) | **TRY FIRST**: Cleanest payload without unnecessary components. |
| **`out/stage0-boot-ramdisk.img`** | Android Header v0 with dummy ramdisk | ~100 bytes (empty cpio.gz) | **FALLBACK**: Use if ABL refuses images with `ramdisk_size = 0`. |

### Refusal Symptoms (What a Rejection Looks Like):
1. **Terminal-level refusal**:
   - `fastboot boot` outputs: `FAILED (remote: 'invalid boot image')` or `FAILED (remote: 'dtb not found')` or `FAILED (remote: 'ramdisk size is 0')`.
2. **Bootloader-level rejection**:
   - Terminal shows `Sending 'boot.img' ... OKAY`, `Booting ... OKAY`, but screen stays completely black (backlight off) and the phone reboots straight back to fastboot or shuts off within <1 second without executing `_start`.
   - If this occurs with `stage0-boot.img`, immediately try `out/stage0-boot-ramdisk.img`.

---

## 3. HUMAN ONLY Execution Runbook

### Step 1: Boot Stage 0 Diagnostic Image
Run the temporary RAM boot command (do **NOT** run `fastboot flash`):

```powershell
fastboot boot shim/out/stage0-boot.img
```

*(If `stage0-boot.img` is refused, run `fastboot boot shim/out/stage0-boot-ramdisk.img`)*.

---

## 4. Expected On-Screen Visual Layout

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
| CPU EL/D: EL=0x00000001 DAIF=0x000003c0                          |
| CPU CTRL: SCTLR=0x00050838 MPIDR=0x80000000 (or 0x80000100)      |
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

Take a clear, focused photograph of the entire phone screen. Inspect three specific areas:

1. **Top Color Bars (Visual Calibration)**:
   - Are Red, Green, Blue, White solid, pure, uniform colors spanning the entire 1080px width?
   - Or are there diagonal rainbow bands, phase shifting, or color bleeding?
2. **Alignment Grid (Stride Check)**:
   - Are the vertical white lines perfectly vertical, razor-sharp, and spaced 40 pixels apart?
   - Or are they sheared diagonally at a 25% angle? (Shearing confirms 24-bit stride 3240 instead of 32-bit stride 4320).
3. **Diagnostic Text Lines**:
   - `ENTRY PC`: Confirms whether ABL entered at `0x80080000` (standard arm64 Linux) or `0x80008000` (LK style).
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
| **D** | **Black Screen (Backlight off, immediate reboot)** | **Image Format or DTB Rejection** | ABL rejected boot image header or failed DTB board-id matching. | Try `stage0-boot-ramdisk.img`. Compare header fields with `recovery_test.img`. |
| **E** | **Instant Reboot Loop / Maroon Screen** | **Early Trap or Exception** | Exception taken before MMU init, or hardware watchdog triggered. | Maroon panic screen displays `FAR_EL1` and `ESR_EL1`. Read `console-ramoops-0` in recovery. |

---

## 7. Recovery Procedure & Pstore Readback Protocol

> [!CAUTION]
> **DO NOT LET THE PHONE BOOT INTO MIUI!**  
> If the device boots normal MIUI, MIUI's kernel will re-initialize its own logging subsystem, console, and memory allocators, **overwriting the 2 MB ramoops buffer at `0xa0000000`**. You will lose the diagnostic log!

### Step 1: Force Reboot directly into Fastboot
1. Hold the **Power** button down for **10–15 seconds** until the screen turns off.
2. The instant the screen turns off, hold **Power + Volume Down** simultaneously:
   *(Note: This key combination is **`UNVERIFIED`** for direct warm-reboot into fastboot; hold until the orange FASTBOOT logo appears).*
3. Release both buttons once the FASTBOOT screen is visible.

### Step 2: Boot Recovery Image from RAM
Once in fastboot mode, boot the working recovery image (which contains root adb and the pstore driver):

```powershell
fastboot boot inputs/recovery_test.img
```

Wait 15–20 seconds for recovery to boot.

### Step 3: Read and Save the Persistent Ramoops Log
Confirm root adb access and read the console zone buffer:

```powershell
adb shell cat /sys/fs/pstore/console-ramoops-0 > stage0_ramoops.log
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

## 9. TEST_LOG_TEMPLATE (To Fill After Hardware Run)

Copy and fill this template for your report back:

```markdown
### Stage 0 Test Report
- **Date / Time**: 
- **Image Tested**: [stage0-boot.img / stage0-boot-ramdisk.img]
- **fastboot boot result**: [PASS / FAIL / REJECTED]
- **Visual Inspection**:
  - Top Color Bars (Red/Green/Blue/White): [Solid & Uniform / Diagonal Banding / Colors Swapped]
  - Alignment Grid: [Straight Vertical / Diagonal Tilt]
  - Visual format conclusion: [CONFIRMED 4 bpp XRGB8888 / CONFIRMED 3 bpp RGB888]
- **Diagnostic Register Values**:
  - `ENTRY PC`: 0x________________
  - `x0 (FDT pointer)`: 0x________________
  - `x1`: 0x________________
  - `x2`: 0x________________
  - `x3`: 0x________________
  - `CurrentEL`: [EL1 / EL2]
  - `DAIF`: 0x________________
  - `SCTLR_EL1`: 0x________________
  - `SCTLR M (MMU)`: 0x________________
  - `SCTLR C (Cache)`: 0x________________
  - `MIDR_EL1`: 0x________________
  - `MPIDR_EL1`: 0x________________ (Boot Core: [Silver 0x000 / Gold 0x100])
  - `ID_AA64MMFR0_EL1`: 0x________________ (TGran16: [0 = Unsupported / 1 = Supported])
  - `ID_AA64ISAR0_EL1`: 0x________________
  - `ID_AA64ISAR1_EL1`: 0x________________
- **FDT Inspection**:
  - Magic: [0xd00dfeed / None]
  - `linux,initrd-start`: 0x________________
  - `linux,initrd-end`: 0x________________
- **Ramoops Recovery Verification**:
  - `/sys/fs/pstore/console-ramoops-0` captured: [YES / NO]
  - Redacted before pasting: [YES]
  - Log contents match screen: [YES / NO]
```
