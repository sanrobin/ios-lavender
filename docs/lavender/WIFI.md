# lavender Wi-Fi port (local branch `lavender-wifi`, not pushed, untested)

Status 2026-12-17: written without the phone. Nothing here has run yet.
The owner asked that no Wi-Fi code be pushed yet, so it stays on the local
branch `lavender-wifi` (no upstream) until the owner says otherwise.

## What it is

`xnu/patches/0199-lavender-modem-mba-wifi.patch` adapts the topaz modem and
Wi-Fi driver (`iokit/Kernel/arm/TopazModem.cpp`, patches 0113-0130) to
lavender. It also adds a read-only eMMC partition reader to
`bsd/dev/sweet_sdhc.c`. Like topaz, the WCN3990 Wi-Fi firmware runs on the
modem DSP, so the modem has to boot first.

0199 (renumbered from 0176/0199: those numbers are the ADSP patches on `lavender`; kept high to stay out of their way).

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

## Boot 77 (2026-12-17, first test, `modem=1`)

- SWEET EMMC: read-only, 66 partitions; SMEM version 12; apps<->modem partition found.
- Then a kernel panic, "Unhandled implementation specific error" (SError): the
  "mba: before" log read QDSP6SS/RMB registers before the MSS clocks were on.
- Fix (0199 update): no q6/rmb/halt-port access until `mss_clocks_on()` succeeds;
  RPM proxy votes first, like Linux pil-q6v5-mss (xo clk0 0; vdd_cx rwcx 0 and
  vdd_mx rwmx 0 at level 384), through `lavender_rpm_req()` (0198, sweet_usb.c).

## Boot 78 (2026-12-17): the modem boots

- RPM proxy votes acked (xo, vdd_cx rwcx, vdd_mx rwmx level 384); MSS clocks on.
- MBA running (PBL 1, MBA 2), metadata authenticated, 28 segments loaded, **modem
  authenticated and running**; SMP2P 435 up, slave-kernel READY | HANDOVER at 43 ms.
- GLINK: the modem made the descriptor (478) but its FIFO (480) was never found:
  rx 0 msgs, IPCRTR never opened, no QRTR, no tftp/rmtfs/pd-mapper requests.
- t=34.3 s: slave-kernel FATAL; crash reason item empty. Likely the modem gave up
  without its host services (rmtfs/EFS).
- Fix in test: smem_get() also searches the cached item list (Linux
  qcom_smem_get_private); SMEM item dumps at 3 s (if no FIFO) and at FATAL.

## Boot 79 (2026-12-17): GLINK, QRTR and rmtfs up

- The modem FIFO is item 480 in the **cached** list (c480:16384); partition 0/1
  cacheline 32. GLINK VERSION 1 (modem features 7, ack 1), IPCRTR + glink_ssr opened
  by the modem at 35 ms, QRTR HELLO from node 0; modem services servreg-notif
  42:b401 and ssctl 2b:1202; pd-mapper answered ("tms/pddump_disabled"); rmtfs opened
  modemst1/modemst2/fsg/fsc (fsg_oem_1/2 absent, as expected).
- rmtfs ALLOC_BUFF: hyp_assign of 0x85e00000+2 MB to {HLOS, MSA, NAV} through the
  topaz scm_assign() failed (ret -2, res 0xc); FATAL 15 ms later.
- Fix in test: {HLOS, MSS_MSA} RW (msm_sharedmem without qcom,vm-nav-path) through
  scm_assign_from(), the helper that worked for the MBA and carveout.
- Still to check: the WLAN MSA assign (wifi=1) also uses the topaz scm_assign().

## Boot 80 (2026-12-17): modem fully up, WLFW answers

- rmtfs buffer to {HLOS, MSS_MSA} via scm_assign_from: ret 0. The modem then ran
  for 12 s: 42 QRTR services (nas, uim, wds, wda, ipa, ...), GLINK channels
  apr_voice_svc, apr_apps2, DS, DATA1-4, DATA11, LOOPBACK_CTL_MPSS; pd-mapper
  answered tms/pdr_enabled, avs/audio, kernel/elf_loader; tftp served
  wlanmdsp.mbn (3859712 B) and the mcfg files; rmtfs 3 reads, 1 write.
- **WLFW (QMI 0x45) up at 813 ms**: ind_register ok, host_cap rejected (err 1, not
  fatal), msa_info: 2 regions (0x85700000+0x4000 secure, 0x85704000+0xfc000), both
  assigned (ret 0), msa_ready ok, cap ok: **chip_id 140 (WCN3990), family 4002,
  board_id ff, fw 1015032b (2021-06-10), WLAN.HL.1.0.1.c2-00811**. Then
  "waiting MSA_READY ind" (wifi=0 stops here, as planned).
- t=12.0 s: FATAL, crash reason "dog_hb.c:266: Task starvation: diag, ping: 4":
  the modem's diag task stops pinging the modem watchdog. No DIAG channel was
  opened over the smem GLINK edge, so diag probably talks to the apps over the
  mpss smd_trans edge (Android lists mpss_smd_trans) or waits for the apps diag.
