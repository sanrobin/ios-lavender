# lavender documents

Planning and reference documents from the Redmi Note 7 (`lavender`, SDM660) bring-up. The current state and every boot result are in [`../../NOTES.md`](../../NOTES.md); the overview is in the top-level [`README.md`](../../README.md).

| Document | What |
| --- | --- |
| [HARDWARE_MAP.md](HARDWARE_MAP.md) | SDM660 / lavender addresses, clocks, PMIC and peripherals, with sources |
| [BACKUP_CHECKLIST.md](BACKUP_CHECKLIST.md), [backup.ps1](backup.ps1) | Partition backups to take before any testing (kept out of git) |
| [RECOVERY.md](RECOVERY.md), [RECOVERY_EDL.md](RECOVERY_EDL.md) | Getting back to stock Android |
| [PORTING_MAP.md](PORTING_MAP.md), [DIFF_SWEET_TOPAZ.md](DIFF_SWEET_TOPAZ.md), [GAP_ANALYSIS.md](GAP_ANALYSIS.md), [XNU_PATCH_TRIAGE.md](XNU_PATCH_TRIAGE.md) | How the ios-sweet / ios-topaz code maps onto lavender |
| [HACKIOS_COMPARISON.md](HACKIOS_COMPARISON.md) | Comparison with the HackiOS project |
| [FULL_BREAKDOWN.md](FULL_BREAKDOWN.md), [PHASE2_PLAN.md](PHASE2_PLAN.md), [EMMC_DESIGN_PREP.md](EMMC_DESIGN_PREP.md) | Early project plans |
| [STAGE0_RUNBOOK.md](STAGE0_RUNBOOK.md), [STAGE2_PLAN.md](STAGE2_PLAN.md), [STAGE2A_RESULTS_TEMPLATE.md](STAGE2A_RESULTS_TEMPLATE.md), [STAGE3_PLAN.md](STAGE3_PLAN.md) | The stage 0-3 bare-metal diagnostics that came before the XNU loader |

The stage 0-3 diagnostic loaders (`shim/stage*.c`, `shim/start_stage*.S`, `shim/build_stage*.sh`) and the topaz milestone loader (`shim/shim.c`, `mmu.c`, `ufs.c`) were removed from the tree once the XNU loader replaced them. They are in git history: `git show 454200d:shim/stage0.c`, or `git checkout 454200d -- shim/` to get them back.
