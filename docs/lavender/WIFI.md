# lavender Wi-Fi port (local branch `lavender-wifi`, not pushed, untested)

Status 2026-12-17: written without the phone. Nothing here has run yet.
The owner asked that no Wi-Fi code be pushed yet, so it stays on the local
branch `lavender-wifi` (no upstream) until the owner says otherwise.

## What it is

`xnu/patches/0176-lavender-modem-mba-wifi.patch` adapts the topaz modem and
Wi-Fi driver (`iokit/Kernel/arm/TopazModem.cpp`, patches 0113-0130) to
lavender. It also adds a read-only eMMC partition reader to
`bsd/dev/sweet_sdhc.c`. Like topaz, the WCN3990 Wi-Fi firmware runs on the
modem DSP, so the modem has to boot first.

It is off unless the boot-arg `modem=1` is given; `wifi=1` also starts the
radio. Without those boot-args the patch only adds code that never runs.

## Changes from topaz

| Item | topaz (SM6225) | lavender (SDM660) | Source |
| --- | --- | --- | --- |
| modem start | TrustZone PAS (pas-id 4) | MBA self-auth (`qcom,pil-self-auth`, q6v55 v62-1-5) | lavender.dts `qcom,mss@4080000` |
| firmware | UFS `modem_a`, table from NON-HLOS.bin | eMMC `modem` (FAT16), `lavender_emmc_read_part` | `tools/fatmap.py` |
| tftp tree | 657 files | 484 files (`fatmap.py --tftp`) | modem partition |
| SMEM | 0x46000000 | 0x86000000 + 2 MB | `qcom,smem` |
| SMEM hwlock | tcsr-mutex 0x340000 | sfpb 0x1f40000 (8 locks, stride 0x1000) | `qcom,ipc-spinlock@1f40000` |
| APCS IPC | 0x0F111008 | 0x17911008 | smp2p / glink nodes |
| SMP2P bit | 14 | 14 (0x4000) | `qcom,smp2p-modem` |
| GLINK bit | 12 | 15 (0x8000) | `glink-smem-native-xprt-modem` |
| rmtfs buffer | 3 MB from the pool | the DT region 0x85e00000 + 2 MB | `rmtfs_sharedmem` |
| WLAN MSA | 0x51900000 | 0x85700000 + 1 MB | `wlan_msa_mem` |
| SMMU | apps 0x0C600000, SID 0x1A0 | anoc2 0x016C0000, SID 0x1A00/0x1A01 | `arm,smmu-anoc2`, icnss `iommus` |
| WLAN CE | 0x0C800000 | 0x18800000 | `qcom,icnss@18800000` |
| pool (16 MB) | 0xE0000000 | 0x96000000 (unreserved, below XNU's 0xa4000000) | reserved-memory |

## MBA boot sequence

This is a port of Linux `pil-msa.c` and `pil-q6v5.c` (LineageOS
`android_kernel_xiaomi_sdm660`, lineage-20):

1. Copy `mba.mbn` to `pil_mba_region` 0x94800000. Copy the whole `modem.mdt`
   (headers and hash) to +1 MB.
2. hyp-assign the 2 MB region from HLOS to MSS_MSA (VMID 15).
3. Turn on the GCC branches: MSS_CFG_AHB 0x8a000, BIMC_MSS_Q6_AXI 0x4401c,
   BOOT_ROM_AHB (vote 0x52004 bit 10), GPLL0_OUT_MSSCC (0x5200c bit 2),
   MSS_SNOC_AXI 0x8a03c and MSS_MNOC_BIMC_AXI 0x8a004.
4. Pulse the restart register (GCC 0x179000) for 200 us each way. Save and
   restore QDSP6SS_DBG_CFG around it.
5. Write the MBA address to RMB_MBA_IMAGE and zero CODE_START/LENGTH.
6. Power up the Q6 (v62): reset bits, XO CBCR, BHS on with status at 0xC4,
   LDO bypass, clamps, the memories one at a time, out of reset, GFMUX.
7. Wait for PBL status 1, then MBA status 1 or 2 (3 s each).
8. Metadata: META_DATA = pa, COMMAND = 1. Wait for status 3 (10 s).
9. Assign the carveout 0x8ac00000..0x92200000 (from modem.mdt) to HLOS+MSA.
10. Load each segment, b00-b29. After each one, update CODE_START/COMMAND=2
    (first segment only) and CODE_LENGTH += memsz. Check that status >= 0.
11. Reclaim the carveout to MSA only. Wait for status 4, AUTH_COMPLETE (10 s).
12. From here on it is the topaz flow: SMP2P READY, GLINK, QRTR, the host
    services (pd-mapper, tftp, rmtfs), WLFW, then CE/HTC/WMI.

If a step fails, the driver halts the AXI ports (0x1f63000, 0x1f64000,
0x1f65000), holds the MSS in reset, logs the RMB registers and gives the
carveout back to HLOS.

modem.mdt layout, checked offline against this phone's partition: 30 phdrs.
Phdr 0 is the ELF header and phdr 1 the hash. Segments 2-29 are loadable and
relocatable, and they span 0x8ac00000-0x92200000 (0x7600000), inside
`modem_fw_region` (0x7e00000). b15, b19 and b29 have no file data (bss).

## Risks and open questions

1. **The SMMU is untouched so far.** The anoc2 SMMU has `qcom,skip-init` and
   needs the RPM `smmu_aggr2_noc_clk`. If that clock is off, reading its
   registers could hang the bus. `wifi=0` skips the SMMU step; `modem=1`
   with `wifi=0` is the safe first test.
2. **No proxy votes are made.** vdd_cx/vdd_mx (RPM level 0x180), XO and QDSS
   are assumed on from ABL.
3. **The MBA region is mapped write-combined before it is assigned.** The
   mapping is released before the assign, and nothing touches it afterwards.
4. **The sfpb stride is a guess.** 0x1000 is 0x8000 divided by 8 locks, the
   way msm remote_spinlock computes it, but this was not checked on the
   device.
5. **The pool at 0x96000000 holds whatever ABL left there.** Linux uses that
   range as ordinary RAM, and XNU does not map it.
6. **SMEM items** (SMP2P 428/435, GLINK 478-480) are the generic msm values.
   They match the lavender DT, which has no per-item overrides.
7. **eMMC reads share the SD driver's lock and DMA logic.** They wait until
   the SD root is up (EAGAIN). Only CMD7/8/12/13/17/18 are allowed on the
   eMMC, as before.

## Test plan (needs the owner present)

1. Build with 0176. First boot `modem=1` (no `wifi`). Watch the live log
   (UDP 5140) for `TopazModem:` lines. Expected: SWEET EMMC partitions,
   clocks, `mba: running`, `metadata authenticated`, `modem authenticated`,
   then SMP2P/GLINK/QRTR, the tftp and rmtfs requests, and WLFW.
2. If that works: `modem=1 wifi=1`. Watch for the SMMU line, then WLFW
   MSA/BDF/cal, FW_READY, CE, WMI READY and the scan.
3. Watchdog: `silverwdt` (30 s) reboots to recovery if XNU hangs.

## Host tools

- `tools/fatmap.py IMAGE image --match REGEX --c` prints the `fw_files[]`
  rows.
- `tools/fatmap.py IMAGE --tftp` prints the `fw_ext[]` / `fw_all[]` tables.
- The input is a read-only copy of the modem partition
  (`shim/out/fw/modem.img`, git-ignored; do not commit firmware).