- Next: find what Android's apps side does for modem diag (glink debugfs
  mpss_smd_trans / mpss_smem channel lists on Android), then serve or stub it.

## Android diag capture (2026-12-17, SELinux enforcing, ipc_logging/diag)

- Android's diag talks to the modem over QRTR sockets, not GLINK channels:
  at 4.7 s it opens servers DIAG_SVC_ID 0x1001, instances MODEM 0 (CNTL), 2 (DATA),
  4 (DCI) (+64.. LPASS, 128.. WCNSS, 256.. CDSP, 320.. DIAG). At 11.3 s the modem
  registers its MODEM_CMD (node 0 port 0x30) and MODEM_DCI_CMD (port 0x33) servers,
  connects to MODEM_CNTL and sends 24, 2224, 3086, 44, 28 ... byte control messages;
  the apps writes 16 and 44 bytes back.
- Fix in test: the three modem servers announced from the apps node; every message
  taken and logged (cmd codes), nothing sent back.

## Boot 81 (2026-12-17): the modem stays up

- Diag servers announced; the modem connected to MODEM_CNTL (from node 0 port 0x1b)
  at 166 ms and sent 40 control messages (7068 B): FEATURE (8) 7 bytes,
  NUM_PRESETS (12), DCI_HANDSHAKE (28), then REG (1) command registrations.
  DATA/DCI: nothing. Nothing was sent back.
- **No FATAL for the whole run (~5 min, until the reboot-to-recovery command).**
  WLFW up at 795 ms, same answers as boot 80; tftp mcfg reads at 7.6 s.
- Next: `modem=1 wifi=1`. Before it, vote the anoc2 SMMU's RPM clock
  (risk 1 below) with lavender_rpm_req().

## Boot 82 (2026-12-17, `modem=1 wifi=1`, stopped early at the user's request)

- RPM aggre2_noc vote ok; the anoc2 SMMU answers: sCR0 00200626, ID0 48017a06,
  ID1 40008015 (6 SMRs, 21 context banks, 4 KB pages). No bus hang.
- The run was stopped ~25 s in (reboot-to-recovery command), so the SD log has
  nothing past the SMMU line. **Next: rerun boot 82 unchanged** (image
  shim/out/xnu/boot82.img, kernel CI 50062916143, runner tmp/auto82.sh) and read
  WLFW MSA_READY / BDF / cal / FW_READY / CE / WMI.

## Boot 82 rerun (2026-12-17 late)

- Same as the stopped run: aggre2_noc vote ok, SMMU ID read ok (6 SMRs, 21 CBs),
  then nothing more from TopazModem for the whole run (no identity result, so no
  modem boot). iOS, the Silver helpers and USB kept working; the reboot command worked.
- So an access after the ID read never completed (one core stalled, no panic): the
  SMR/S2CR reads (0x800/0xC00) or the context-bank writes. Not yet known which.
- Next: log each step of smmu_identity (each SMR/S2CR read, each write group).
  Note the icnss node has qcom,smmu-s1-bypass; TZ/hyp may own the stream mapping.

## Boot 83 (2026-12-17, per-access SMMU logging, CI 50116903168)

- The SD log on the card was not written at all this boot (its header is still
  boot 82's: total 233511 B, flush #141). The live UDP log has iOS userland but
  no TopazModem lines. Only the console RAM (pstore) has them, and it is
  garbled/lossy.
- Intact pstore lines: `smmu: S2CR4 = 00`, then `smmu: write CB TTBR0/TCR/TCR2/MAIR`
  (the last SMMU line). So all SMR/S2CR reads and the CB FSR write completed; the
  thread stopped in or after the CB TTBR0/TCR/TCR2/MAIR writes. pstore drops
  lines (the FSR line is missing too), so the exact write is not proven.
- Guess (not shown): the stuck write also blocked the SD controller's register
  path, which would explain the empty SD log. USB and iOS kept running.
- Linux (lavender-q-oss arm-smmu.c) does write the CB registers for icnss with
  S1 bypass (SCTLR without M), so CB writes are not forbidden in principle; Linux
  also does arm_smmu_power_on (gdsc, bus vote, clocks) first.
- Next option: no context bank at all, S2CR type 1 (bypass) for the WLAN stream.

## Boot 84 (2026-12-18, S2CR bypass, CI 50164282997)

- All 6 SMRs were free; slot 0 chosen. Logged in order: `write S2CR0 bypass`,
  `write SMR0 valid`, `TLB sync`; then nothing more from TopazModem (no result
  line). So the S2CR0 and SMR0 stores completed; the thread stopped at the
  sTLBGSYNC (0x70) store, the dsb before it, or the sTLBGSTATUS (0x74) poll
  (the poll is bounded at ~100 ms, so it cannot spin forever).
- Each w32 is `dsb sy; str` (disassembly checked), so a stalled earlier store would
  show up at the next dsb.
- iOS ran for ~5 min, but at the reboot-to-recovery command the phone hung: the
  screen showed text, buttons still did something, it dropped off USB, and the live
  log stayed empty. The user forced it into recovery. The SD log was written this boot.
- Linux (arm_smmu_write_sme) writes S2CR then SMR on attach and does no TLB sync
  for it. Next: drop the TLB sync and read back SMR0/S2CR0.

## Boot 85 (2026-12-18, no TLB sync, CI 50168704434)

- No stall: S2CR0/SMR0 written and read back. Before: every S2CRn = 000200ff
  (type 2 fault, CBNDX ff), SMRs invalid. After writing S2CR0 = 00010000 (bypass):
  reads 00020000, so CBNDX took the write but TYPE stayed fault. sGFSR 0.
  This SMMU (or the hypervisor in front of it) does not allow S2CR bypass;
  wifi stayed off. Modem up as in boot 81, 44 services, no FATAL; reboot command ok.
- So boot 83 probably stalled at the same TLB sync too: pstore drops lines.
- Next (boot 86): Linux's way: context bank with SCTLR.M=0, CBAR S1_TRANS_S2_BYPASS
  (+BPSHCFG NSH), CBA2R VA64; S2CR translate to that bank; no TTBR/TCR/MAIR, no TLB sync.

## Boot 86 (2026-12-18, S1-bypass context bank, CI 50171831190): SMMU done

- `WLAN S1-bypass CB4 SMR0: SMR 80011a00 S2CR 00000004 CBAR 0001f300 CBA2R 00000001
  SCTLR 000000e0 -> OK`, sGFSR 0. No stall; reboot command ok.
- WLFW as before (ind_register, msa_info + assigns, msa_ready, cap), then no
  indication at all (no MSA_READY, no FW_READY). host_cap answered err 1.
- Android's icnss (lavender-q-oss) differs: it calls icnss_hw_power_on() (the
  four WCN3990 LDOs + cxo_ref_clk_pin) before ind_register; it sends no host_cap
  and no BDF; it only counts MSA_READY ind and waits for FW_READY after cap.
  Our code never powered the WCN3990.
