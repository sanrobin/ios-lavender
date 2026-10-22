# Partition Backup & Verification Checklist: Xiaomi Redmi Note 7 (`lavender`)

## 1. Overview & Safety Strategy

Before performing any kernel or boot testing on hardware, a complete verified backup of all critical, unique, and calibration partitions is mandatory. On Qualcomm Snapdragon 660 devices, several partitions store factory calibration, IMEI, baseband NVRAM, and cryptographic state that **cannot be downloaded or reconstructed from fastboot ROMs**.

> [!WARNING]
> **Userdata Partition Notice**: The `userdata` partition is **NOT** backed up by this runbook. When the iOS root filesystem image is eventually flashed, all contents of `userdata` will be **completely wiped**. Ensure any personal files on Android are independently backed up.

> [!IMPORTANT]
> **Privacy & Git Protection**: eMMC CID, CSD, serial numbers, IMEI, Wi-Fi/BT MAC addresses, and raw partition dumps must **NEVER** be committed to git or included in any push. These are explicitly excluded in [.gitignore](file:///c:/Users/Phoenix/Documents/ios-lavender/.gitignore).

---

## 2. Mandatory Partition Inventory

| Partition Name / Target | Block Path / Source | Typical Size | Description & Criticality |
| :--- | :--- | :--- | :--- |
| **`gpt_primary.bin`** | `/dev/block/mmcblk0` (LBA 0..33) | 17 KiB (34 sectors) | Primary GPT header and partition array table. |
| **`gpt_backup.bin`** | `/dev/block/mmcblk0` (Last 33 LBAs) | 16.5 KiB (33 sectors)| Secondary / Backup GPT header and partition array. |
| **`persist`** | `by-name/persist` | 32 MiB | Factory sensor calibration, DRM keys, Wi-Fi/BT MAC. **IRREPLACEABLE**. |
| **`modemst1`** | `by-name/modemst1` | 2 MiB | Primary Baseband NVRAM (IMEI, RF calibration). **IRREPLACEABLE**. |
| **`modemst2`** | `by-name/modemst2` | 2 MiB | Secondary Baseband NVRAM. **IRREPLACEABLE**. |
| **`fsg`** | `by-name/fsg` | 2 MiB | Golden copy NVRAM filesystem. **IRREPLACEABLE**. |
| **`fsc`** | `by-name/fsc` | 128 KiB | Modem security cookie. **IRREPLACEABLE**. |
| **`boot`** | `by-name/boot` | 64 MiB | Current Android kernel, ramdisk, and boot headers. |
| **`dtbo`** | `by-name/dtbo` | 8 MiB | Device Tree Blob Overlay. |
| **`vbmeta`** | `by-name/vbmeta` | 64 KiB | Verified Boot 2.0 metadata / AVB keys. |
| **`recovery`** | `by-name/recovery` | 64 MiB | Recovery image (TWRP / OrangeFox or stock). |
| **`splash`** | `by-name/splash` | 16 MiB | Initial boot logo display image. |
| **`mmcblk0boot0`** *(Optional)* | `/dev/block/mmcblk0boot0` | 4 MiB | eMMC Hardware Boot Partition 0. **READ-ONLY DUMP; NEVER WRITE**. |
| **`mmcblk0boot1`** *(Optional)* | `/dev/block/mmcblk0boot1` | 4 MiB | eMMC Hardware Boot Partition 1. **READ-ONLY DUMP; NEVER WRITE**. |

---

## 3. Automated Backup & Verification Script (Windows PowerShell)

Connect the phone in **TWRP / OrangeFox Recovery** (or rooted Android with ADB root active). Run the following commands from PowerShell in your repository root:

```powershell
# 0. Confirm root access on device
Write-Host "Verifying device connection and root privileges..." -ForegroundColor Cyan
$idOut = (adb shell id).Trim()
Write-Host "Shell identity: $idOut" -ForegroundColor Gray

$useSu = $false
if ($idOut -match "uid=0\(root\)") {
    Write-Host "  [OK] Device shell is native root (uid=0)." -ForegroundColor Green
    $useSu = $false
} else {
    Write-Host "  [!] Shell is not uid=0. Testing su binary..." -ForegroundColor Yellow
    $suIdOut = (adb shell "su -c id").Trim()
    if ($suIdOut -match "uid=0\(root\)") {
        Write-Host "  [OK] Root access verified via 'su -c'." -ForegroundColor Green
        $useSu = $true
    } else {
        Write-Host "  [FATAL] Cannot obtain root access on device!" -ForegroundColor Red
        Write-Host "  Raw partition backups and dd operations require root privileges." -ForegroundColor Red
        Write-Host "  Please boot into recovery (TWRP/OrangeFox) or enable Rooted Debugging." -ForegroundColor Red
        exit 1
    }
}

# Helper function to execute device shell commands with su -c wrapping when needed
function Invoke-DeviceShell {
    param([string]$Command)
    if ($useSu) {
        $escaped = $Command.Replace('"', '\"')
        adb shell "su -c `"$escaped`""
    } else {
        adb shell $Command
    }
}

