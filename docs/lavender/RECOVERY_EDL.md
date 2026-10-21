# Emergency Download (EDL 9008) Recovery Guide: Xiaomi Redmi Note 7 (`lavender`)

## 1. Overview

Qualcomm Emergency Download Mode (EDL / `Qualcomm HS-USB QDLoader 9008`) is the lowest-level recovery mechanism embedded in the SDM660 Primary Boot ROM (PBL). It allows flashing partition images directly to the internal eMMC storage when the bootloader (XBL/ABL), fastboot, or recovery partitions are corrupted or non-functional.

> [!IMPORTANT]
> Because our project strictly enforces **`fastboot boot <image>` (RAM-only loading)** and strictly forbids altering any bootloader, recovery, or GPT component, EDL mode should never be required during normal development. This document exists as a disaster recovery reference.

---

## 2. Hardware Test Points & Entry Procedure

To trigger EDL mode when fastboot cannot be accessed:

### Required Tools
- Plastic pry tool and heat source (hairdryer / heat gun) to soften back cover adhesive.
- Fine metal tweezers or copper jumper wire.
- USB Type-C data cable connected to PC.

### Hardware Steps
1. **Power Off & Disassemble**:
   - Power off device completely.
   - Remove the glass back cover.
   - Unscrew and remove the upper motherboard shield.
   - **MANDATORY**: Disconnect the battery flex cable from the motherboard. Bridging test points with the battery connected can cause electrical shorts.
2. **Locate Test Points**:
   - On the `lavender` motherboard, two small circular gold test pads are located adjacent to the battery connector and fingerprint sensor flex cable socket.
3. **Short Test Points & Connect USB**:
   - Use tweezers to bridge the two test points together.
   - While maintaining the bridge, plug the USB cable into the PC.
   - Hold the bridge for 3-5 seconds after plugging in, then release.
4. **Verify Host Enumeration**:
   - On Linux host: `lsusb` must show `05c6:9008 Qualcomm, Inc. Gobi Wireless Modem (QDL mode)`.
   - On Windows host: Device Manager under Ports (COM & LPT) must show `Qualcomm HS-USB QDLoader 9008 (COMx)`.

---

## 3. Firehose Programmer & Xiaomi Authorization Status

### Qualcomm Firehose Loader
- **Chipset**: Qualcomm Snapdragon 660 (SDM660).
- **Target Storage**: eMMC 5.1.
- **Programmer Binary**: `prog_emmc_firehose_Sdm660_ddr.elf` (or `.mbn`).
- Included in official Xiaomi Fastboot ROMs under `images/` or standalone repair packages.

### Xiaomi Account Authorization Status
- **Official Xiaomi Mi Flash**: On MIUI 10/11/12 builds for `lavender`, Xiaomi enabled server-side authorization checks in their official tools, refusing to flash via 9008 without a whitelisted Xiaomi Authorized Service Account.
- **Open-Source / Unlocked Bypass**:
  - The SDM660 generation (2018-2019) has publicly available patched/unlocked firehose loaders (`prog_emmc_firehose_Sdm660_ddr.mbn`) that bypass the server authentication handshake.
  - Open-source EDL utilities such as **`bkerler/edl`** (Python-based Qualcomm Sahara/Firehose tool) support flashing `lavender` without an authorized Xiaomi account using the raw XML partition layouts (`rawprogram0.xml`, `patch0.xml`).

---

## 4. Disaster Prevention Measures

To ensure EDL is never needed:
1. **Never run `fastboot flash boot`** or flash custom images during bring-up. Use `fastboot boot <image>`.
2. **Never modify the GPT partition table** or run `fastboot flash partition ...`.
3. **Never erase or write** to `xbl`, `xbl_config`, `abl`, `tz`, `rpm`, `hyp`, `modem`, or `persist`.
4. Restrict all storage driver writes strictly to the `userdata` LBA range using the driver-level write-fence.