- Next (boot 87): RPM votes pm660 l5 848 mV, l9 1.75 V, l6 1.2 V, l19 3.2 V
  (ldoa swen+uv) and RF_CLK1 (clka 4, pccb + swen) before the modem boots.

## Boot 87 (2026-12-18, WCN3990 power, CI 50174924078)

- RPM accepted all votes: l5 848 mV, l9 1.75 V, l6 1.2 V, l19 3.2 V, RF_CLK1
  pin-ctrl and sw enable. Modem fine, WLFW same as before, still no indication.
- Android dmesg (capture 1): `icnss: QMI Server Connected` 12.30 s,
  `starting service 'cnss-daemon'` 14.54 s, `icnss: WLAN FW is ready` 16.62 s.
  On these platforms cnss-daemon (userspace) does the board data download over
  QMI; the kernel icnss does not wait for MSA_READY. bdwlan.bin (and .bNN/.1NN)
  are in the modem partition's image/ dir; board_id ff -> bdwlan.bin.
- Next (boot 88): board data right after cap, without waiting for MSA_READY ind.

## Boot 88 (2026-12-18, BDF after cap, CI 50177609409)

- `board data image/bdwlan.bin, 19152 bytes` at 826 ms; segments 0-2 ok, last
  segment 3 (end=1) answered err 1 (QMI_ERR_MALFORMED_MSG). ath10k qmi.c: end=1
  triggers a BDF CRC check that released BDFs may fail; the FW still uses the BDF,
  so ath10k treats it as non-fatal. We stopped there.
- Next (boot 89): same, continue to cal_report.

## Boot 89 (2026-12-18, CI 50180328356): **the radio works, passive scan sees networks**

- BDF: 4 segments, the last one's CRC err 1 ignored as in ath10k; cal_report ok.
- `*** WLAN FIRMWARE READY ***` at 2585 ms (1.8 s after the BDF; Android: 2.1 s
  after cnss-daemon starts). wlan_cfg ok, wlan_mode mission ok.
- CE: 12 rings, host memory 96003000+a5000 (through the S1-bypass SMMU bank, no
  faults). HTC READY (2 credits x 2184, 22 endpoints), WMI and HTT connected,
  SETUP_COMPLETE_EX. WMI SERVICE_READY (fw 1015032b, 1 RF chain), INIT, READY
  (fw MAC reads 00:00:00:00:00:00). HTT VERSION_CONF 3.76, rx ring 255 buffers.
