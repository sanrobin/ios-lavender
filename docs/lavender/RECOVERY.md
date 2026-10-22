# Xiaomi Redmi Note 7 (`lavender`): Stock Recovery & Fastboot Runbook

> **Target Device**: Xiaomi Redmi Note 7 (`lavender`, SDM660, 4 GB RAM, 64/128 GB eMMC, single GPT A-only layout).  
> **Host Requirements**: PC with `fastboot` and `adb` installed.  
> **Entry**: Power + Volume Down until the FASTBOOT screen appears.

---

## 1. Primary Recovery Route: Official Fastboot ROM (MIUI 12.5.3.0)

If a boot test fails, the kernel loops, or partitions become corrupt, the primary recovery mechanism is flashing the official Xiaomi Global Fastboot ROM for lavender:
- **Archive**: `lavender_global_images_V12.5.3.0.QFGMIXM_20210517.0000.00_10.0_global_...tgz`
- **Android Version**: Android 10 (MIUI 12.5.3.0 Global)

### 1.1 Script Selection & Rules

| Script | Purpose | When to Use | Effect on iOS Installation |
|---|---|---|---|
| **`flash_all_except_storage.bat`** (Windows)<br>`flash_all_except_storage.sh` (Linux) | Flashes all firmware and system partitions (`boot`, `system`, `vendor`, `dtbo`, `vbmeta`, `modem`, `xbl`, `abl`, `tz`). **Preserves `userdata`**. | **Standard Unbrick**: Use when testing boot images and recovering system state without re-flashing iOS root. | **Keeps `userdata` intact**. iOS root is preserved. |
| **`flash_all.bat`** (Windows)<br>`flash_all.sh` (Linux) | Flashes everything and formats `userdata`. | **Full Factory Restore**: Use when partition tables or userdata filesystems are corrupted. | **Wipes `userdata`**. Destroys the iOS root image. |
| **`flash_all_lock.bat`** | **CRITICAL: NEVER RUN THIS SCRIPT.** | **NEVER USE.** | **RELOCKS THE BOOTLOADER.** If unbootable code is flashed or partitions modified, relocking will hard-brick the device requiring authorized EDL. |

> [!CAUTION]
> **ANTI-ROLLBACK (ARB) WARNING**:
> Xiaomi Redmi Note 7 has Anti-Rollback index **ARB 4** active on MIUI 10+.
> **NEVER flash an MIUI version older than V12.5.3.0.** Flashing an older bootloader (`xbl`/`abl`/`tz`) triggers Qualcomm Anti-Rollback fuse verification failure and permanently hard-bricks the device.

---

## 2. Fastboot Unbrick Procedure (Step-by-Step)

### Step 1: Boot into Fastboot Mode
1. Disconnect the USB cable and turn off the device (hold Power for 10 seconds if looping).
2. Hold **Volume Down + Power** simultaneously until the orange `FASTBOOT` rabbit logo appears.
3. Connect the USB cable to the PC.
4. Verify communication from PowerShell/terminal:
   ```cmd
   fastboot devices
   ```
   *Expected output: `<device-serial>    fastboot`*

### Step 2: Validate Bootloader Status & Partitions
Run diagnostic commands to ensure bootloader is unlocked and partitions exist:
```cmd
fastboot getvar unlocked
fastboot getvar product
fastboot getvar anti
```
- `unlocked`: Must return `yes`.
- `product`: Must return `lavender`.
- `anti`: Must return `4`.

### Step 3: Execute Restoration
1. Extract the Fastboot ROM archive into a clean directory (e.g., `C:\lavender_stock\`).
2. Open terminal in the extracted directory.
3. To recover without wiping userdata:
   ```cmd
   .\flash_all_except_storage.bat
   ```
4. To perform a full factory wipe and restore:
   ```cmd
   .\flash_all.bat
   ```
5. Wait for the flashing process to complete. The phone will automatically reboot into stock MIUI.

---

## 3. Fastboot Restoration from Local Backups (`backup/`)

If specific partitions need individual restoration from the verified backups created in Phase 0:

```cmd
:: Restore bootloader and firmware partitions
fastboot flash boot backup\boot.img
fastboot flash recovery backup\recovery.img
fastboot flash dtbo backup\dtbo.img
fastboot flash vbmeta backup\vbmeta.img
fastboot flash modem backup\modem.img
fastboot flash persist backup\persist.img

:: Reboot back to bootloader to verify
fastboot reboot bootloader
```

---

## 4. Temporary RAM Booting (Safe Test Mode)

To test any custom kernel or recovery image without modifying flash memory:
```cmd
:: Temporary boot of recovery
fastboot boot <path_to_recovery.img>

:: Temporary boot of Stage 0 / shim image
fastboot boot <path_to_shim_boot.img>
```
*Note: A RAM boot leaves the installed NAND flash completely untouched. Power cycling returns the device to its previous state.*

---

## 5. Emergency Recovery (EDL 9008)

If the screen stays completely black, the bootloader is erased, and Fastboot cannot be entered, refer to [`docs/lavender/RECOVERY_EDL.md`](file:///c:/Users/Phoenix/Documents/ios-lavender/docs/lavender/RECOVERY_EDL.md).
