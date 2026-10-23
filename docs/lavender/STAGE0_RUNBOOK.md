# Xiaomi Redmi Note 7 (`lavender`) - Stage 0 Runbook & Verification Protocol

> **Purpose**: Execute the bare-metal diagnostic boot image (`stage0-boot.img`) via temporary RAM boot (`fastboot boot`).
> **Safety Guarantee**: Does NOT flash any partition. Leaves internal storage (boot, recovery, userdata, system, modem, persist) completely untouched. Recovery is always a simple 10–15 second Power-button hold.

---

## 1. Prerequisites & Host Build Instructions

### 1.1 Building `out/stage0-boot.img`
Run the build script on the host (with `aarch64-linux-gnu-gcc` and `python3`):

```bash
cd shim
chmod +x build_stage0.sh
./build_stage0.sh
```

**Build Output**:
- `shim/out/Image`: Raw bare-metal diagnostic image (~64 KB).
- `shim/out/lavender.dtb`: Extracted lavender DTB (~515 KB) matching `msm-id 0x13d`, `board-id 0x20008`.
- `shim/out/Image-dtb`: Concatenated ARM64 Image + Appended DTB.
- `shim/out/stage0-boot.img`: Packaged Android Boot Image (Header Version 0, page size 4096, base 0x0, kernel offset 0x8000).

*(Note: If building on Windows without a cross-compiler, the image can be built via CI / GitHub Actions workflow).*

---

## 2. HUMAN ONLY Runbook: Executing Stage 0

### Step 1: Put Phone in Fastboot Mode
1. Power off the phone completely.
2. Hold **Volume Down + Power** simultaneously until the orange FASTBOOT logo appears on screen.
3. Connect the phone to your PC via USB.
4. Verify host connectivity:
   ```powershell
   fastboot devices
   ```
   *(Expected output: `<device-serial>    fastboot`)*

### Step 2: Boot Diagnostic Image from RAM
Run the temporary RAM boot command (do **NOT** run `fastboot flash`):

```powershell
fastboot boot shim/out/stage0-boot.img
```

*(Expected terminal response: `Sending 'boot.img' ... OKAY`, `Booting ... OKAY`)*

---

## 3. Expected On-Screen Visual Layout

If the bootloader hands off successfully, the screen will light up immediately with the following layout:

```text
+------------------------------------------------------------------+
| [ RED BAR: 15px tall, full width (1080px)                      ] |
| [ GREEN BAR: 15px tall, full width (1080px)                    ] |
| [ BLUE BAR: 15px tall, full width (1080px)                     ] |
| [ WHITE BAR: 15px tall, full width (1080px)                    ] |
| [ Left: 4bpp Cyan (540px) ] [ Right: 3bpp Magenta (540px)      ] |
| [ White alignment grid on black: vertical lines every 40px     ] |
+------------------------------------------------------------------+
| STAGE 0: LAVENDER HARDWARE DIAGNOSTIC                            |
| STATUS:  MMU OFF, EL1, BARE METAL AARCH64                        |
|                                                                  |
| ENTRY PC:  0x0000000080080000 (or 0x80008000)                    |
| HANDOFF:   x0=0x80000100 x1=0x00000000                           |
| HANDOFF:   x2=0x00000000 x3=0x00000000                           |
| CPU EL/D:  EL=0x00000001 DAIF=0x000003c0                         |
| CPU CTRL:  SCTLR=0x00050838 MPIDR=0x80000000 (or 0x80000100)     |
| CPU ID:    MIDR=0x510f2111 TGran16=0x00000000 (or 0x1)          |
| CPU ISAR:  ISAR0=0x00011120 ISAR1=0x00010001                     |
|                                                                  |
| FDT:       VALID FDT MAGIC (0xd00dfeed)                          |
| INITRD:    start=0x81000000 end=0x82080000                       |
| FDT MEM:   base=0x80000000 size=0x80000000                       |
| RSV MEM:   base=0x85600000 size=0x00100000                       |
| RSV MEM:   base=0x9d400000 size=0x02300000                       |
| RSV MEM:   base=0xa0000000 size=0x00400000                       |
|                                                                  |
| MEM 0x80000100 (TAGS):                                           |
|   +00: D00DFEED 0007DA46 00000038 00078A14                       |
|   +10: 00000028 00000011 00000010 00000000                       |
| MEM 0x80008000 (KERN): ...                                       |
| MEM 0x80080000 (TEXT): ...                                       |
| MEM 0x81000000 (RAMD): ...                                       |
|                                                                  |
| STAGE 0: COMPLETE - CAPTURE PHOTO - HOLD POWER TO REBOOT         |
+------------------------------------------------------------------+
```