- Passive scan, 37 channels: 3 scans (by design), each finds 1 network
  (the user's AP, ch 149, -32 dBm; SSID and BSSID not recorded here), 1/2/4
  beacons. Nothing is transmitted. No modem FATAL, no WLAN PD restart; reboot ok.
- What made the difference since boot 81: anoc2 SMMU RPM vote (82); no SMMU TLB
  sync (85); S1-bypass context bank like Linux (86); WCN3990 LDOs + RF_CLK1 (87);
  BDF after cap, without MSA_READY ind (88); BDF CRC error not fatal (89).
- Only one network: Android on the same phone at the same spot (dumpsys wifi,
  read-only, right after boot 89) also has numTotalScanResults=1 (the AP it is
  connected to, WPA3-Personal). So the scan result matches Android.
- Open: MAC address is zero (Android sets it from
  the NV/persist via WLFW MAC_ADDR); no iOS-facing interface yet (no
  IO80211/ifnet: the scan results only reach the kernel log).

## Boot 90 (CI 50206766286): RSN logging, join test code

- Change: each new BSS also logs its RSN IE (group/pairwise/AKM suites, MFPR/MFPC),
  and an optional WPA2-PSK join test runs after the first scan when the boot-args
  `wlan_ssid=` and `wlan_pass=` are given (local boot image only; the passphrase is
  never logged). Boot 90 ran without them, so no join was tried.
- Result: firmware ready at 2435 ms, 3 scans, no FATAL, reboot to recovery fine.
  The scans heard 2 other networks (same vendor OUI, ch 6 at -66 dBm and ch 36 at
  -89 dBm, the same 4-character name), both with no RSN IE and the capability
  privacy bit clear, i.e. open networks. The owner's AP (ch 149) was not heard this
  time, so its AKM list (WPA2 + WPA3 transition, or SAE only) is still unknown.
- The station code supports open networks, but joining someone else's open network
  is not done. Next: repeat near the owner's AP to read its RSN IE.
- Rerun near the owner's phone hotspot (same image): the 2 open networks again,
  plus the hotspot on ch 36 at -28 dBm: RSN group CCMP, pairwise [CCMP],
  AKM [2 PSK, 8 SAE], cap 0x008c (MFPC 1, MFPR 0) = WPA2/WPA3 transition mode.
  The station code's WPA2-PSK association (RSN IE: CCMP, AKM 2, cap 0) is allowed
  there, so a join test is possible with the owner's passphrase.
- Note: the AP called "the owner's AP" in boot 89 (ch 149) was this same phone
  hotspot; its BSSID and channel change each time it is switched on.

## Boot 91 (same kernel, join test with the owner's hotspot)

- **Open-system auth status 0, association status 0 (AID 1)** on 5745 MHz, with
  the hotspot's menu set to "WPA3" (its beacon still offers AKM 2 PSK + 8 SAE,
  MFPR 0, so it accepts WPA2-PSK). Crypto self-test (AES key unwrap, PBKDF2) ok.
- The 4-way handshake then failed after ~2.6 s with EAUTH (80): the log said
  "passphrase 0 chars". PE_parse_boot_argn stores an all-digit value as a number,
  so the numeric passphrase reached the code as an empty string and the PMK was
  wrong. Fix: PE_parse_boot_arg_str for wlan_ssid/wlan_pass (boot 92, CI 50212401806).

## Boot 92 (CI 50212401806): joined (WPA2-PSK)

- 7576 ms join started; auth status 0; assoc status 0 (AID 2); 4-way handshake
  message 1 -> message 2 -> keys: "WPA2 keys installed (group key yes, idx 1)" and
  "joined" at 7620 ms, 44 ms after the start. The kernel did PBKDF2, the EAPOL MIC
  and the GTK key unwrap; the firmware does the CCMP.
- The link stayed up through scans 2 and 3 (no deauth or disassoc); HTT delivered
  61 and then 99 received data MSDUs from the AP (broadcast traffic, decrypted).
  No FATAL; the reboot to recovery worked.
- Next: an iOS-facing network interface (an IOEthernetController on top of
  topaz_wlan_transmit and the RX path), then DHCP from iOS; and stop the periodic
  scans while joined. WPA3-SAE-only networks still need SAE.

## Boot 93 (CI 50216097107): en0 (patch 0200), reset after association

- New `bsd/dev/sweet_wlan.c`: an Ethernet ifnet `en0` over topaz_wlan_transmit /
  topaz_wlan_rx_hook / topaz_wlan_link_hook, a DHCP client on raw frames, the
  address via SIOCAIFADDR, the default route via a routing socket, then a ping of
  the gateway, a DNS query (captive.apple.com) and a TCP connect to port 80.
  Periodic scans stop once joined.
- "en0 attached, inet plumb err 0" at radio ready. The join started, auth 0,
  assoc 0 (AID 5), "waiting for the 4-way handshake", then the phone reset to
  recovery within about a second: no panic in pstore, the SD log was not flushed,
  and the live log ends there. The handshake lines from boot 92 did not appear (they
  may have been lost in the USB log).
- Boot 94 (CI 50219416626): the link hook only sets a flag (IFF_UP is set on the
  en0 thread), frames go to the stack only after that, and each step logs and then
  waits 1.5 s so the live log shows which step resets the phone. Boot-arg
  `wlanif=` (bit 0 hand frames to the stack, bit 1 DHCP) to switch parts off.

## Boot 94 (CI 50219416626): the first data frame hangs the phone

- Joined again (handshake 12 ms), link hook ok, IFF_UP set, received frames handed
  to the stack for 1.5 s without trouble, then "dhcp: sending discover 1" and
  "tx pump: frame 1, 342 bytes, type 0800, to ff:.." were the last lines: the whole
  phone stopped (no further log from anything, the watchdog rebooted it). EAPOL
  frames (sent unprotected, unicast) work; this was the first protected data frame.