# 1. Create local backup directory
New-Item -ItemType Directory -Force -Path backup

# 2. Select writable temporary staging directory on device
# Fallback: if /data/local/tmp is not writable (e.g. encrypted /data in recovery), use /tmp
$checkTmpCmd = "if [ -w /data/local/tmp ]; then echo '/data/local/tmp'; else echo '/tmp'; fi"
$deviceTmp = (Invoke-DeviceShell -Command $checkTmpCmd).Trim()
Write-Host "Device staging directory: $deviceTmp" -ForegroundColor Cyan

# 3. Identify the partition block directory
$checkByNameCmd = "if [ -d /dev/block/bootdevice/by-name ]; then echo '/dev/block/bootdevice/by-name'; else echo '/dev/block/by-name'; fi"
$byName = (Invoke-DeviceShell -Command $checkByNameCmd).Trim()
Write-Host "Partition by-name path:   $byName" -ForegroundColor Cyan

# 4. Dump Primary and Backup GPT Tables
Write-Host "`nBacking up Primary GPT (LBA 0..33)..." -ForegroundColor Yellow
Invoke-DeviceShell -Command "dd if=/dev/block/mmcblk0 of=$deviceTmp/gpt_primary.bin bs=512 count=34"
adb pull "$deviceTmp/gpt_primary.bin" "backup/gpt_primary.bin"
$devHashGPT1 = (Invoke-DeviceShell -Command "sha256sum $deviceTmp/gpt_primary.bin").Trim().Split()[0].ToLower()
$hostHashGPT1 = (Get-FileHash -Algorithm SHA256 "backup/gpt_primary.bin").Hash.ToLower()
if ($devHashGPT1 -eq $hostHashGPT1) {
    Write-Host "  [VERIFIED] Primary GPT SHA256: $hostHashGPT1" -ForegroundColor Green
} else {
    Write-Host "  [ERROR] Primary GPT SHA256 mismatch!" -ForegroundColor Red
}
Invoke-DeviceShell -Command "rm -f $deviceTmp/gpt_primary.bin"

Write-Host "`nBacking up Secondary/Backup GPT..." -ForegroundColor Yellow
$cmd = "size=`$(cat /sys/block/mmcblk0/size); dd if=/dev/block/mmcblk0 of=$deviceTmp/gpt_backup.bin bs=512 skip=`$((size-33)) count=33"
Invoke-DeviceShell -Command $cmd
adb pull "$deviceTmp/gpt_backup.bin" "backup/gpt_backup.bin"
$devHashGPT2 = (Invoke-DeviceShell -Command "sha256sum $deviceTmp/gpt_backup.bin").Trim().Split()[0].ToLower()
$hostHashGPT2 = (Get-FileHash -Algorithm SHA256 "backup/gpt_backup.bin").Hash.ToLower()
if ($devHashGPT2 -eq $hostHashGPT2) {
    Write-Host "  [VERIFIED] Backup GPT SHA256: $hostHashGPT2" -ForegroundColor Green
} else {
    Write-Host "  [ERROR] Backup GPT SHA256 mismatch!" -ForegroundColor Red
}
Invoke-DeviceShell -Command "rm -f $deviceTmp/gpt_backup.bin"

