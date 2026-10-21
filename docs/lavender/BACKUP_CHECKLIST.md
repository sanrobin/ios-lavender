# Partition Backup & Verification Checklist: Xiaomi Redmi Note 7 (`lavender`)

## 1. Overview

Before performing any kernel or boot testing on hardware, a complete verified backup of all critical, unique, and calibration partitions is mandatory. On Qualcomm Snapdragon 660 devices, several partitions store factory calibration, IMEI, baseband NVRAM, and cryptographic state that **cannot be downloaded or reconstructed from fastboot ROMs**.

---

## 2. Mandatory Partition Inventory

| Partition Name | Typical Size | Description & Criticality |
| :--- | :--- | :--- |
| **`persist`** | 32 MiB | Factory calibration, sensor calibration, DRM keys, Wi-Fi MAC. **IRREPLACEABLE**. |
| **`modemst1`** | 2 MiB | Primary Baseband NVRAM (IMEI, RF calibration). **IRREPLACEABLE**. |
| **`modemst2`** | 2 MiB | Secondary Baseband NVRAM. **IRREPLACEABLE**. |
| **`fsg`** | 2 MiB | Golden copy NVRAM filesystem. **IRREPLACEABLE**. |
| **`fsc`** | 128 KiB | Modem security cookie. **IRREPLACEABLE**. |
| **`boot`** | 64 MiB | Stock Android kernel, ramdisk, and boot headers. |
| **`dtbo`** | 8 MiB | Device Tree Blob Overlay. |
| **`vbmeta`** | 64 KiB | Verified Boot 2.0 metadata / AVB keys. |
| **`recovery`** | 64 MiB | Recovery image (TWRP / OrangeFox or stock). |
| **`splash`** | 16 MiB | Initial boot logo display image. |

---

## 3. Automated Backup & Verification Script (Windows PowerShell)

Connect the phone in **TWRP / OrangeFox Recovery** (or rooted Android with ADB root active). Run the following commands from PowerShell in your repository root:

```powershell
# 1. Create local backup folder
New-Item -ItemType Directory -Force -Path backup

# 2. Identify the partition block directory
$byName = (adb shell "if [ -d /dev/block/bootdevice/by-name ]; then echo '/dev/block/bootdevice/by-name'; else echo '/dev/block/by-name'; fi").Trim()
Write-Host "Partition path: $byName" -ForegroundColor Cyan

# 3. Pull and verify each partition with SHA-256
$partitions = @("persist", "modemst1", "modemst2", "fsg", "fsc", "boot", "dtbo", "vbmeta", "recovery", "splash")

foreach ($p in $partitions) {
    Write-Host "`nBacking up partition: $p ..." -ForegroundColor Yellow
    # Dump on device
    adb shell "dd if=$byName/$p of=/data/local/tmp/$p.img bs=4096"
    # Pull to host
    adb pull "/data/local/tmp/$p.img" "backup/$p.img"
    # Verify checksums
    $devOut = (adb shell "sha256sum /data/local/tmp/$p.img").Trim()
    $devHash = $devOut.Split()[0].ToLower()
    $hostHash = (Get-FileHash -Algorithm SHA256 "backup/$p.img").Hash.ToLower()

    if ($devHash -eq $hostHash) {
        Write-Host "  [VERIFIED] $p SHA256: $devHash" -ForegroundColor Green
    } else {
        Write-Host "  [ERROR] Checksum mismatch for $p!" -ForegroundColor Red
        Write-Host "    Device: $devHash" -ForegroundColor Red
        Write-Host "    Host:   $hostHash" -ForegroundColor Red
    }
    # Clean up device temp file
    adb shell "rm -f /data/local/tmp/$p.img"
}

# 4. Copy stock boot.img to repo root for header analysis
Copy-Item backup\boot.img boot.img
```

---

## 4. Hardware Extraction Commands (Windows PowerShell)

Extracting the live device tree, memory layout, and system properties without text-stream corruption:

```powershell
# Pull live device tree (safe binary transfer)
adb shell "cat /sys/firmware/fdt > /data/local/tmp/live.dtb"
adb pull /data/local/tmp/live.dtb live.dtb
adb shell "rm -f /data/local/tmp/live.dtb"

# Decompile DTB to human-readable DTS
dtc -I dtb -O dts -o live.dts live.dtb

# Pull text properties (ASCII encoding)
adb shell "cat /proc/iomem" | Out-File -Encoding ascii iomem.txt
adb shell "cat /proc/meminfo" | Out-File -Encoding ascii meminfo.txt
adb shell "cat /proc/partitions" | Out-File -Encoding ascii partitions.txt
adb shell "ls -l $byName" | Out-File -Encoding ascii partitions_by_name.txt
```

---

## 5. Non-Destructive Bootloader Verification

Verify that your bootloader accepts temporary RAM booting without flashing:

```powershell
# Reboot to bootloader
adb reboot bootloader

# Verify device response in fastboot
fastboot devices

# Boot your existing recovery image temporarily from RAM
fastboot boot recovery.img
```
*Expected Result*: The phone screen should display the TWRP/OrangeFox splash and enter recovery without modifying any internal partition.