- Guess (not verified): the protected bit in the native-wifi header makes the
  firmware expect a CCMP header the host did not add (ath10k native-wifi mode adds
  no IV; the firmware encrypts by the peer key); the WCN3990 then crashes and the
  next copy-engine register access stalls the bus.
- Boot 95 (CI 50221550842): no protected bit by default (`wlantx=1` brings it back),
  TX completion and DHCP reply logs. If it still hangs, boot 96 uses the same kernel
  with `wlanif=2` (received frames not handed to the stack).

## Boots 95-96: the hang is ifnet_input on the radio thread; DHCP works

- Boot 95 (no protected bit): joined, IFF_UP, "rx frames go to the stack now",
  then the phone hung again before the DHCP discover went out.
- Boot 96 (same kernel, `wlanif=2`: received frames not handed to the stack): no
  hang for the whole 240 s. Data TX without the protected bit works (TX completion
  status 0, the AP answers): **DHCP over raw frames got an address from the hotspot**
  (OFFER 43 ms after the discover, ACK 44 ms after the request, /24, router and DNS
  the hotspot, lease 3599 s); en0 configured (SIOCAIFADDR err 0), default route
  added (err 0). The ping and the DNS query timed out (err 35): their replies were
  not handed to the stack, as asked; ARP requests went out.
- So calling ifnet_input from the radio thread (deep call chain, 1.6 KB frame buffer
  on its stack) hangs the phone; which frame or why is not known.
- Boot 97 (CI 50224375523): the radio thread only queues received frames (IPv4 and
  ARP only), an rx thread hands them to the stack, the first 6 are logged first.
  `wlanif=7` restores the old way.

## Boot 97 (CI 50224375523): ping through the iOS stack, then a hang during DNS

- With the rx thread, received frames reached the stack without trouble (mDNS
  multicast, broadcasts, our own DHCP broadcasts echoed by the AP, ARP). DHCP again;
  en0 configured; **ping of the gateway through a kernel ICMP socket: reply in
  9.2 ms** (ARP resolved over the air, echo request and reply through ip_input).
- Then the DNS query (UDP to the hotspot, port 53) went out and the phone hung
  before the result was logged (the watchdog rebooted it). Only the first 6 received
  frames were logged, so the frame that arrived last is unknown.
- Boot 98 (CI 50226494131): every frame each way logged (type, IP protocol, ports,
  fragment bits), with "ifnet_input returned" after each received one, and the
  query steps.

## Boot 98 (CI 50227427110): hung before the first frame line

- Joined, IFF_UP, "rx frames go to the stack now", then nothing: the phone hung
  before even the first frame line (boot 97 had run for seconds). So the hang is not
  tied to one frame type; it starts once frames go to the stack, at a random time.
  No panic in pstore.
- One real flaw found: wl_output used one static buffer while the stack can call
  if_output from several threads at once (a torn frame could crash the firmware,
  and a firmware crash stalls the whole phone, as in boot 94).
- Boot 99 (CI 50230023026): output mbufs are queued and the io thread copies and
  sends them one at a time (as the USB driver does). Test bits in `wlanif`:
  8 no multicast in, 16 not our own echoed frames in, 32 no stack output.

## Boots 99-100: the trigger is on the receive side

- Boot 99 (queued output): the same immediate hang after "rx frames go to the stack".
- Boot 100 (same kernel, `wlanif=35`: no stack output at all): the same hang. So
  frames the stack sends are not the trigger; handing received frames to the stack
  is (boot 96, the same code with that off, ran 240 s).
- The SD log (flushed every 2 s) stops shortly after, and the phone reboots on its
  own: a whole-system stop, likely a panic whose text is lost (pstore is garbled).
- The pool at 0x96000000 is outside XNU's RAM (dram 0xa4000000-0x100000000), so
  mbufs cannot overlap the DMA buffers.
- Boot 101: same kernel, `debug=0xd sweetfb_noconsole=0` so a panic halts with its
  text on the display (the owner photographs it).

## Boots 101-102: no panic; multicast/echoes and then DNS

- Boot 101 (`debug=0xd`, console on the display): the boot took ~7 min (console
  drawing), the same stop after "rx frames go to the stack", no panic on the screen
  (the owner watched), and the phone rebooted to recovery by itself: a hard stall
  and a watchdog reset rather than a panic.
- Recovery's /proc/iomem: System RAM 0x95000000 and up, every fixed carve-out below
  it, so kernel buffers do not land in protected memory.
- Boot 102 (`wlanif=27`: no multicast in, not our own echoed broadcasts in): DHCP,
  en0 configured, **ping through the iOS stack ok (113 ms)**, then the stop at the
  DNS step, as in boot 97; no frame was logged in between. In boot 96 the DNS reply
  could not arrive (nothing was handed to the stack) and there was no stop.
- Boot 103 (CI 50236287583, `wlanif=283`): as boot 102 plus DNS replies (UDP from
  port 53) dumped in hex on the radio thread and dropped.

## Boots 103-104: the stop follows the first unicast data frames

- Boot 103: the DNS reply is a normal 141-byte frame (IPv4 total length 127, UDP
  53 -> our port, 3 answers for captive.apple.com, CNAME first). Dropped, the query
  timed out, the system ran on for ~4 s (userland busy: identityservicesd created
  utun2), then stopped.