# 4b. GPT Sanity Checks (Header magic 'EFI PART')
function Test-GptSignature {
    param([string]$FilePath, [int]$Offset, [string]$Label)
    if (-not (Test-Path $FilePath)) {
        Write-Host "  [FAILURE] $Label file not found: $FilePath" -ForegroundColor Red
        return $false
    }
    $bytes = [System.IO.File]::ReadAllBytes((Resolve-Path $FilePath))
    if ($bytes.Length -lt ($Offset + 8)) {
        Write-Host "  [FAILURE] $Label file is truncated ($($bytes.Length) bytes)!" -ForegroundColor Red
        return $false
    }
    $magic = [System.Text.Encoding]::ASCII.GetString($bytes, $Offset, 8)
    if ($magic -eq "EFI PART") {
        Write-Host "  [VERIFIED] $Label signature 'EFI PART' confirmed at byte offset $Offset." -ForegroundColor Green
        return $true
    } else {
        Write-Host "  [ERROR] $Label signature mismatch at byte offset $Offset! Found: '$magic', expected 'EFI PART'" -ForegroundColor Red
        return $false
    }
}

Test-GptSignature -FilePath "backup/gpt_primary.bin" -Offset 512 -Label "Primary GPT"
Test-GptSignature -FilePath "backup/gpt_backup.bin" -Offset 16384 -Label "Backup GPT"

# 5. Backup standard partitions with SHA-256 validation
$partitions = @("persist", "modemst1", "modemst2", "fsg", "fsc", "boot", "dtbo", "vbmeta", "recovery", "splash")

foreach ($p in $partitions) {
    Write-Host "`nBacking up partition: $p ..." -ForegroundColor Yellow
    Invoke-DeviceShell -Command "dd if=$byName/$p of=$deviceTmp/$p.img bs=4096"
    adb pull "$deviceTmp/$p.img" "backup/$p.img"

    $devOut = (Invoke-DeviceShell -Command "sha256sum $deviceTmp/$p.img").Trim()
    $devHash = $devOut.Split()[0].ToLower()
    $hostHash = (Get-FileHash -Algorithm SHA256 "backup/$p.img").Hash.ToLower()

    $item = Get-Item "backup/$p.img"
    if ($item.Length -eq 0) {
        Write-Host "  [FAILURE] Zero-byte backup file for $p!" -ForegroundColor Red
    } elseif ($devHash -eq $hostHash) {
        Write-Host "  [VERIFIED] $p ($($item.Length) bytes) SHA256: $hostHash" -ForegroundColor Green
    } else {
        Write-Host "  [ERROR] Checksum mismatch for $p!" -ForegroundColor Red
        Write-Host "    Device: $devHash" -ForegroundColor Red
        Write-Host "    Host:   $hostHash" -ForegroundColor Red
    }
    Invoke-DeviceShell -Command "rm -f $deviceTmp/$p.img"
}

# 6. Optional eMMC hardware boot partitions (READ-ONLY DUMPS; NEVER WRITE)
$bootParts = @("mmcblk0boot0", "mmcblk0boot1")
foreach ($bp in $bootParts) {
    $exists = (Invoke-DeviceShell -Command "if [ -b /dev/block/$bp ]; then echo 'yes'; else echo 'no'; fi").Trim()
    if ($exists -eq "yes") {
        Write-Host "`nBacking up READ-ONLY hardware boot partition: $bp ..." -ForegroundColor Yellow
        Invoke-DeviceShell -Command "dd if=/dev/block/$bp of=$deviceTmp/$bp.bin bs=4096"
        adb pull "$deviceTmp/$bp.bin" "backup/$bp.bin"
        $devHashBP = (Invoke-DeviceShell -Command "sha256sum $deviceTmp/$bp.bin").Trim().Split()[0].ToLower()
        $hostHashBP = (Get-FileHash -Algorithm SHA256 "backup/$bp.bin").Hash.ToLower()
        if ($devHashBP -eq $hostHashBP) {
            Write-Host "  [VERIFIED] $bp SHA256: $hostHashBP" -ForegroundColor Green
        } else {
            Write-Host "  [ERROR] Checksum mismatch for $bp!" -ForegroundColor Red
        }
        Invoke-DeviceShell -Command "rm -f $deviceTmp/$bp.bin"
    }
}
```

---

## 4. Hardware Extraction Commands (Windows PowerShell)

Extract hardware details, memory map, controller paths, and device tree:

```powershell
# 1. Controller path listing (verifies eMMC controller base address)
Invoke-DeviceShell -Command "ls -l /dev/block/bootdevice" | Out-File -Encoding ascii bootdevice.txt

