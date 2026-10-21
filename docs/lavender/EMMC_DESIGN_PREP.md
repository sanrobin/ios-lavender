# Storage Subsystem Analysis & eMMC Driver Design Preparation

## 1. Executive Summary

This technical analysis examines the existing storage stack in `ios-sweet` / `ios-topaz` (`bsd/dev/sweet_ufs.c`, `shim/ufs.c`, patch `0047`, and patch `0088`) and details how a new eMMC driver (`bsd/dev/sweet_emmc.c`) must integrate into the XNU 8796 BSD root mount path for the Xiaomi Redmi Note 7 (`lavender`, SDM660).

---

## 2. Analysis of the Existing UFS Implementation

### 2.1 The XNU Root Mount Sequence
1. **Boot Argument Parsing**:
   - `rdBootVar` is parsed in `iokit/bsddev/IOKitBSDInit.cpp`.
   - When `rdBootVar` matches the storage boot variable (e.g. `rd=ufsroot0`), XNU bypasses IOKit disk matching and calls `sweet_ufs_rootdev(root)`.
2. **BSD Layer Integration**:
   - `sweet_ufs.c` registers both block and character device switches:
     - `bdevsw_add(-1, &sweet_ufs_bdevsw)`
     - `cdevsw_add(-1, &sweet_ufs_cdevsw)`
   - Creates `/dev/ufsroot0` and `/dev/rufsroot0` in devfs (`makedev(bmajor, 0)`).
   - Sets `*root = su.bdev`, `*oflags = 0`, and jumps directly to `iofrootx` where VFS mounts the HFS+ volume.
3. **Partition Discovery & Geometry**:
   - `ufs_find_partition(want)`:
     - Reads LBA 1 (Primary GPT Header, verified with `"EFI PART"` magic).
     - Reads Partition Table entries from `entry_lba`.
     - Scans for partition matching name `want` (default `"userdata"`).
     - Records `su.first_block` and `su.nblocks`.
     - Reads backup GPT at `gpt_alt` and stores CRCs (`gpt_hcrc`, `gpt_ecrc`, `gpt_bhcrc`).
4. **Strategy & I/O Handling**:
   - `sweet_ufs_strategy(buf_t bp)` handles all buffer cache read/write transactions.
   - Calculates target LBA: `off = buf_blkno(bp) * su.secsize`.
   - Uses bounce buffer DMA: copies between user/kernel vaddr and physically contiguous DMA bounce buffer.
   - Calls `buf_biodone(bp)` upon completion.
5. **Persistent Console Ring (Patch 0047)**:
   - All `_cnputs` output appends to an in-memory 4 MiB ring.
   - When writable (`ufsrw=1`), a kernel thread wakes every ~1 second and flushes the ring to the last 1025 blocks (4 KiB) of the `userdata` partition.
   - This provides persistent log retention across panics and reboots without requiring serial UART.
6. **GPT Watchdog & Write-Fence (Patch 0088)**:
   - A dedicated kernel thread (`sweet_gpt_watch`) wakes every 10 seconds, re-reads primary and backup GPTs, and triggers a kernel panic if any block in the partition table has changed.

---

## 3. Architecture for the Lavender eMMC Driver (`sweet_emmc.c`)

### 3.1 Controller Interface & Register Mapping
- **Controller**: Qualcomm SDCC5 / SDHCI MSM at physical address `0x0c0c4000` (`sdhc_1`).
- **Device Tree Node**: Apple Device Tree `/sweet-emmc` (or `/arm-io/emmc`).
- **Standard SDHCI Registers (Offsets from `0x0c0c4000`)**:
  - `0x00`: SDMA System Address / Argument-2
  - `0x04`: Block Size (`0x0200` = 512 bytes) and Block Count
  - `0x08`: Argument-1
  - `0x0C`: Transfer Mode (Direction, Auto CMD12, Multi-block, DMA enable)
  - `0x0E`: Command Register (Command Index, Type, Data Present, Response Check)
  - `0x10 - 0x1C`: Response Registers (RESP0 - RESP3)
  - `0x20`: Buffer Data Port (for polled PIO fallback)
  - `0x24`: Present State (Command Inhibit, Data Inhibit, Buffer Read Ready, Card Inserted)
  - `0x28`: Host Control 1 (Data width: 1-bit, 4-bit, 8-bit)
  - `0x2C`: Clock Control
  - `0x30`: Software Reset (Reset All, Reset CMD, Reset DAT)
  - `0x34`: Normal Interrupt Status
  - `0x38`: Error Interrupt Status
  - `0x58`: ADMA System Address (64-bit descriptor table pointer)

### 3.2 eMMC Command Execution Strategy
To minimize complexity and risk:
1. **Inherit Bootloader Configuration**:
   - Xiaomi ABL boots from this controller. The PHY, core clocks, pads, and voltage rails (VDD/VDDQ) are already active.
   - Probe stage checks `Present State` and verify controller readiness without re-initializing PHY from scratch.
2. **Standard 512-byte Sector Mode**:
   - Issue CMD16 (`SET_BLOCKLEN`, `0x00000200`).
   - Single-block reads via CMD17 (`READ_SINGLE_BLOCK`).
   - Multi-block reads via CMD18 (`READ_MULTIPLE_BLOCK`) with Auto CMD12 or manual CMD12 stop.
3. **Boot-Arg Isolation**:
   - The driver will only attach when boot-arg `emmc=1` is passed, or when `rd=emmcroot0` is requested.
   - This keeps the UFS code path completely intact for `sweet` and `topaz`.

### 3.3 Strict Write-Fence & Device Safety Protections
In accordance with the reviewer's mandatory safety rules:
1. **User Area Only**:
   - The driver will strictly communicate with the main user data area (`mmcblk0`).
   - It will **NEVER** issue CMD6 (`SWITCH`) touching `EXT_CSD[179]` (`PARTITION_CONFIG`) to switch to boot partitions (`boot0`/`boot1`) or `RPMB`.
   - It will **NEVER** write to `EXT_CSD`.
2. **Forbidden Operations**:
   - Erase, Trim, Discard, and Secure-Erase commands (CMD35, CMD36, CMD38) are completely omitted from the driver implementation.
3. **Partition LBA Bounding**:
   - Reads LBA 1 (GPT Header) and locates `userdata`.
   - Records `su.first_block` and `su.nblocks`.
   - Every write transaction must satisfy:
     ```c
     if (!su.writable || lba < su.first_block || lba + count > su.first_block + su.nblocks) {
         panic("SWEET eMMC: write violation! Attempted write to LBA 0x%llx (count %u) outside userdata [0x%llx..0x%llx]",
               lba, count, su.first_block, su.first_block + su.nblocks);
     }
     ```
   - Writes are default OFF (`rootrw=0`).
4. **GPT Integrity Watchdog**:
   - Adapts patch `0088`: Polls LBA 1 and the backup GPT at the disk tail every 10 seconds to detect any corruption.