- Boot 104 (`wlanif=155`: only ARP and unicast to us reach the stack, DNS replies
  delivered): ping ok, stop ~1.5 s later, with only an ARP reply and the ping reply
  ever given to the stack.
- Pattern in 97, 102, 103, 104: the stop comes a few seconds after the first
  unicast data frames (ICMP, DNS) are sent; boot 96 never sent unicast data (ARP
  never resolved) and did not stop. Guess: the WLAN firmware fails after unicast
  traffic starts (e.g. the aggregation setup with the AP) and the radio thread's
  next copy-engine register access stalls the bus. The early stops of boots 98-101
  (multicast into the stack, before any unicast TX) do not fit this and may be a
  second cause.
- Boot 105 (CI 50239350575, `wlanif=514`): after DHCP only raw unicast ICMP echo
  requests to the gateway (300, every 200 ms), nothing to the stack; TopazModem logs
  unhandled WMI events and HTT messages and a radio heartbeat every second.

## Boot 105: raw pings without the stack; RX starves, then the stop

- 300 raw unicast ICMP echo requests (200 ms apart), nothing given to the stack:
  every TX completed with status 0, the **first 42 got replies, then no more**
  (~10 s in); received MSDUs slowed to ~1/s; the radio heartbeat ran to beat 48
  (~47 s after the join), then the phone stopped.
- So unicast TX alone does not stop the phone at once; the receive side starves
  first. The RX ring code recycles only in-order entries whose address is one of our
  buffers (`continue` otherwise, the buffer is never posted again), so any entry it
  does not recognise leaks a ring slot. More traffic, faster leak: that fits the
  instant stops with multicast into the stack and the long runs of boots 92 and 96.
  (Guess, to be checked.)
- HTT T2H seen around the join: 0x18 (24 bytes), 0x03 PEER_MAP, 0x0b SEC_IND.
- Boot 106 (CI 50245547327, `wlanif=514` again): in-order entries are masked to
  48 bits; those still not ours are logged (raw value), with counts of offload and
  frag indications and of every other T2H type, in the heartbeat (now 120 s).

## Boot 106: the lost frames are offload indications (no stop this time)

- No in-order entry was outside our buffers (skipped 0), so the ring does not leak.
- But 138 of the 185 MSDUs came in in-order indications with the **offload** bit
  (info bit 0); from ~10 s on, almost all of them, the ping replies included (again
  42 replies, then none). ath10k: offloaded MSDUs have no rx descriptor; the buffer
  starts with htt_rx_offload_msdu (le16 msdu_len, le16 peer_id, u8 vdev_id, tid,
  fw_desc: 7 bytes) and then the decrypted 802.11 frame (QoS control still in it).
  Our code parsed them as descriptor + native-wifi frame and dropped them all.
- This boot did not stop: the heartbeat ran its 120 s, the reboot command worked.
  Other T2H types: 0x03 PEER_MAP x3, 0x0b SEC_IND x2, 0x18 x1.
- Boot 107 (CI 50248259055, `wlanif=514`): offload MSDUs decoded (7-byte header,
  802.11 header length with QoS/HTC) and handed on like native-wifi ones.

## Boot 107: the offload header is not where ath10k puts it

- 106 of 108 MSDUs were offload indications this time, from the start; the 7-byte
  header read as length 0 every time (desc length 99/119, "vdev" 0x47, bytes 7-8
  `80 00`), so nothing was decoded; DHCP never finished (6 TX), no pings. No stop:
  the heartbeat ran 120 s and the reboot command worked.
- Boot 108 (CI 50250200392): hex dumps of the first 8 offload buffers (first 128
  bytes and the payload offset); with header length 0 the frame is tried with the
  descriptor layout (payload at OFF_MSDU_PAYLOAD).

## Boot 108: "offload" buffers are ordinary; replies still stop after 41

- The offload-flagged buffers hold the normal rx descriptor and a native-wifi frame
  at OFF_MSDU_PAYLOAD (multicast to 33:33:.. and 01:00:5e:.. from the hotspot), so
  info bit 0 does not mean the ath10k offload layout on this firmware. Decoded that
  way: DHCP ok, 300 raw pings sent, all TX ok, but again only 41 replies (all in the
  first ~10 s). No stop; heartbeat 120 s; reboot command worked.
- Boot 109 (CI 50252484574): one log line per received MSDU 36-135 (in-order info,
  length, descriptor words 1/4/7/13, first 40 payload bytes) to see what arrives
  once the replies stop.

## Boot 109: the replies stop because nobody answers ARP (test artefact)

- Per-MSDU trace: the ping replies (60-byte IPv4 to our MAC, in-order info 0x10)
  arrive normally. At ~16 s the hotspot sends unicast ARP requests for our address
  (its entry for us is going stale), then from ~18.7 s broadcast ARP requests every
  ~0.9 s (info 0x11). In the raw test nothing answers ARP, so the hotspot stops
  sending the replies. The receive path is fine; the "41 replies" was the test.
