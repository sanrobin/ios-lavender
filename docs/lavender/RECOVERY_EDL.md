# Emergency Download (EDL 9008) Recovery Guide: Xiaomi Redmi Note 7 (`lavender`)

> [!WARNING]
> **LAST RESORT ONLY**:
> Qualcomm EDL 9008 mode is strictly a last-resort procedure for a **completely dead bootloader** (e.g. `xbl`/`abl` erased or corrupted, where the device cannot enter Fastboot mode).
> For all standard boot errors, kernel panics, or loop conditions, **ALWAYS use Fastboot recovery** with the official MIUI V12.5.3.0 Global ROM (see [`docs/lavender/RECOVERY.md`](file:///c:/Users/Phoenix/Documents/ios-lavender/docs/lavender/RECOVERY.md)).
> **Status: UNVERIFIED.** EDL flashing has NOT been tested on this physical handset.

---

## 1. Overview & Context

Qualcomm Emergency Download Mode (`Qualcomm HS-USB QDLoader 9008`, USB VID `05c6`, PID `9008`) is embedded directly into the SDM660 Primary Boot ROM (PBL). It allows an external host PC to transmit a signed Qualcomm programmer (`prog_emmc_firehose_Sdm660_ddr.elf`) via the Sahara protocol to communicate directly with internal eMMC flash memory.

Under our development safety guidelines:
1. All kernel and shim tests are executed via **`fastboot boot <image>` (temporary RAM load only)**.
2. The bootloaders (`xbl`, `abl`), recovery, modem, and partition table (GPT) are **never written to**.
3. Storage write operations are restricted strictly to the `userdata` LBA range (eMMC write-fence).
Therefore, EDL mode should never be needed under normal project execution.

---

## 2. Hardware Test Points & Physical Entry

When the bootloader is completely corrupted and key combinations fail to enter Fastboot:

### Required Tools
- Plastic pry pick and heat source (hairdryer / heat gun) to soften back cover adhesive.
- Fine metal tweezers or copper wire for bridging.
- USB Type-C data cable connected to PC.

### Hardware Steps
1. **Power Off & Open Back Cover**:
   - Gently warm the perimeter of the glass back cover.
   - Slice through adhesive with a plastic pick and lift the rear cover.
   - Unscrew the metal motherboard shield.
   - **MANDATORY SAFETY STEP**: Disconnect the battery flex cable from the motherboard before touching any pins.
2. **Locate EDL Test Points**:
   - On the `lavender` motherboard, two small gold circular test pads are located directly adjacent to the battery connector and fingerprint sensor socket.
3. **Bridge & Connect USB**:
   - Bridge the two test pads with tweezers.
   - While maintaining the bridge, plug the USB Type-C cable into the host PC.
   - Hold the bridge for 3 to 5 seconds after connection, then release.
4. **Host Enumeration Check**:
   - **Windows**: Device Manager -> **Ports (COM & LPT)** shows `Qualcomm HS-USB QDLoader 9008 (COMx)`.
   - **Linux**: `lsusb` shows `05c6:9008 Qualcomm, Inc. Gobi Wireless Modem (QDL mode)`.

---

## 3. Account Authorization & Risks (`UNVERIFIED`)

### 3.1 Xiaomi Server Authorization Requirement
- **Policy**: Beginning in late 2018, Xiaomi introduced server-side authorization checks for Qualcomm EDL flashing (Mi Flash). The official flashing utility contacts Xiaomi authentication servers to obtain an authorized RSA token before the Firehose programmer accepts partition write commands.
- **Consumer Accounts**: Standard Mi accounts cannot authorize EDL flashing; an authorized Xiaomi Service Account is required.
- **Lavender Status**: **Probable, but UNVERIFIED on this specific unit**. Community reports confirm that Snapdragon 660 devices (Redmi Note 7) enforce authentication, but without testing an actual EDL session on this physical device, authorization status cannot be guaranteed.

### 3.2 Unofficial Loaders & Third-Party Tools
- Modified or leaked engineering programmers (`prog_emmc_firehose_Sdm660_ddr.elf`) circulating in third-party forums claim to bypass authorization.
- **Risks**:
  1. **Supply-chain & malware risk**: Leaked binaries from untrusted sources.
  2. **DDR timing mismatch**: Programmers compiled for different DDR configurations (e.g. LPDDR4 vs LPDDR4X) can silently corrupt the eMMC controller state or cause permanent memory bus lockups.
- **Recommendation**: Unofficial loaders are **not recommended**. The primary defense against bricking remains strict adherence to the RAM-boot-only protocol.

---

## 4. Disaster Prevention Protocol Summary

To completely eliminate the risk of needing EDL:
1. **RAM Boot Only**: Always test using `fastboot boot <image>`. Never run `fastboot flash boot` during bring-up.
2. **Never Touch Critical Partitions**: Never write to `xbl`, `abl`, `tz`, `rpm`, `persist`, or the GPT.
3. **Strict eMMC Write-Fence**: Software writes confined strictly to `userdata` partition LBA boundaries, default OFF.
4. **Fastboot First**: If an image hangs, power cycle with `Power + Vol Down` and use Fastboot recovery (`flash_all_except_storage.bat`).
