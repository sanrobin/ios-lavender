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
- **Image Variant Tested**: [stage0-boot-gz-ramdisk.img / stage0-boot-gz.img / stage0-boot-ramdisk.img / stage0-boot.img]
- **Host-side fastboot output**: [Paste exact stdout/stderr from fastboot boot command]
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
  - `REGIME`: [EL1&0 / EL2]
  - `DAIF`: 0x________________
  - `SCTLR`: 0x________________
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