- In-order info: 0x10 unicast to us, 0x11 broadcast/multicast; bit 0 is not the
  ath10k offload layout on this firmware. No stop; heartbeat 120 s.
- Boot 110 (CI 50269326691, `wlanif=514`): the raw test answers ARP for our
  address. Expect all 300 replies; then the stack test again (the hard stops of
  boots 98-104 were all with the stack, none since 105).

## Boot 110: 300 of 300 raw pings answered

- With ARP answered (4 replies sent), all 300 raw unicast pings got replies; 308 TX,
  all completed ok; 356 MSDUs received; no stop, heartbeat 120 s, reboot command ok.
  The radio data path (join, WPA2 keys, TX, RX incl. the in-order "offload"
  indications) works on its own.
- Boot 111 (same kernel, `wlanif=3`): frames into the iOS stack again, kernel DHCP,
  en0 configured, ping, DNS, TCP checks through sockets.

## Boots 111-113: the stall is in the stack's input of our frames

- Boot 111 (`wlanif=3`): the stop again, within ~1 s of "rx frames go to the
  stack", before the DHCP discover; no rx line reached the log.
- Boot 112 (same kernel, `wlanif=67`: the rx queue, the drain thread and the mbufs
  as before, but each mbuf freed instead of ifnet_input): no stop. DHCP, en0
  configured, default route; heartbeat 120 s; reboot command worked. So the stop
  follows ifnet_input of our mbufs, not the radio or our queue.
- Boot 113 (`wlanif=3 net_affinity=0`): same stop. Not the DLIL affinity sets.
- Fixed on the way: the rx hook did not check the frame length against the 1514-
  byte queue slots (frames seen so far are < 500 bytes).
- Boot 114 (CI 50275987283, `wlanif=1027`): bypass DLIL and the en0 input thread:
  IPv4 via proto_input(PF_INET), ARP via inet_arp_handle_input.
- Boot 114: the same stop with DLIL bypassed. So it is in IPv4/UDP input or in
  whatever reacts to it, not in DLIL or the en0 input thread.
- No panic text has ever been seen for these stops (the USB log stops, the screen
  console in boot 101 showed none), but the pstore console mirror (patch 0141)
  stopped writing once full, long before the stall. It now wraps, so the recovery's
  console-ramoops-0 should end with the last lines (and a panic, if there is one).
- Boot 115 (CI 50279563380, `wlanif=3`): the stall again, with the wrapping pstore.

## Boot 115: the "stall" is a panic: a bad rx mbuf

- The wrapping pstore ends with:
  `panic(cpu 1 caller ...): Failed mbuf validity check: mbuf ... len -14 type 1
  flags 0x2 data ... rcvif en0 ifflags 0x8843` (then "handshake structure not
  initialized": the panic path cannot show anything here, hence no panic on screen
  or USB in boots 93-114).
- Cause: wl_input built the mbuf with mbuf_allocpacket + mbuf_copyback and then
  cut the Ethernet header from the *first* mbuf (`mbuf_len(m) - 14`); that mbuf
  did not hold the frame (length 0), so it became -14. Frames that happened to land
  in it (boot 97's ping reply) passed, which is why the stops looked random.
- Boot 116 (CI 50282450027, `wlanif=3`): one packet-header mbuf with a 2 KB
  cluster (mbuf_getpacket), the whole frame copied in, lengths set explicitly.

## Boot 116: en0 works through the iOS stack

- `wlanif=3`, kernel 0199af: DHCP, en0 configured with the default route; ping of
  the gateway through an ICMP socket answered (212 ms); DNS for captive.apple.com
  through a UDP socket answered (A record); TCP connect to it on port 80 CONNECTED
  in 204 ms. No panic (pstore clean), heartbeat 120 s, the reboot command worked.
- 166 frames into the stack; iOS itself sent on en0 (IGMP, mDNS from mDNSResponder
  on 5353). 20 TX, all completed ok.
- Next: iOS-side configuration (configd/IPConfiguration doing DHCP itself instead
  of the kernel), WPA3-SAE, the real MAC from persist, no SSID/passphrase in
  boot-args.

## Boot 117: iOS does not configure en0 by itself

- `wlanif=1` (frames to the stack, no kernel DHCP): no panic, ran to the reboot
  command, but **iOS sent nothing at all on en0** (no DHCP, no mDNS); configd and
  mDNSResponder were running.
- Reason (expected): configd's InterfaceNamer/IPMonitor and SCNetworkInterface
  find interfaces through IOKit (IONetworkInterface objects with BSD names). en0 is a
  bare ifnet with no IOKit object, and this kernel has no IONetworkingFamily.
- Next: stage Apple's open-source IONetworkingFamily into the kernel (as hfs was in
  0026) and put an IOEthernetController + IOEthernetInterface over
  topaz_wlan_transmit/rx hook, so configd sees an Ethernet interface and runs DHCP
  itself.

## IONetworkingFamily built in (patches 0201), boot 118

- Staged from Apple OSS IONetworkingFamily-170.140.2 (`f9f7e57b`, paired with
  xnu-8796.141.3 in macos-135) into iokit/Families/IONetworking, headers as
  <IOKit/network/...>; IONetworkStack personality in KernelConfigTables.