# 2. Memory and partition layout
Invoke-DeviceShell -Command "cat /proc/iomem" | Out-File -Encoding ascii iomem.txt
Invoke-DeviceShell -Command "cat /proc/meminfo" | Out-File -Encoding ascii meminfo.txt
Invoke-DeviceShell -Command "cat /proc/partitions" | Out-File -Encoding ascii partitions.txt
Invoke-DeviceShell -Command "ls -l $byName" | Out-File -Encoding ascii partitions_by_name.txt

# 3. Optional eMMC EXT_CSD dump (skip if debugfs fails)
Invoke-DeviceShell -Command "mount -t debugfs none /sys/kernel/debug 2>/dev/null; cat /sys/kernel/debug/mmc0/mmc0:0001/ext_csd" | Out-File -Encoding ascii ext_csd.txt

# 4. Pull live device tree blob (safe binary transfer)
Invoke-DeviceShell -Command "cat /sys/firmware/fdt > $deviceTmp/live.dtb"
adb pull "$deviceTmp/live.dtb" live.dtb
Invoke-DeviceShell -Command "rm -f $deviceTmp/live.dtb"

# 5. Decompile DTB to human-readable DTS using WSL (dtc is not native on Windows)
wsl dtc -I dtb -O dts -o live.dts live.dtb
```

---

## 5. Pass / Fail Verification Criteria

Before proceeding, every item below must pass:
1. **Root Confirmation**: `adb shell id` must verify `uid=0(root)` directly or via `su -c`.
2. **[VERIFIED] Status**: Every partition backup and GPT dump must display `[VERIFIED]` indicating that device-side and host-side SHA-256 hashes match identically.
3. **Size Validation**: Check each pulled file size against the block count in `partitions.txt`. A **zero-byte file is an automatic failure**.
4. **Primary/Backup GPT Structure & Magic**:
   - `gpt_primary.bin` must be exactly 17,408 bytes (34 sectors x 512 bytes) and contain the ASCII string `"EFI PART"` at byte offset 512 (LBA 1).
   - `gpt_backup.bin` must be exactly 16,896 bytes (33 sectors x 512 bytes) and contain the ASCII string `"EFI PART"` at byte offset 16,384 (Sector 32 / LBA -1).

---

## 6. Harmless Bootloader Verification Test

This test verifies that your device bootloader accepts temporary RAM booting (`fastboot boot`) without attempting to flash or modify on-disk storage. It uses `backup\boot.img` (your currently installed, known-good boot image):

```powershell
# 1. Reboot to bootloader
adb reboot bootloader

# 2. Confirm device is recognized in fastboot
fastboot devices

# 3. Boot current installed boot image temporarily from RAM
fastboot boot backup\boot.img
```

### Pass Criteria
- The phone screen turns on, proceeds past the bootloader logo, and boots into its normal operating system.
- A subsequent manual power cycle (reboot) returns the phone to the exact same operating state.

### Fail Criteria & Stop Condition
- If `fastboot boot backup\boot.img` stalls, displays an error (e.g. `FAILED (remote: unknown command)` or signature failure), or refuses to boot from RAM, **STOP immediately and report back**. The entire RAM-boot-only development premise depends on this path working.

> [!NOTE]
> **Stock vs Custom OS Note**: If your phone is currently running a custom ROM (e.g. LineageOS, PixelExperience), `backup\boot.img` contains that custom kernel/ramdisk. The official stock MIUI `boot.img` for header analysis comes from the downloaded stock ROM archive (`images/boot.img` inside `lavender_global_images_*.tgz`). Please provide the header information for **both** versions so we can inspect Android boot image header version (v0/v1/v2), kernel page sizes, and cmdline offsets.

