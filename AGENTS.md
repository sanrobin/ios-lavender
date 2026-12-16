# Working on ios-sweet

- Read `NOTES.md` before starting; it contains the project goal, hardware facts,
  current blocker, local artifact locations and the next concrete action.
- The user switches agents frequently. Update the active handoff in `NOTES.md`
  after each milestone and before stopping. Record commits, CI run IDs, exact
  build/boot results and unfinished work. Distinguish observations from guesses.
- Commit completed changes. Use `gh` for GitHub Actions kernel builds and logs.
  Local single-file cross-compiles are useful before spending a CI run.
- Device bring-up uses temporary `fastboot boot` images. Preserve the Android
  installation and partition backups. Lavender (2026-12-16): the user wants
  Android kept until iOS is fully functional (dual boot). Internal eMMC is
  read-only for XNU: no writes, no GPT changes, `userdata` is not used for
  iOS. The iOS root goes on the user's 64 GB microSD card (it held a Rufus
  Windows installer; the user agreed to use it, but confirm before the first
  wipe of it). This replaces the 2026-10-15 sweet/topaz approval to use
  `userdata`. Keep bootloaders, recovery, modem, persist and the backups
  intact, and confirm each destructive step with the user before running it.
- Keep device dumps, serial numbers and downloaded Apple artifacts out of git.
