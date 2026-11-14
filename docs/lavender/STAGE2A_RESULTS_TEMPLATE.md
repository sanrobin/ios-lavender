# Stage 2a Hardware Results & Comparison Template

**Target Device**: Xiaomi Redmi Note 7 (`lavender`, Qualcomm SDM660)  
**Diagnostic Image**: `stage2a-boot-gz-ramdisk.img` (SHA-256: `d001669962c2c1c591d6c5828c216e8b760e4ff2685da9a65307777543e76c6b`)  
**Coordination**: Primary Silver Core 0 (`MPIDR 0x80000000`, MMU off)  
**Probe Core**: Target Gold Core 0x100 (`MPIDR 0x80000100`, EL1, 16 KB MMU on)  
**Memory Translation**: GICD (`0x17A00000`, 64 KB) and GICR (`0x17B00000`, 1 MB) mapped as Device-nGnRnE (Attr0, `DEV_FLAGS`)  
**Interrupt Regime**: DAIF `0x3C0` (Interrupts strictly masked for entire execution)  

---

## 1. Master Probe Comparison Table

| Probe ID | Subsystem & Register | Physical Address / Sysreg | Expected Value / Behavior | Observed Hardware Value (Paste Here) | Decoded Field Analysis | Status | Source Citation & Evidence |
|---|---|---|---|---|---|---|---|
| **A.1** | GICD Control (`GICD_CTLR`) | `0x17A00000` | Bits `ARE_S=1`, `ARE_NS=1`; `EnableGrp1NS` (0 or 1) | | ARE_S, ARE_NS, EnableGrp1NS | `[ ] OK`<br>`[ ] FAULT` | `live.dts:2171`, `MemoryMapLib.c:57`, GICv3 spec §8.4.2 |
| **A.2** | GICD Type (`GICD_TYPER`) | `0x17A00004` | `ITLinesNumber` $\ge 31$ (INTIDs 0..1019); `LPIS=0/1`, `SecExt=1` | | `ITLines`, max INTID, `SecExt`, `LPIS` | `[ ] OK`<br>`[ ] FAULT` | `live.dts:2171`, GICv3 spec §8.4.3 |
| **A.3** | GICD Peripheral ID 2 (`GICD_PIDR2`) | `0x17A0FFE8` | `ArchRev = 0x3` (GICv3 architecture) | | `ArchRev=3` (Bits [7:4] == `0x3`) | `[ ] OK`<br>`[ ] FAULT` | `MemoryMapLib.c:57` (CoreLink GIC-500), GICv3 spec §8.4.15 |
| **B.0** | Gold Core 0 GICR Type (`GICR_TYPER`) | `0x17B80008` (Core 4 / Gold 0) | `Affinity = 0.0.1.0` (`0x0000000000010000ULL` in Aff3..Aff0); `ProcNum = 4`, `Last = 0` | | `Affinity`, `Processor_Number`, `Last` | `[ ] OK`<br>`[ ] FAULT` | `live.dts:2171`, `live.dts:2178` (stride `0x20000`), GICv3 spec §9.4.2 |
| **B.0w** | Gold Core 0 GICR Waker (`GICR_WAKER`) | `0x17B80014` (Core 4 / Gold 0) | Bit 1 (`ProcessorSleep`), Bit 2 (`ChildrenAsleep`) | | `ProcessorSleep`, `ChildrenAsleep` | `[ ] OK`<br>`[ ] FAULT` | `live.dts:2171`, GICv3 spec §9.4.3 |
| **B.1** | Gold Core 1 GICR Type (`GICR_TYPER`) | `0x17BA0008` (Core 5 / Gold 1) | `Affinity = 0.0.1.1`; `ProcNum = 5`, `Last = 0` | | `Affinity`, `Processor_Number`, `Last` | `[ ] OK`<br>`[ ] FAULT` | `live.dts:2171`, `live.dts:2178`, GICv3 spec §9.4.2 |
| **B.1w** | Gold Core 1 GICR Waker (`GICR_WAKER`) | `0x17BA0014` (Core 5 / Gold 1) | `ProcessorSleep`, `ChildrenAsleep` | | `ProcessorSleep`, `ChildrenAsleep` | `[ ] OK`<br>`[ ] FAULT` | `live.dts:2171`, GICv3 spec §9.4.3 |
| **B.2** | Gold Core 2 GICR Type (`GICR_TYPER`) | `0x17BC0008` (Core 6 / Gold 2) | `Affinity = 0.0.1.2`; `ProcNum = 6`, `Last = 0` | | `Affinity`, `Processor_Number`, `Last` | `[ ] OK`<br>`[ ] FAULT` | `live.dts:2171`, `live.dts:2178`, GICv3 spec §9.4.2 |
| **B.2w** | Gold Core 2 GICR Waker (`GICR_WAKER`) | `0x17BC0014` (Core 6 / Gold 2) | `ProcessorSleep`, `ChildrenAsleep` | | `ProcessorSleep`, `ChildrenAsleep` | `[ ] OK`<br>`[ ] FAULT` | `live.dts:2171`, GICv3 spec §9.4.3 |
| **B.3** | Gold Core 3 GICR Type (`GICR_TYPER`) | `0x17BE0008` (Core 7 / Gold 3) | `Affinity = 0.0.1.3`; `ProcNum = 7`, `Last = 1` (Final frame in 1MB block) | | `Affinity`, `Processor_Number`, `Last` | `[ ] OK`<br>`[ ] FAULT` | `live.dts:2171`, `live.dts:2178`, GICv3 spec §9.4.2 |
| **B.3w** | Gold Core 3 GICR Waker (`GICR_WAKER`) | `0x17BE0014` (Core 7 / Gold 3) | `ProcessorSleep`, `ChildrenAsleep` | | `ProcessorSleep`, `ChildrenAsleep` | `[ ] OK`<br>`[ ] FAULT` | `live.dts:2171`, GICv3 spec §9.4.3 |
| **C.1** | CPU Interface SRE (`ICC_SRE_EL1`) | `s3_0_c12_c12_5` | `SRE = 1` (Bit 0; System Register access enabled) | | `SRE`, `DFxB`, `DIB`, `DFB` | `[ ] OK`<br>`[ ] FAULT` | ARMv8-A DDI 0487 §D13.6.14 |
| **C.2** | Priority Mask (`ICC_PMR_EL1`) | `s3_0_c4_c6_0` | Read-only priority mask | | Priority filter threshold (bits [7:0]) | `[ ] OK`<br>`[ ] FAULT` | ARMv8-A DDI 0487 §D13.6.10 |
| **C.3** | CPU Interface Control (`ICC_CTLR_EL1`) | `s3_0_c12_c12_4` | Read-only control bits (`CBPR`, `EOImode`) | | `CBPR`, `EOImode`, `PMHE` | `[ ] OK`<br>`[ ] FAULT` | ARMv8-A DDI 0487 §D13.6.4 |
| **D.1** | Counter Frequency (`CNTFRQ_EL0`) | `cntfrq_el0` | `0x0124F800` (19,200,000 Hz / 19.2 MHz) | | `19200000 Hz` | `[ ] OK`<br>`[ ] FAULT` | `live.dts:2186`, Stage 0b verified |
| **D.2** | Virtual Counter (`CNTVCT_EL0`) | `cntvct_el0` | Monotonically incrementing 64-bit count | | Increments at 19.2 MHz | `[ ] OK`<br>`[ ] FAULT` | ARMv8-A DDI 0487 §D13.11.14 |
| **D.3** | Physical Counter (`CNTPCT_EL0`) | `cntpct_el0` | Monotonically incrementing 64-bit count OR Trapped to EL2 | | If readable, matches CNTVCT offset | `[ ] OK`<br>`[ ] FAULT` | ARMv8-A DDI 0487 §D13.11.10 |
| **D.4** | Kernel Timer Control (`CNTKCTL_EL1`) | `cntkctl_el1` | Controls EL0 timer access | | EL0 access flags | `[ ] OK`<br>`[ ] FAULT` | ARMv8-A DDI 0487 §D13.11.9 |
| **D.5** | Virtual Timer Countdown Test (`CNTV`) | `cntv_tval_el0`, `cntv_ctl_el0` | Initial TVAL 19200; `ISTATUS` asserts in ~19,200 ticks | | Elapsed ticks: ~19,200 - 19,500 | `[ ] OK`<br>`[ ] TIMEOUT` | ARMv8-A DDI 0487 §D13.11.15 |
| **D.6** | Physical Timer Countdown Test (`CNTP`) | `cntp_tval_el0`, `cntp_ctl_el0` | Initial TVAL 19200; `ISTATUS` asserts OR Traps at EL1 | | Elapsed ticks OR FAULT(esr, far) | `[ ] OK`<br>`[ ] FAULT` | `NazgulPkg.dsc.inc:15` (`USE_PHYSICAL_TIMER = 1`) |
| **E.1** | SGI/PPI Set-Enable (`GICR_ISENABLER0`) | `0x17B90100` (Gold 0 SGI_base) | Bit 18 (PPI 18 / CNTP), Bit 19 (PPI 19 / CNTV) | | Bit 18 and Bit 19 enabled status | `[ ] OK`<br>`[ ] FAULT` | `live.dts:2185`, `NazgulPkg.dsc.inc:53`, GICv3 spec §9.5.4 |
| **E.2** | SGI/PPI Group (`GICR_IGROUPR0`) | `0x17B90080` (Gold 0 SGI_base) | Group 0 vs Group 1 configuration for SGIs & PPIs | | Bits 18 & 19 group settings | `[ ] OK`<br>`[ ] FAULT` | GICv3 spec §9.5.2 |
| **E.3** | PPI Configuration (`GICR_ICFGR1`) | `0x17B90C04` (Gold 0 SGI_base) | Level vs Edge trigger configuration for PPIs 16..31 | | Bits [5:4] (PPI 18) and [7:6] (PPI 19) | `[ ] OK`<br>`[ ] FAULT` | `live.dts:2185` (`0xf08` = level), GICv3 spec §9.5.8 |