---

## 4. What to Photograph & Check

Take a single clear, focused photo of the entire phone screen. Inspect:
1. **Top Color Bars**:
   - Are Red, Green, Blue, White solid, pure, uniform colors spanning the entire width?
   - Or are there diagonal rainbow bands, phase shifting, or color bleeding?
2. **Alignment Grid**:
   - Are the vertical white lines perfectly vertical and razor-sharp?
   - Or are they sheared diagonally at a 25% angle?
3. **Diagnostic Text**:
   - What is `ENTRY PC`? (`0x80080000` vs `0x80008000`)
   - What is `MPIDR`? (Cluster/Core: `0x000` Silver Core 0 vs `0x100` Gold Core 4)
   - What is `TGran16`? (`0` = no 16KB support, `1` = 16KB supported)
   - Did `FDT` report valid magic `0xd00dfeed` at `x0`?

---

## 5. Recovery Procedure

To return to Android or Recovery:
1. **Hold the Power button down for 10–15 seconds**.
2. The phone will perform a warm reset.
   - To boot normal MIUI: Release Power when the Redmi/Mi logo appears.
   - To boot Recovery (TWRP/OrangeFox): Hold **Volume Up + Power**.
   - To boot Fastboot: Hold **Volume Down + Power**.

### Reading the Post-Reboot Ramoops Log:
After rebooting into recovery (TWRP/OrangeFox with root adb):
```powershell
adb shell cat /sys/fs/pstore/console-ramoops-0
```
*(If the pstore driver mounted the dump zone instead, check `cat /sys/fs/pstore/dmesg-ramoops-0`)*.
The exact diagnostic log written by the shim should be printed to your terminal.

---

## 6. Table of Outcomes & Next Steps

| Observed Screen / Behavior | Probable Cause | Technical Diagnosis | Next Concrete Action |
|---|---|---|---|
| **A. Solid RGBW Bars, Vertical Grid, Readable Text** | **Expected Success** | 4 bpp `XRGB8888` confirmed; Stride 4320 confirmed; ABL arm64 handoff working. | Record register values in `TEST_LOG_TEMPLATE`. Proceed to Stage 0b (PSCI Gold core wakeup). |
| **B. Diagonal Rainbow Bands, Sheared Grid Lines** | **Format Mismatch** | DRAM framebuffer is packed 24-bit `RGB888` (stride 3240), NOT 32-bit `XRGB8888`. | Rebuild shim with `con_init(3)` (stride 3240) and test again to confirm 24-bit alignment. |
| **C. Black Screen (Backlight on, no text)** | **Link Address or Base Offset Mismatch** | ABL entered at a different base (e.g. `0x80008000` vs `0x80080000`), or splash base differs from `0x9d400000`. | Check `/sys/fs/pstore/console-ramoops-0` in recovery to see if shim executed and what entry PC was logged. |
| **D. Black Screen (Backlight off, immediate drop)** | **Image Format or DTB Rejection** | ABL rejected boot image header or failed DTB board-id matching. | Compare `inputs/recovery_test.img` header fields against `stage0-boot.img`; check if dtb was stripped. |
| **E. Instant Reboot Loop / Panic Screen** | **Early Trap or Watchdog** | Exception taken before MMU init, or hardware watchdog fired. | Maroon panic screen displays `FAR_EL1` and `ESR_EL1`. Read `console-ramoops-0` in recovery. |

---

## 7. TEST_LOG_TEMPLATE (To Fill After Hardware Run)

Copy and fill this section in your report back to the agent:

```markdown
### Stage 0 Test Report
- **Date / Time**: 
- **fastboot boot result**: [PASS / FAIL]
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
  - Log contents match screen: [YES / NO]
```