- Build fixes, CI 50293028943 -> 50299895762: the family's BSD #includes sit in
  extern "C" blocks (the kernel's own headers have C++ templates there), so the
  staging script moves them out; -idirafter bsd for the private dlil.h (classq);
  -include OSMetaClass.h (LIBKERN_CONSUMED via bpf.h -> IOSkywalkSupport.h); a
  C++ -> C bridge for bpfattach. The kext view of the headers (no
  XNU_KERNEL_PRIVATE) does not work: OSKext.h breaks.
- SweetWlanController (iokit/Kernel/arm): IOEthernetController with its own work
  loop under a "built-in" nub, output to topaz_wlan_transmit, input from
  sweet_wlan.c's rx thread. wlanif bit 2048 selects it instead of the bare ifnet.
- **Boot 118 (`wlanif=2048`): configd's InterfaceNamer named it en0, enable()
  came, and iOS itself sent DHCP (342-byte broadcasts), IPv6 ND/RS and ARP.** No
  frame reached it: the rx hook still returned when the bare ifnet was missing.
  No panic.
- Boot 119 (CI 50302628470): rx hook fixed.

## Boot 119: iOS configures and uses Wi-Fi itself

- `wlanif=2048`, kernel 0199ah: configd named the interface en0; iOS ran DHCP
  itself (discover, the hotspot's offer and ACK to our MAC, request), then ARP
  probes for the address (IPv4 conflict detection), IPv6 router/neighbour
  discovery, mDNS. No kernel DHCP, no boot-arg address.
- Then iOS used the link heavily: in the 2 minutes after the join the radio counted
  37944 received MSDUs and 18418 transmitted frames (all completed ok), mostly
  unicast IPv6 to and from the hotspot. No panic; the reboot command worked.
- Remaining for Wi-Fi: the SSID/passphrase still come from boot-args (tmp/wlan.args,
  local only); WPA3-SAE; the real MAC; iOS's Wi-Fi UI (it sees an Ethernet port,
  not 802.11). Beware: iOS downloads a lot on first contact (hotspot data).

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

## Lessons from another lavender port (NAANG360/hackios-lavender-xnu)

Read 2026-12-17: branch `integration/lavender-ios16-touch-only`,
`docs/WIFI-ROADMAP.md` and patches 0722, 0737, 0740 and 0753. That project
(itself ported from pcorezzola/lavender-ios16) reports these as verified on
the phone. They are facts for us to check, not code we copy. Their code is MIT
for their own patches; reusing any of it would need their notice, which is
the owner's call.

- **The MBA boot works on SDM660** (AUTH_COMPLETE, all 30 segments). Two
  differences from 0199:
  - They hyp-assign in **2 MiB chunks** (59 reclaim chunks); 0199 assigns
    0x7600000 in one call.
  - Their notes say the restart must be **deasserted before the clocks** are
    turned on. 0199 follows Linux: clocks first, then the restart pulse.
- **SMEM hwlock 3 is at 0x1f43000**, which confirms our 0x1000 stride.
- **The AP must not read SMEM partitions that do not include APPS**: it hangs
  the thread. 0199 only opens the apps<->modem partition.
- **GLINK RX FIFO (item 480) is cached, and on SDM660 its header comes after
  the data** (packed from the end). Topaz's GLINK code assumes the topaz
  layout: **needs checking/porting before 0199 can work.**
- **pd-mapper:**
  - `tms/pddump_disabled` and `tms/pdr_enabled` must return 0 domains.
  - `avs/audio` maps to `msm/adsp/audio_pd/74`.
  - `kernel/elf_loader` and `wlan/fw` map to `msm/modem/wlan_pd/180`.
- **tftp:**
  - The OACK must echo every option the modem sent (blksize, wsize,
    timeoutms, tsize).
  - The modem uploads `/readwrite/server_check.txt` (keep it in RAM).
  - `wlanmdsp.mbn` should be served from RAM: reading it slowly triggers a
    15 s elf_loader timeout and SSR.
- **rmtfs:**
  - The modem's iovec phys is an absolute address in the buffer, not an
    offset.
  - Cached staging needs a dcache flush by PA. 0199 maps the DT region
    write-combined.
- **RPM-SMD votes are needed for WCN3990:** clka4, ldoa6 and ldoa19, with a
  28-byte v0 header ("req\0") and 32-bit MSGRAM accesses. 0199 has **no RPM
  client**, so the radio likely stays unpowered.
- **anoc2 SMMU:**
  - Never write GR0 0x70 (sTLBGSYNC); it wedged the bus.
  - Context bank 20 hung; use CB0 in S1-bypass mode (CBAR = 1<<16, SCTLR
    M=0) with no page-table or TLB writes.
  - 0199's `smmu_identity` writes 0x70: **must change before `wifi=1`.**
- **IPA:** the modem asserts (SSR) without the IPA QMI handshake (their
  0753). 0199 does not have it.
- **ml_io_map's io_submap is 8 MB:** their 0739 boot hang is the same thing
  as our ADSP crash (0176). 0199 maps large regions through
  IOMemoryDescriptor, which is fine.
