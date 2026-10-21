# Emergency Download (EDL 9008) Recovery Guide: Xiaomi Redmi Note 7 (`lavender`)

## 1. Overview

Qualcomm Emergency Download Mode (EDL / `Qualcomm HS-USB QDLoader 9008`) is the lowest-level recovery mechanism embedded in the SDM660 Primary Boot ROM (PBL). It allows flashing partition images directly to internal eMMC storage when the bootloader chain (`xbl`, `abl`, `tz`, `rpm`), fastboot, or recovery partitions are corrupted or unbootable.

> [!IMPORTANT]
> Because our project strictly enforces **`fastboot boot <image>` (RAM-only execution)** and strictly forbids modifying any bootloader, recovery, or partition table (GPT) component, EDL mode should never be required. This document exists strictly as a disaster recovery reference.

---

## 2. Hardware Test Points & Physical Entry

To enter EDL mode when fastboot and recovery cannot be booted:

### Required Tools
- Plastic pry tool and heat source (hairdryer / heat gun) to soften back cover adhesive.
- Fine metal tweezers or copper jumper wire.
- USB Type-C data cable connected to PC.

### Hardware Steps
1. **Power Off & Disassemble**:
   - Power off the device completely.
   - Gently heat the perimeter of the glass back cover to soften the adhesive, then slice through with a plastic pick.
   - Unscrew and remove the upper metal motherboard shield.
   - **MANDATORY**: Disconnect the battery flex cable from the motherboard. Bridging test points with the battery connected can cause permanent electrical damage to motherboard components.
2. **Locate Test Points**:
   - On the `lavender` motherboard, two small circular gold test pads are located adjacent to the battery connector and fingerprint sensor flex cable socket.
3. **Short Test Points & Connect USB**:
   - Use tweezers to bridge the two test points together.
   - While maintaining the bridge, plug the USB cable into the PC.
   - Hold the bridge for 3-5 seconds after plugging in, then release.
4. **Verify Host Enumeration**:
   - On Windows: Device Manager under **Ports (COM & LPT)** must show `Qualcomm HS-USB QDLoader 9008 (COMx)`.
   - On Linux: `lsusb` must show `05c6:9008 Qualcomm, Inc. Gobi Wireless Modem (QDL mode)`.

---

## 3. Account Authorization Requirements & Source Evaluation

### Assessment: Does Lavender EDL Require an Authorized Account?
- **Status**: **Probable, not verified for lavender specifically**.

### What Could Be Confirmed
- **Xiaomi Official Policy**: Beginning in late 2018, Xiaomi instituted server-side authorization requirements across Qualcomm EDL (9008) flashing tools (Mi Flash / Mi Flash Pro). The official flashing utility contacts Xiaomi servers during the Sahara/Firehose handshake to obtain a signed token before accepting programmer commands. Standard consumer Mi accounts cannot authorize EDL flashing.
- **Service Center Requirements**: Standard Xiaomi repair documentation indicates that flashing dead or unbootable devices via 9008 requires an authorized Xiaomi Service Account.

### What Could NOT Be Confirmed
- Whether `lavender`'s specific Primary Boot ROM (PBL) and OEM-signed Firehose loaders enforce this authentication check across all regional variants, board revisions, and eMMC configurations.
- Without running an EDL flash test on this specific physical handset, it cannot be confirmed whether the user's unit would be blocked by an auth challenge or accept raw programmer packets.

### Claim Sources & Origins
1. **Xiaomi Service Bulletins (Late 2018)**: Announced strict anti-rollback protection (ARP) and server authorization for EDL 9008 flashing on Snapdragon 660 and subsequent platforms.
2. **Community Device Sub-Forums (XDA Developers, 4PDA)**: Numerous user reports from 2019 onward report `Unauthorized Xiaomi Account` errors when attempting EDL unbrick via Mi Flash on Redmi Note 7 devices.

### Unofficial Loaders & Bypass Tools
Modified engineering loaders and third-party flashing tools circulate in enthusiast communities. However, such unofficial tools:
- Carry significant supply-chain and malware risks from unvetted binary distributors.
- Carry severe hardware compatibility risks: mismatched DDR timing configurations can cause silent memory bus corruption or unrecoverable hardware state.
- **Are neither recommended, linked, nor named here as a viable recovery route.**

---

## 4. Disaster Prevention Strategy

Because recovery from a hard brick may not be available to the user (due to the probable authorization lock and the lack of a verified, safe unauthenticated recovery route), the project's primary safety strategy is:

1. **RAM-Boot Only**: Every development kernel and shim is booted strictly from RAM via `fastboot boot <image>`. The on-flash `boot` partition is never overwritten.
2. **No GPT or Bootloader Changes**: Partition tables (`mmcblk0` GPT), primary/backup headers, and all firmware partitions (`xbl`, `abl`, `tz`, `hyp`, `rpm`, `pmic`, `persist`, `modem`, `recovery`) remain completely untouched.
3. **eMMC Driver Write-Fence**:
   - The driver addresses the **main user area only**.
   - It **never** switches active partitions (`PARTITION_CONFIG`).
   - It **never** writes `EXT_CSD`.
   - It **never** accesses `mmcblk0boot0`, `mmcblk0boot1`, or `RPMB`.
   - It **never** issues erase, trim, discard, or secure-erase commands.
   - All writes are strictly bounded inside the `userdata` LBA range, validated against the GPT at startup.
   - Boot arguments default to read-only (`rootrw=0`).
