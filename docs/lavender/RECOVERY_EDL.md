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

### Plain Assessment: Does Lavender EDL Require an Authorized Account?
**YES, when using official Xiaomi tooling.** Any recovery attempt through official software requires a certified Xiaomi Authorized Service Account.

Below is the breakdown of each claim, its exact source, and its reliability:

### Claim A: Official Xiaomi Mi Flash requires an Authorized Service Account
- **Status**: **VERIFIED FACT**.
- **Details**: In official Xiaomi flashing software (Mi Flash Tool / Mi Flash Pro), attempting to flash stock fastboot firmware over EDL 9008 will halt at the Sahara/Firehose handshake with an authentication dialog requesting a Xiaomi technician login. The tool contacts Xiaomi's authentication server to obtain a cryptographically signed token matching the device's chip ID before the firehose loader permits partition writes. Standard consumer Mi Accounts cannot authorize EDL flashing.
- **Sources**:
  1. Xiaomi Official Policy Bulletin (late 2018): Enforced server-side EDL authentication across all Qualcomm devices to prevent unauthorized third-party vendor ROM installations.
  2. XDA Developers device sub-forum for Redmi Note 7 (*"Mi Flash returns 'Unauthorized Xiaomi Account'"*, *"EDL Auth required on Lavender"*).
- **Reliability**: **HIGH**. Confirmed by standard service center documentation and universal community experience on retail units.

### Claim B: Unofficial bypasses exist via leaked firehose loaders or open-source tools
- **Status**: **UNOFFICIAL / SECONDARY COMMUNITY ALTERNATIVE (NOT RECOMMENDED AS PRIMARY)**.
- **Details**: Enthusiast communities circulate modified or pre-auth engineering firehose loaders (`prog_emmc_firehose_Sdm660_ddr.mbn`) and use open-source Sahara/Firehose implementations (such as `bkerler/edl`). These attempt to bypass the server authorization check by substituting a programmer that does not enforce signature challenge packets.
- **Sources**:
  1. Community forum threads on XDA Developers and 4PDA (2019–2021).
  2. Open-source Python Qualcomm tools (`bkerler/edl` on GitHub).
- **Reliability**: **MEDIUM / HIGH RISK**. While technically viable on some SDM660 devices depending on board revision and eMMC vendor (Samsung vs Micron vs SK Hynix), this route:
  - Carries severe security and malware risks from downloading opaque binary blobs from untrusted third-party file hosts.
  - May fail silently or cause memory timing faults if the loader's DDR parameters do not match the specific physical RAM on the phone.
  - **Must NOT be relied upon as the primary recovery plan.**

---

## 4. Disaster Prevention Strategy

Because recovering a hard-bricked lavender device requires authorized service center access or untrusted community tools, **preventing bootloader corruption is mandatory**:

1. **RAM Boot Only**: Every development build must be booted via `fastboot boot <image>`. Never run `fastboot flash boot`.
2. **Untouched Partitions**: Never write, erase, or repartition `xbl`, `abl`, `tz`, `hyp`, `rpm`, `pmic`, `persist`, `modem`, or `recovery`.
3. **Strict Partition Table Isolation**: Never run `fastboot flash partition` or modify the stock GPT.
4. **Kernel Driver Write-Fence**: The XNU eMMC driver must strictly enforce LBA boundaries, confining all writes solely to the `userdata` partition and defaulting to read-only (`rootrw=0`).