---

## 2. Telemetry Extraction Instructions

### A. Boot Command (Fastboot)
From host terminal with device in fastboot mode (`Power + Volume Down`):
```bash
fastboot boot shim/out/stage2a-boot-gz-ramdisk.img
```

### B. Visual Verification (Display at `0x9D400000`)
1. Look for blue/white diagnostic screen:
   - `=== STAGE 2A === GICv3 & TIMERS DIAGNOSTIC`
   - `PROBE TARGET: GOLD CORE 0x100 (16KB MMU ON)`
   - `MMIO ATTRIBUTE: DEVICE-nGnRnE (Attr0, 16KB GRANULE)`
   - `STAGE 2A VERDICT: DIAGNOSTIC COMPLETE`
   - `TOTAL PROBES: 0x18 (24 decimal)`
   - `PASSED PROBES: 0x...`
2. Screen will stay lit indefinitely. Take photo for documentation.

### C. Log Extraction (Recovery Pstore)
1. Hold `Power + Volume Up` to reboot phone into TWRP/OrangeFox recovery.
2. In recovery shell or host via ADB:
   ```bash
   adb shell cat /sys/fs/pstore/console-ramoops-0 > stage2a_ramoops.log
   ```
3. Inspect `stage2a_ramoops.log` and paste into Section 3 below.

---

## 3. Raw Hardware Pstore Log Dump (User to Paste)

```text
(Paste contents of /sys/fs/pstore/console-ramoops-0 here)
```

---

*Authored for Xiaomi Redmi Note 7 (`lavender`) bring-up on branch `lavender`.*
