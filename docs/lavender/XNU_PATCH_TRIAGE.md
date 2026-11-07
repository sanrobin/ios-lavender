# Comprehensive XNU Patch Triage & Hardware Constant Audit
**Target Device: Xiaomi Redmi Note 7 (`lavender`, Snapdragon 660 / SDM660)**

> [!NOTE]
> **Documentation Only**: This document establishes the classification and porting roadmap for all 137 patches in `xnu/patches`. No kernel source modifications or builds are performed until designated bring-up gates are cleared.

---
## 1. Executive Summary & Triage Statistics

- **Total Patches Analyzed**: 137
- **`REQUIRED`**: 63 patches (Foundational architecture, pmap, BearSSL crypto, HFS+, AMFI bypass, 4-core SMP, userland LSE atomics, SweetSurface)
- **`REWRITE`**: 20 patches (Board config, eMMC storage replacing UFS, simplefb base 0x9d400000 replacing 0x9c000000, 1080x2340 panel geometry, PM660 SPMI keys, Legacy RPM)
- **`DISABLE`**: 35 patches (Direct MDP hardware scanout 0092+, DSI DCS brightness, Topaz FocalTech touch, WCN3988 modem/WLAN, cpufreq-hw)
- **`OPTIONAL`**: 19 patches (USB networking / live log over UDP, process sampling, execution tracing, mockfs ramdisk root)

---
## 2. Exhaustive Subsystem Patch Classification

### 1. Platform Expert & Early Console

| Patch | Class | Files Touched | Hardware Addresses | Technical Evidence & Lavender Rationale |
|---|---|---|---|---|
| `0003-sweet-framebuffer-serial-console.patch` | **`REQUIRED`** | `pe_serial.c`, `protos.h` | *None* | Redirects pe_serial console to simplefb linear framebuffer memory for visible boot logs. |
| `0010-sweet-early-framebuffer-debug.patch` | **`REWRITE`** | `arm_init.c`, `arm_vm_init.c`, `start.s`, `sweet_early.c`, `sweet_early.h`, `files.arm64`, `debug.c` | `0x9c000000` | Early framebuffer debug before vm_init; hardcoded Sweet base 0x9c000000 must be rewritten to Lavender base 0x9d400000. |
| `0012-sweet-keep-debug-console-after-ttbr0.patch` | **`REWRITE`** | `arm_vm_init.c`, `sweet_early.c`, `sweet_early.h`, `Makefile`, `arm_init.c`, `pe_serial.c` | `0x9c000000` | Preserves early debug console after TTBR0 switch; Sweet base 0x9c000000 must be rewritten to Lavender base 0x9d400000. |
| `0016-sweet-device-tree-platform-expert.patch` | **`REWRITE`** | `KernelConfigTables.cpp`, `files.arm64`, `SweetPlatformExpert.cpp` | *None* | SweetPlatformExpert device tree matching; rename to LavenderPlatformExpert matching compatible xiaomi,lavender. |
| `0043-sweet-console-crash-log.patch` | **`REQUIRED`** | `exception.c`, `kern_exit.c`, `SweetKeyStore.cpp` | *None* | Hooks exception handlers to print register state and crash logs directly to console. |
| `0044-sweet-crash-log-reason.patch` | **`REQUIRED`** | `kern_exit.c` | *None* | Prints Mach-O task exit reasons (SIGABRT/EXC_CRASH) to console to debug daemon crashes. |
| `0047-sweet-persistent-console-log.patch` | **`REWRITE`** | `sweet_ufs.c`, `serial_console.c` | *None* | Flushes console log to persistent storage; rewrite to flush to 4 MB pstore ramoops buffer at 0xa0000000. |
| `0048-sweet-devnull-tee.patch` | **`OPTIONAL`** | `mem.c` | *None* | Tees /dev/null writes to serial console when debug boot-arg is present. |
| `0067-sweet-console-mute.patch` | **`REQUIRED`** | `serial_console.c`, `SweetFramebuffer.cpp` | *None* | Mutes console output via sweetfb_noconsole=1 once SpringBoard GUI takes over. |
| `0095-topaz-wcomb-console-fb.patch` | **`REQUIRED`** | `video_console.c` | *None* | Configures Write-Combined memory attribute for video console framebuffer mapping for fast redraw. |
| `0112-topaz-console-log-filter.patch` | **`OPTIONAL`** | `serial_console.c` | *None* | Filters console logs matching keywords via sweetlog=WORDS boot-arg. |
| `0120-topaz-console-only.patch` | **`REQUIRED`** | `SweetFramebuffer.cpp` | *None* | Keeps console on screen over GUI via sweetfb_console=1 for diagnosing early userspace bringup. |

### 2. GIC (Interrupt Controller)

| Patch | Class | Files Touched | Hardware Addresses | Technical Evidence & Lavender Rationale |
|---|---|---|---|---|
| `0017-sweet-device-tree-virtual-timer-irq.patch` | **`REQUIRED`** | `pe_fiq.c`, `sleh.c`, `protos.h` | *None* | Routes ARM architectural timer PPI interrupt dynamically from device tree virtual-timer-intid property. |

### 3. Architectural Timer

| Patch | Class | Files Touched | Hardware Addresses | Technical Evidence & Lavender Rationale |
|---|---|---|---|---|
| `0017-sweet-device-tree-virtual-timer-irq.patch` | **`REQUIRED`** | `pe_fiq.c`, `sleh.c`, `protos.h` | *None* | Routes ARM architectural timer PPI interrupt dynamically from device tree virtual-timer-intid property. |

### 4. PSCI, SMP & CPU Startup

| Patch | Class | Files Touched | Hardware Addresses | Technical Evidence & Lavender Rationale |
|---|---|---|---|---|
| `0018-sweet-boot-cpu-driver.patch` | **`REWRITE`** | `SweetCPU.cpp`, `KernelConfigTables.cpp`, `files.arm64` | *None* | SweetCPU driver matching CPU DT nodes; adapt to LavenderCPU matching Kryo 260 Gold cores 0x100..0x103. |
| `0065-sweet-smp-psci.patch` | **`REQUIRED`** | `SweetCPU.cpp`, `cpu.c`, `machine_routines.c`, `start.s`, `SWEET.h` | *None* | Implements PSCI CPU_ON_64 (function 0xc4000003, conduit smc) for secondary core bringup. |
| `0078-sweet-smp-8-cores.patch` | **`REWRITE`** | `SWEET.h`, `SweetCPU.cpp`, `machine_routines.c` | *None* | Defines 8-core topology; rewrite for Lavender 4-core SMP running exclusively on Gold cluster 0x100..0x103. |
| `0080-topaz-cpu-topology-skip-sweet-hw.patch` | **`REWRITE`** | `sweet_ufs.c`, `SweetCPU.cpp`, `SWEET.h` | `0xa600000` | Topaz CPU topology adaptation; rewrite topology tables and MPIDR matching for Lavender Kryo 260 Gold cores. |
| `0082-topaz-boot-on-gold-cpu.patch` | **`REQUIRED`** | `SweetCPU.cpp` | *None* | Enforces booting XNU on Gold core 0x100 and parking Silver core 0 due to lack of 16 KB granule. |
| `0094-topaz-cpufreq-max.patch` | **`DISABLE`** | `files`, `sweet_cpufreq.c`, `SweetBattery.cpp` | `0xf523000` | SM6225 cpufreq-hw MMIO scaling at 0x0f523000; SDM660 uses legacy RPM/CPR3, not compatible. |

### 5. 16 KB Granule, Memory Management & ARMv8.0 Architecture

| Patch | Class | Files Touched | Hardware Addresses | Technical Evidence & Lavender Rationale |
|---|---|---|---|---|
| `0004-sweet-machine-config.patch` | **`REWRITE`** | `MakeInc.def`, `proc_reg.h`, `sleh.c`, `start.s`, `pe_fiq.c`, `Makefile`, `SWEET.h`, `board_config.h` | *None* | Defines board machine configuration and proc registers; rewrite SWEET macros to LAVENDER memory bounds. |
| `0005-non-pac-build-fixes.patch` | **`REQUIRED`** | `pmap.h` | *None* | Fixes open-source pmap compilation for non-PAC ARMv8.0/v8.2 CPUs lacking pointer authentication. |
| `0006-sweet-master-config-open-source-asm-pmap.patch` | **`REWRITE`** | `MASTER.arm64.sweet` | *None* | MASTER kernel configuration for asm pmap; rewrite MASTER.arm64.sweet to MASTER.arm64.lavender. |
| `0008-sweet-fill-closed-lib-gaps-kpc-stub.patch` | **`REQUIRED`** | `MASTER.arm64.sweet`, `pmap.c`, `pmap_misc.c`, `amcc_rorgn_common.c`, `amcc_rorgn_ppl.c`, `caches_asm.s`, `kpc.c`, `machine_routines.c`, `start.s` | *None* | Provides stubs for closed-source Apple PPL, AMCC, and KPC performance counter functions. |
| `0011-sweet-physmap-alignment-padding.patch` | **`REQUIRED`** | `arm_vm_init.c` | *None* | Adds alignment padding to physmap to avoid translation faults during early VM bootstrap. |
| `0081-topaz-armv8.0-no-lse-no-pan.patch` | **`REQUIRED`** | `MakeInc.def`, `commpage_asm.s`, `machine_routines_asm.s`, `sleh.c`, `SWEET.h` | `0x08a07c00` | Compiles for Cortex-A53, replaces CASA with LDAXR/STXR, and adds userland LSE atomic emulation in sleh.c. |

### 6. Ramdisk, Boot-Args & Filesystem Root

| Patch | Class | Files Touched | Hardware Addresses | Technical Evidence & Lavender Rationale |
|---|---|---|---|---|
| `0021-sweet-mockfs-ramdisk-root.patch` | **`OPTIONAL`** | `MASTER.arm64.sweet`, `mockfs_fsnode.c`, `IOService.cpp` | *None* | Enables MockFS ramdisk root filesystem support for ramdisk-only testing. |
| `0022-sweet-ramdisk-root-without-iomedia.patch` | **`OPTIONAL`** | `IOService.cpp` | *None* | Allows MockFS ramdisk root mounting without requiring IOMedia driver registration. |
| `0024-sweet-mockfs-virtual-ramdisk-io.patch` | **`OPTIONAL`** | `mockfs_vfsops.c`, `mockfs_fsnode.c` | *None* | Implements virtual ramdisk block I/O operations for MockFS. |
| `0026-sweet-builtin-hfs.patch` | **`REQUIRED`** | `MASTER`, `MASTER.arm64.sweet`, `files`, `Makefile.template`, `bsd_init.c`, `mockfs_vfsops.c`, `sweet_hfs_compat.h`, `sweet_hfs_iokit.c` | *None* | Compiles built-in open-source HFS+ filesystem driver into kernel for booting from HFS+ partition. |
| `0029-sweet-unsealed-root-volume.patch` | **`REQUIRED`** | `bsd_init.c` | *None* | Allows booting from unsealed root filesystem volume without requiring APFS cryptographic seal. |
| `0031-sweet-read-write-root.patch` | **`REQUIRED`** | `vfs_subr.c`, `hfs_vfsutils.c` | *None* | Enables read-write root filesystem mounting needed for persistent state and preferences. |
| `0037-sweet-config-bindfs.patch` | **`REQUIRED`** | `MASTER.arm64.sweet` | *None* | Enables bindfs support in kernel configuration for iOS sandbox directory binding. |
| `0041-sweet-hfs-link-notes.patch` | **`REQUIRED`** | `hfs_catalog.c` | *None* | Fixes HFS+ catalog hardlink lookup semantics to prevent daemon launch failures. |
| `0052-sweet-hfs-rename-swap.patch` | **`REQUIRED`** | `kpi_vfs.c` | *None* | Implements exchange/swap rename semantics required by CoreData on HFS+. |
| `0070-sweet-pid-hibernate.patch` | **`REQUIRED`** | `syscalls.master`, `vm_unix.c` | *None* | Implements missing pid_hibernate syscall (435) to prevent SpringBoard SIGSYS crashes on app exit. |

### 7. UFS Storage (To be Replaced by eMMC)

| Patch | Class | Files Touched | Hardware Addresses | Technical Evidence & Lavender Rationale |
|---|---|---|---|---|
| `0028-sweet-ufs-root-device.patch` | **`REWRITE`** | `files`, `IOKitBSDInit.cpp`, `sweet_ufs.c` | *None* | Initial UFS block driver; must be replaced by lavender_emmc.c SDHCI driver for eMMC root mount. |
| `0030-sweet-ufs-writes.patch` | **`REWRITE`** | `sweet_ufs.c` | *None* | UFS write enablement; rewrite as strictly write-fenced eMMC userdata partition write path. |
| `0034-sweet-ufs-dma-above-4g.patch` | **`REWRITE`** | `sweet_ufs.c` | *None* | UFS 64-bit DMA bounce buffer logic; adapt to SDHCI ADMA2 32/64-bit descriptor chains. |
| `0069-sweet-ufs-faster.patch` | **`REWRITE`** | `sweet_ufs.c` | *None* | UFS transaction speed optimizations; adapt to SDHCI clock and block transfer routines. |
| `0088-topaz-gpt-watchdog.patch` | **`REWRITE`** | `sweet_ufs.c` | *None* | GPT watchdog thread monitoring LUN0; rewrite to monitor eMMC primary and backup GPT CRCs. |

### 8. Display Subsystem (0092 & Direct MDP Scanout Disabled for Lavender)

| Patch | Class | Files Touched | Hardware Addresses | Technical Evidence & Lavender Rationale |
|---|---|---|---|---|
| `0046-sweet-iosurface-iomfb.patch` | **`REQUIRED`** | `files.arm64`, `KernelConfigTables.cpp`, `SweetPlatformExpert.cpp`, `SweetSurface.h`, `SweetSurface.cpp`, `SweetFramebuffer.cpp` | *None* | Basic SweetSurface and SweetFramebuffer driver implementing IOMobileFramebuffer user client. |
| `0056-sweet-fb-throttled-present.patch` | **`REQUIRED`** | `SweetFramebuffer.cpp` | *None* | Throttles frame presentation to 30/60 Hz to prevent userland render loops from starving CPU. |
| `0061-sweet-iphone-x-display-size.patch` | **`REWRITE`** | `SweetFramebuffer.cpp`, `SweetHID.cpp` | *None* | Presents 1125x2436 iPhone X canvas; adapt crop centering for Lavender 1080x2340 physical panel. |
| `0068-sweet-surface-lookup-cached.patch` | **`REQUIRED`** | `SweetSurface.cpp` | *None* | Returns base -1 for already-mapped surfaces to resolve backboardd snapshot assertion crash. |
| `0079-sweet-display-power.patch` | **`REQUIRED`** | `SweetFramebuffer.cpp` | *None* | Handles display power state transitions to keep panel lit when lock screen activates. |
| `0085-topaz-fb-stayon.patch` | **`REQUIRED`** | `SweetFramebuffer.cpp` | *None* | Prevents display driver from powering down framebuffer during early userspace handoff. |
| `0092-topaz-direct-mdp-scanout.patch` | **`DISABLE`** | `SweetFramebuffer.cpp`, `SweetSurface.cpp`, `SweetSurface.h` | `0x05e02000`, `0x05e05000`, `0xb0000000` | Direct MDP scanout plane configuration (0x05e02000); disabled for lavender in favor of simplefb CPU blit. |
| `0093-topaz-scanout-contiguous-ram.patch` | **`DISABLE`** | `SweetSurface.cpp` | `0xb0000000` | Allocates scanout surfaces from contiguous physical RAM for MDP; disabled for lavender. |
| `0096-topaz-smooth-fade.patch` | **`DISABLE`** | `SweetFramebuffer.cpp` | *None* | Smooth display-off fade animation tied to hardware scanout; disabled for lavender. |
| `0097-topaz-unified-console-scanout.patch` | **`DISABLE`** | `SweetFramebuffer.cpp`, `video_console.c` | *None* | Shadow frame unified scanout tied to hardware planes; disabled for lavender. |
| `0098-topaz-intf1-refresh-diag.patch` | **`DISABLE`** | `SweetFramebuffer.cpp` | `0x05e02000`, `0x05e05000`, `0x05e6b000`, `0x5e01000` | DPU INTF1 refresh timing diagnostics (0x05e6b000); disabled for lavender. |
| `0099-topaz-surface-inuse-console-batch.patch` | **`OPTIONAL`** | `SweetFramebuffer.cpp`, `video_console.c` | *None* | Tracks surface in-use state and batches console flushes. |
| `0100-topaz-double-buffer-kernel-frames.patch` | **`DISABLE`** | `SweetFramebuffer.cpp`, `video_console.c` | *None* | Double-buffered kernel frames for hardware flip; disabled for lavender. |
| `0101-topaz-real-dcache-flush.patch` | **`REQUIRED`** | `caches.c` | *None* | Overrides Apple coherent-I/O no-op cache operations with real dc civac cache clean for display. |
| `0102-topaz-copy-and-flip.patch` | **`DISABLE`** | `SweetFramebuffer.cpp`, `video_console.c` | *None* | Console copy under putc lock and frame flip for hardware scanout; disabled for lavender. |
| `0103-topaz-copy-path-back-buffer.patch` | **`DISABLE`** | `SweetFramebuffer.cpp` | *None* | Multi-layer frame compositing in back buffer for hardware scanout; disabled for lavender. |
| `0104-topaz-dsi-brightness.patch` | **`DISABLE`** | `SweetFramebuffer.cpp` | `0x05e02000`, `0x05e05000`, `0x05e6b000`, `0x05e94000`, `0x5e01000` | Panel brightness control over DSI DCS registers (0x05e94000); disabled for simplefb. |
| `0105-topaz-applearmbacklight.patch` | **`DISABLE`** | `SweetFramebuffer.cpp` | `0x05e6b000`, `0x5e01000` | AppleARMBacklight service interfacing with DSI hardware; disabled for lavender. |
| `0106-topaz-dcs-display-onoff.patch` | **`DISABLE`** | `SweetFramebuffer.cpp` | *None* | DSI DCS display on/off commands; disabled for lavender. |
| `0107-topaz-local-dcache-clean.patch` | **`REQUIRED`** | `SweetFramebuffer.cpp`, `caches.c`, `video_console.c` | *None* | Display-specific cache clean operations for CPU-blitted frame updates. |
| `0110-topaz-backlight-optin.patch` | **`DISABLE`** | `SweetFramebuffer.cpp` | *None* | Backlight opt-in boot-arg sweetbl=1; disabled for simplefb. |
| `0111-topaz-real-dcache-ops.patch` | **`REQUIRED`** | `caches.c` | *None* | Real dcache operations for display memory ranges to avoid rendering artifacts. |
| `0114-topaz-iphonex-canvas-aligned.patch` | **`REWRITE`** | `SweetFramebuffer.cpp`, `SweetHID.cpp` | *None* | Re-centers iPhone X canvas (1125x2436); adapt centering math to 1080x2340 panel. |
| `0127-topaz-sweetbusy.patch` | **`OPTIONAL`** | `SweetBusy.cpp`, `SweetFramebuffer.cpp`, `files.arm64` | *None* | Logs IOServices blocking IOKit quiesce via sweetbusy=N boot-arg. |
| `0131-topaz-sweetsurface-no-zero-clients.patch` | **`REQUIRED`** | `SweetSurface.cpp` | *None* | Refuses SweetSurface calls answering with zero clients to prevent userland crashes. |
| `0132-topaz-sweetsurface-wrap-client.patch` | **`REQUIRED`** | `SweetSurface.cpp`, `SweetSurface.h` | *None* | Wraps client memory allocations into IOSurface objects for QuartzCore/CoreAnimation. |
| `0133-topaz-sweetsurface-values.patch` | **`REQUIRED`** | `SweetSurface.cpp`, `SweetSurface.h` | *None* | Preserves surface properties (values 9/10/11) required by CoreAnimation compositor. |
| `0134-topaz-sweetsurface-client-address.patch` | **`REQUIRED`** | `SweetSurface.cpp` | *None* | Allows IOSurfaceAddress to create surfaces from userland virtual memory addresses. |
| `0135-topaz-sweetsurface-detach-allocsize.patch` | **`REQUIRED`** | `SweetSurface.cpp` | *None* | Fixes trap 4 deallocation size calculation in SweetSurface. |
| `0136-topaz-sweetsurface-detach-views.patch` | **`REQUIRED`** | `SweetSurface.cpp` | *None* | Detaches task views cleanly on surface destruction to prevent memory corruption. |
| `0137-topaz-sweetsurface-zombie-state.patch` | **`REQUIRED`** | `SweetSurface.cpp` | *None* | Preserves state page of last 256 destroyed surfaces to avoid dangling pointer kernel panics. |
| `0138-topaz-empty-ioacceleratores.patch` | **`REQUIRED`** | `SweetFramebuffer.cpp` | `0x05e6b000`, `0x5e01000` | Publishes empty IOAcceleratorES service so QuartzCore does not hang for 30s searching for GPU. |
| `0139-topaz-sweetsurface-publish-client-address.patch` | **`REQUIRED`** | `SweetSurface.cpp` | *None* | Publishes client memory addresses in SweetSurface registry for software OpenGL renderers. |

### 9. Touchscreen Drivers

| Patch | Class | Files Touched | Hardware Addresses | Technical Evidence & Lavender Rationale |
|---|---|---|---|---|
| `0060-sweet-keys-touch-drivers.patch` | **`REWRITE`** | `files`, `sweet_ufs.c`, `sweet_keys.c`, `sweet_touch.c` | *None* | Early touch driver over GENI I2C; rewrite for Shenchao NT36672A panel over BLSP QUP I2C. |
| `0063-sweet-goodix-geni-packing.patch` | **`DISABLE`** | `sweet_touch.c` | *None* | Goodix GT9896 GENI FIFO packing fix; not applicable to Lavender touch controller. |
| `0071-sweet-touch-edge.patch` | **`REQUIRED`** | `SweetHID.cpp` | *None* | Injects kIOHIDDigitizerEventFromEdgeTip for edge touches (essential for iPhone X home swipe gesture). |
| `0083-topaz-touch-ft5452.patch` | **`DISABLE`** | `sweet_touch.c`, `sweet_ufs.c` | `0xa600000` | Topaz FocalTech FT5452 driver on QUP0 SE2; not applicable to Lavender Shenchao panel. |
| `0084-topaz-touch-diag-panic.patch` | **`DISABLE`** | `sweet_touch.c` | *None* | Diagnostic panics on FocalTech touch probe failure; disabled for lavender. |
| `0086-topaz-touch-ft-parser-stats.patch` | **`DISABLE`** | `sweet_touch.c` | *None* | FocalTech packet parser; not applicable to Lavender. |
| `0087-topaz-touch-rcg-fix-keys.patch` | **`DISABLE`** | `sweet_keys.c`, `sweet_touch.c`, `sweet_ufs.c` | `0xa600000` | Fixes QUP0 RCG clock offset (0x1f3a8) for Topaz; not applicable to Lavender BLSP. |
| `0089-topaz-touch-ft-diag.patch` | **`DISABLE`** | `sweet_touch.c` | *None* | FocalTech diagnostic register logging; disabled for lavender. |
| `0090-topaz-touch-ff-frame-release.patch` | **`DISABLE`** | `sweet_touch.c` | *None* | FocalTech 0xff release frame workaround; disabled for lavender. |

### 10. Wi-Fi & Baseband Modem

| Patch | Class | Files Touched | Hardware Addresses | Technical Evidence & Lavender Rationale |
|---|---|---|---|---|
| `0113-topaz-modem-pas-boot.patch` | **`DISABLE`** | `SweetFramebuffer.cpp`, `TopazModem.cpp`, `files.arm64` | `0x4ab00000`, `0x90000000` | TopazModem TrustZone PAS boot; modem is out of scope for Lavender early bringup. |
| `0115-topaz-modem-fw-from-modem-a.patch` | **`DISABLE`** | `sweet_ufs.c`, `TopazModem.cpp` | `0x0030dad4`, `0x0858b3a0`, `0x161303ae`, `0x1e475201`, `0x4001a993`, `0x444b4456`, `0x4955000`, `0x49cd000`, `0x49e5000`, `0x49e9000`, `0x49ed000`, `0x4a6d000`, `0x916bcc13`, `0x93a2467e`, `0x959b6a58`, `0xaacde80c`, `0xbf85c65c`, `0xc8344d45`, `0xd2182ca7`, `0xd902be24`, `0xda7bfa33`, `0xf3637bd9` | Loads modem firmware from stock modem_a partition; disabled for Lavender. |
| `0116-topaz-modem-pas-supported-info.patch` | **`DISABLE`** | `TopazModem.cpp` | *None* | PAS capability check; disabled for Lavender. |
| `0117-topaz-modem-split-hash.patch` | **`DISABLE`** | `TopazModem.cpp` | *None* | Modem ELF hash parsing; disabled for Lavender. |
| `0118-topaz-modem-glink-qrtr.patch` | **`DISABLE`** | `TopazModem.cpp` | *None* | GLINK over SMEM and QRTR router protocols; disabled for Lavender. |
| `0119-topaz-modem-early-log.patch` | **`DISABLE`** | `TopazModem.cpp` | *None* | Modem service arrival logging; disabled for Lavender. |
| `0121-topaz-modem-host-services.patch` | **`DISABLE`** | `TopazModem.cpp` | `0x4955000`, `0x49cd000`, `0x49e5000`, `0x49e9000`, `0x49ed000`, `0x4a6d000`, `0x4a71000`, `0x4a75000`, `0x4a79000`, `0x4ac9000`, `0x4acd000`, `0x4ad1000`, `0x4ad5000`, `0x4ad9000`, `0x4ae5000`, `0x4ae9000`, `0x4aed000`, `0x4af1000`, `0x4af9000`, `0x4afd000`, `0x4b01000`, `0x4b05000`, `0x4b09000`, `0x4b0d000`, `0x4b11000`, `0x4b15000`, `0x4b19000`, `0x4b5d000`, `0x4b61000`, `0x4ccd000`, `0x4cd1000`, `0x4cd5000`, `0x4ce1000`, `0x4ce5000`, `0x4ce9000`, `0x4ced000`, `0x4d3d000`, `0x4d41000`, `0x4ead000`, `0x4eb1000`, `0x4eb5000`, `0x4ecd000`, `0x4ed1000`, `0x4ed5000`, `0x4ed9000`, `0x4ee9000`, `0x4eed000`, `0x4ef1000`, `0x4ef5000`, `0x4ef9000`, `0x4efd000`, `0x4f01000`, `0x4f05000`, `0x4f09000`, `0x4f11000`, `0x4f15000`, `0x4f19000`, `0x4f1d000`, `0x4f21000`, `0x4f25000`, `0x4f29000`, `0x5309000`, `0x5335000`, `0x5341000`, `0x5351000`, `0x5359000`, `0x535d000`, `0x5361000`, `0x537d000`, `0x5395000`, `0x53ad000`, `0x53c1000`, `0x53d9000`, `0x53f1000`, `0x5409000`, `0x5421000`, `0x5439000`, `0x544d000`, `0x5469000`, `0x5481000`, `0x5499000`, `0x54ad000`, `0x54c1000`, `0x54d9000`, `0x54ed000`, `0x5501000`, `0x5515000`, `0x552d000`, `0x5545000`, `0x555d000`, `0x5575000`, `0x5589000`, `0x559d000`, `0x55b5000`, `0x55cd000`, `0x55e5000`, `0x5601000`, `0x5615000`, `0x5629000`, `0x563d000`, `0x5651000`, `0x5665000`, `0x567d000`, `0x5691000`, `0x56a5000`, `0x56c1000`, `0x56d9000`, `0x56f1000`, `0x5711000`, `0x5725000`, `0x573d000`, `0x5749000`, `0x575d000`, `0x5769000`, `0x5775000`, `0x5789000`, `0x579d000`, `0x57a9000`, `0x57b5000`, `0x57c9000`, `0x57d9000`, `0x57f1000`, `0x580d000`, `0x5819000`, `0x582d000`, `0x5841000`, `0x5851000`, `0x5861000`, `0x5871000`, `0x5889000`, `0x58a1000`, `0x58ad000`, `0x58c5000`, `0x58dd000`, `0x58f5000`, `0x590d000`, `0x5921000`, `0x5931000`, `0x5945000`, `0x5955000`, `0x5965000`, `0x5975000`, `0x5985000`, `0x599d000`, `0x59b1000`, `0x59c9000`, `0x59d9000`, `0x59f1000`, `0x5a09000`, `0x5a25000`, `0x5a39000`, `0x5a4d000`, `0x5a61000`, `0x5a75000`, `0x5a89000`, `0x5a99000`, `0x5aad000`, `0x5ac1000`, `0x5ad9000`, `0x5ae9000`, `0x5afd000`, `0x5b19000`, `0x5b31000`, `0x5b45000`, `0x5b55000`, `0x5b69000`, `0x5b85000`, `0x5b9d000`, `0x5bad000`, `0x5bc1000`, `0x5bd9000`, `0x5be9000`, `0x5c01000`, `0x5c1d000`, `0x5c35000`, `0x5c4d000`, `0x5c5d000`, `0x5c6d000`, `0x5c7d000`, `0x5c91000`, `0x5ca5000`, `0x5cbd000`, `0x5cd5000`, `0x5cf1000`, `0x5d0d000`, `0x5d25000`, `0x5d3d000`, `0x5d55000`, `0x5d71000`, `0x5d89000`, `0x5d9d000`, `0x5db9000`, `0x5dc9000`, `0x5ddd000`, `0x5df5000`, `0x5e09000`, `0x5e1d000`, `0x5e39000`, `0x5e4d000`, `0x5e61000`, `0x5e7d000`, `0x5e95000`, `0x5ea5000`, `0x5eb5000`, `0x5ec9000`, `0x5edd000`, `0x5ee9000`, `0x5ef9000`, `0x5f0d000`, `0x5f1d000`, `0x5f31000`, `0x5f45000`, `0x5f59000`, `0x5f6d000`, `0x5f89000`, `0x5f9d000`, `0x5fb9000`, `0x5fcd000`, `0x5fe1000`, `0x5ff9000` | Modem host services pd-mapper, tftp, and rmtfs; disabled for Lavender. |
| `0122-topaz-modem-wlfw.patch` | **`DISABLE`** | `TopazModem.cpp` | *None* | WLFW QMI handshake for WCN3988; disabled for Lavender. |
| `0123-topaz-wlan-scan.patch` | **`DISABLE`** | `TopazModem.cpp` | *None* | WLAN SMMU identity and scan logic; disabled for Lavender. |
| `0124-topaz-wlfw-restart-cap-retry.patch` | **`DISABLE`** | `TopazModem.cpp` | *None* | WLFW restart capability retry logic; disabled for Lavender. |
| `0125-topaz-wlan-htt.patch` | **`DISABLE`** | `TopazModem.cpp` | *None* | WLAN HTT data ring buffer setup; disabled for Lavender. |
| `0126-topaz-wlan-api.patch` | **`DISABLE`** | `TopazModem.cpp` | *None* | WLAN radio control API; disabled for Lavender. |
| `0129-topaz-wlan-station.patch` | **`DISABLE`** | `TopazModem.cpp` | `0x10325476`, `0x5a827999`, `0x98badcfe` | 802.11 station association and WPA2-PSK 4-way handshake; disabled for Lavender. |
| `0130-topaz-wlan-join-pmk.patch` | **`DISABLE`** | `TopazModem.cpp` | *None* | WLAN join via ready PMK; disabled for Lavender. |

### 11. PMIC, Hardware Keys & Battery

| Patch | Class | Files Touched | Hardware Addresses | Technical Evidence & Lavender Rationale |
|---|---|---|---|---|
| `0058-sweet-hid-event-services.patch` | **`REQUIRED`** | `files.arm64`, `KernelConfigTables.cpp`, `AppleHIDUsageTables.h`, `IOGraphicsTypes.h`, `IOHIDDebug.h`, `IOHIDDeviceKeys.h`, `IOHIDDeviceTypes.h`, `IOHIDEvent.cpp`, `IOHIDEvent.h`, `IOHIDEventData.h`, `IOHIDEventFieldDefs.h`, `IOHIDEventMacroDefs.h`, `IOHIDEventService.h`, `IOHIDEventServiceKeys.h`, `IOHIDEventServiceKeys_Private.h`, `IOHIDEventServiceQueue.cpp`, `IOHIDEventServiceQueue.h`, `IOHIDEventServiceTypes.h`, `IOHIDEventServiceUserClient.cpp`, `IOHIDEventServiceUserClient.h`, `IOHIDEventStructDefs.h`, `IOHIDEventTypes.h`, `IOHIDFamilyTrace.h`, `IOHIDKeys.h`, `IOHIDParameter.h`, `IOHIDPrivateKeys.h`, `IOHIDProperties.h`, `IOHIDShared.h`, `IOHIDTypes.h`, `IOHIDUsageTables.h`, `IOLLEvent.h`, `SweetHID.cpp`, `ev_keymap.h` | `0x00000003`, `0x00000004`, `0x00000008`, `0x00000010`, `0x00000020`, `0x00000040`, `0x00000080`, `0x00000100`, `0x00002000`, `0x00010000`, `0x00020000`, `0x00040000`, `0x00080000`, `0x00100000`, `0x00200000`, `0x00400000`, `0x00800000`, `0x01000000`, `0x5230000`, `0x5230010`, `0x5230020`, `0x5230030`, `0x5230040`, `0x5230050`, `0x5230060`, `0x5230070`, `0x5230080`, `0xf0000000` | IOHIDEventServiceUserClient implementation for physical button events (Power, Vol+, Vol-). |
| `0062-sweet-touch-power-battery.patch` | **`REWRITE`** | `files`, `sweet_touch.c`, `files.arm64`, `KernelConfigTables.cpp`, `sweet_rpmh.c`, `sweet_spmi.c`, `sweet_spmi.h`, `SweetBattery.cpp` | *None* | Sweet SPMI observer and RPMh votes; rewrite for Lavender PM660 SPMI and Legacy RPM at 0x00778000. |
| `0091-topaz-battery-gauge-charger.patch` | **`DISABLE`** | `files`, `sweet_i2c1.c`, `SweetBattery.cpp` | *None* | Topaz SM5602 battery gauge driver on QUP0; disabled for Lavender (uses PM660 gauge). |

### 12. USB (DWC3 & CDC-ECM)

| Patch | Class | Files Touched | Hardware Addresses | Technical Evidence & Lavender Rationale |
|---|---|---|---|---|
| `0072-sweet-usb-probe.patch` | **`REWRITE`** | `files`, `sweet_ufs.c`, `sweet_usb.c` | `0x00000400`, `0x0000d000`, `0x00090000`, `0x00100000`, `0x088e2000`, `0x0a600000` | DWC3 controller probe; update Sweet base 0x0a600000 to Lavender USB3 base 0x0a800000. |
| `0073-sweet-usb-device-ep0.patch` | **`OPTIONAL`** | `sweet_usb.c` | `0x00090000`, `0x00100000` | DWC3 ep0 control transfer state machine for USB high-speed device mode. |
| `0074-sweet-usb-vbus-override.patch` | **`REWRITE`** | `sweet_usb.c` | `0x0a6f8800` | QSCRATCH VBUS session override; adapt to Lavender USB wrapper registers at 0x0a8f8800. |
| `0075-sweet-usb-ecm.patch` | **`OPTIONAL`** | `sweet_usb.c` | `0xc0a80702`, `0xc0a807ff`, `0xffffff00` | CDC-ECM USB ethernet function providing ue0 network interface with IP 192.168.7.2. |
| `0076-sweet-usb-rx-mbuf.patch` | **`OPTIONAL`** | `sweet_usb.c` | *None* | Fixes receive mbuf allocation panic in CDC-ECM driver. |
| `0077-sweet-usb-live-log.patch` | **`OPTIONAL`** | `sweet_ufs.c`, `sweet_usb.c` | `0xc0a80701` | UDP streaming of live kernel console over USB ethernet to 192.168.7.1:5140. |

### 13. Core Kernel, Crypto, AMFI & Userspace Compatibility (Anything Else)

| Patch | Class | Files Touched | Hardware Addresses | Technical Evidence & Lavender Rationale |
|---|---|---|---|---|
| `0001-new-clang-drop-removed-auto-var-init-flag.patch` | **`REQUIRED`** | `MakeInc.def` | *None* | Drops removed auto-var-init clang compiler flag for modern toolchain compatibility. |
| `0002-new-clang-backport-UIO_STACKBUF.patch` | **`REQUIRED`** | `decmpfs.c`, `kpi_socket.c`, `sys_generic.c`, `uipc_syscalls.c`, `nfs_serv.c`, `uio_internal.h`, `vfs_attrlist.c`, `vfs_lookup.c`, `vfs_quota.c`, `vfs_subr.c`, `vfs_syscalls.c`, `vfs_vnops.c`, `mac_vfs_subr.c` | *None* | Backports UIO_STACKBUF definition for clang compiler compatibility across BSD subsystems. |
| `0007-sweet-stub-apple-internal-headers.patch` | **`REQUIRED`** | `MASTER.arm64.sweet`, `sart.h`, `uat.h`, `tunables.s`, `task.c` | *None* | Stubs proprietary Apple internal headers (SART, UAT) to allow compiling open-source XNU. |
| `0009-sweet-drop-apple-soc-only-exports.patch` | **`REQUIRED`** | `Private.arm64.exports`, `Private.exports` | *None* | Drops proprietary Apple SoC exports from symbol export tables. |
| `0013-sweet-kmem-rng-without-corecrypto.patch` | **`REQUIRED`** | `vm_kern.c` | *None* | Provides PRNG implementation during early kmem initialization without CoreCrypto. |
| `0014-sweet-kernel-hmac-prng.patch` | **`REQUIRED`** | `prng_random.c`, `entropy.c` | *None* | Implements kernel HMAC-PRNG entropy source for general cryptographic needs. |
| `0015-sweet-unavailable-trust-cache-runtime.patch` | **`REQUIRED`** | `kern_trustcache.c` | *None* | Permits runtime execution without requiring Apple TrustCache signature database. |
| `0019-sweet-builtin-pthread.patch` | **`REQUIRED`** | `files`, `Makefile.template`, `pthread_internal.h`, `sweet_pthread_compat.h`, `sweet_pthread_init.c`, `sweet_pthread_support.c`, `sweet_pthread_synch.c` | *None* | Implements in-kernel POSIX thread synchronization and support for libsystem_pthread. |
| `0020-sweet-portable-aes-cbc.patch` | **`REQUIRED`** | `corecrypto_aes.c`, `files`, `Makefile.template`, `sweet_aes.c`, `sweet_aes_ct.c`, `sweet_aes_ct_enc.c`, `sweet_aes_ct_dec.c`, `sweet_aes_ct_cbcenc.c`, `sweet_aes_ct_cbcdec.c` | *None* | Integrates BearSSL constant-time AES-CBC implementation into libkern. |
| `0023-sweet-builtin-sha256-for-libkern.patch` | **`REQUIRED`** | `corecrypto_sha2.c` | *None* | Integrates BearSSL SHA256 implementation into libkern. |
| `0025-sweet-builtin-amfi-no-entitlements.patch` | **`REQUIRED`** | `files`, `sweet_amfi.c` | *None* | Relaxes AppleMobileFileIntegrity (AMFI) enforcement for binaries lacking Apple signatures. |
| `0027-sweet-bearssl-md5.patch` | **`REQUIRED`** | `files`, `Makefile.template`, `corecrypto_md5.c`, `sweet_md5.c`, `sweet_dec32le.c`, `sweet_enc32le.c` | *None* | Integrates BearSSL MD5 implementation into libkern. |
| `0032-sweet-bearssl-sha1.patch` | **`REQUIRED`** | `files`, `Makefile.template`, `corecrypto_sha1.c`, `sweet_sha1.c`, `sweet_dec32be.c`, `sweet_enc32be.c` | *None* | Integrates BearSSL SHA1 implementation into libkern. |
| `0033-sweet-bearssl-sha384-sha512.patch` | **`REQUIRED`** | `files`, `Makefile.template`, `corecrypto_sha2.c`, `sweet_sha2big.c`, `sweet_dec64be.c`, `sweet_enc64be.c` | *None* | Integrates BearSSL SHA384 and SHA512 implementations into libkern. |
| `0035-sweet-amfi-entitlements-platform-binaries.patch` | **`REQUIRED`** | `bsd_init.c`, `sweet_amfi.c`, `files.arm64`, `SweetEntitlements.cpp` | *None* | Grants platform binary credentials to iOS userspace binaries to bypass task_for_pid checks. |
| `0036-sweet-amfi-cs-signed.patch` | **`REQUIRED`** | `sweet_amfi.c` | *None* | Forces CS_SIGNED flag on processes to satisfy launchd code signature requirements. |
| `0038-sweet-applekeystore.patch` | **`REQUIRED`** | `files.arm64`, `KernelConfigTables.cpp`, `SweetKeyStore.cpp` | *None* | Provides dummy AppleKeyStore service allowing systembag decryption without SEP. |
| `0039-sweet-coredump-default-off.patch` | **`REQUIRED`** | `kern_core.c` | *None* | Disables automatic core dump generation on crashes to prevent filling disk. |
| `0040-sweet-iowatchdog.patch` | **`REQUIRED`** | `files.arm64`, `KernelConfigTables.cpp`, `SweetWatchdog.cpp` | *None* | Provides dummy IOWatchDog driver preventing kernel panics from missing PMU watchdog. |
| `0042-sweet-short-exec-log.patch` | **`OPTIONAL`** | `kern_exec.c` | *None* | Logs process execution events to console for debugging. |
| `0045-sweet-iowatchdog-pmu-primary.patch` | **`REQUIRED`** | `SweetWatchdog.cpp` | *None* | Prevents watchdogd daemon from crashing when PMU is absent. |
| `0049-sweet-iokit-trace.patch` | **`OPTIONAL`** | `IOUserClient.cpp` | *None* | Enables tracing of IOKit user client calls. |
| `0050-sweet-sandbox-policy.patch` | **`REQUIRED`** | `sweet_amfi.c` | *None* | Relaxes sandbox MAC policy hooks to allow processes to access HFS+ paths. |
| `0051-sweet-crash-heap-strings.patch` | **`OPTIONAL`** | `exception.c` | *None* | Dumps heap strings during userland exceptions for diagnostic crash reports. |
| `0053-sweet-crash-scan-springboard.patch` | **`OPTIONAL`** | `exception.c` | *None* | Enables specific crash scanning for SpringBoard launch failures. |
| `0054-sweet-process-sampler.patch` | **`OPTIONAL`** | `files`, `sweet_ufs.c`, `exception.c`, `IOUserClient.cpp`, `SweetFramebuffer.cpp`, `sweet_sample.c` | *None* | Implements sweetsample kernel thread sampler for hung processes via boot-arg. |
| `0055-sweet-aks-ext-state-sampler-depth.patch` | **`OPTIONAL`** | `SweetKeyStore.cpp`, `exception.c`, `sweet_sample.c` | *None* | Extends AppleKeyStore state sampling depth. |
| `0057-sweet-no-ext-resolver.patch` | **`REQUIRED`** | `MASTER.arm64.sweet` | *None* | Disables external dyld resolver to avoid shared cache mapping panics. |
| `0059-sweet-iphone-identity.patch` | **`REQUIRED`** | `kern_mib.c`, `SweetPlatformExpert.cpp` | *None* | Sets hw.machine = iPhone10,3 and hw.product = D22AP to match iPhone X userspace. |
| `0064-sweet-priv-work-interval.patch` | **`REQUIRED`** | `sweet_amfi.c` | *None* | Grants PRIV_WORK_INTERVAL entitlement to SpringBoard to prevent scene watchdog termination. |
| `0066-sweet-crash-fault-region.patch` | **`OPTIONAL`** | `exception.c` | *None* | Logs memory region details for faulting addresses in crash handler. |
| `0128-topaz-iokit-quiesce.patch` | **`OPTIONAL`** | `IOService.cpp`, `IOStartIOKit.cpp` | *None* | Disables registry-root busy hold on shutdown to prevent daemon hangs. |

---
## 3. SoC-Specific Address Constants Audit: Patches vs `mkadt.py` vs Lavender

Every hardware address constant identified across `xnu/patches` and `tools/mkadt.py` has been audited against downstream Android `live.dts`, Project Mu [`NazgulPkg.dsc.inc`](https://raw.githubusercontent.com/Project-Silicium/Mu-Silicium/main/Silicon/Qualcomm/NazgulPkg/NazgulPkg.dsc.inc), and [`MemoryMapLib.c`](https://raw.githubusercontent.com/Project-Silicium/Mu-Silicium/main/Platforms/Xiaomi/lavenderPkg/Library/MemoryMapLib/MemoryMapLib.c):

| Constant / Subsystem | Source Location | Sweet / Topaz Value | Lavender Equivalent | Status | Evidence & Action |
|---|---|---|---|---|---|
| `GICD` (Distributor Base) | `mkadt.py:30` | Sweet: `0x17a00000`<br>Topaz: `0x0f200000` | `0x17A00000` | **`KNOWN`** | Corroborated by `live.dts` line 1603 (`intc@17a00000`), Mu-Silicium `MemoryMapLib.c` line 34, and `NazgulPkg.dsc.inc` line 125 (`PcdGicDistributorBase`). Length: `0x10000`. Replace Topaz `0x0f200000` with `0x17A00000`. |
| `GICR` (Redistributors Base) | `mkadt.py:31` | Sweet: `0x17a60000`<br>Topaz: `0x0f300000` | `0x17B00000` | **`KNOWN`** | Corroborated by `live.dts` line 1604, Mu-Silicium `MemoryMapLib.c` line 35, and `NazgulPkg.dsc.inc` line 126 (`PcdGicRedistributorsBase`). Stride: `0x20000` per core. Replace Topaz `0x0f300000` with `0x17B00000`. |
| `FB` (Continuous Splash) | `mkadt.py:33`, `0010`, `0012` | Sweet: `0x9c000000`<br>Topaz: `0x5c000000` | `0x9D400000` | **`KNOWN` (CONFIRMED)** | Confirmed by live physical Stage 0/0b/1a execution. Size: `0x02300000` (32-bit XRGB, 1080x2340, stride 4320). Replace Sweet `0x9c000000` and Topaz `0x5c000000` with `0x9D400000`. |
| `UFS` Controller Base | `mkadt.py:37`, `0028`, `0030` | Sweet: `0x01d84000`<br>Topaz: `0x04804000` | None (`REMOVE`) | **`REMOVE`** | Lavender features an eMMC 5.1 interface on SDCC1, NOT UFS! Remove UFS node from ADT completely; substitute eMMC SDHCI block driver at `0x0C0C4000`. |
| `SDCC1` (eMMC Controller) | `lavender_emmc.c` | None in sweet/topaz | `0x0C0C4000` | **`KNOWN`** | Corroborated by `live.dts` lines 9753-9781 (`sdhc@c0c4000`), `iomem.txt`, and `MemoryMapLib.c` line 44 (`PERIPH_SS`). Length: `0x1000`. Governs internal eMMC storage. |
| `PHYS_BASE` (Kernel DRAM Base) | `mkadt.py:13`, `0004` | Sweet: `0xb0000000`<br>Topaz: `0xb0000000` | `0xA4000000` | **`KNOWN`** | Derived from live DRAM scan: sits immediately above highest fixed carveout (persistent ramoops at `0xa0000000-0xa0400000`). Free DRAM spans `0xa4000000` to `0x17c000000` (~3.375 GB). |
| `MEM_SIZE` (DRAM Window) | `mkadt.py:14`, `0004` | Sweet: `0x4d000000`<br>Topaz: `0x4d000000` | `0xD8000000` (3.375 GB) | **`KNOWN`** | Total free memory managed by XNU. Topaz restricted size to 1.2 GB; Lavender has 4 GB physical RAM. Window `0xa4000000` to `0x17c000000` provides 3.375 GB. |
| `HIGH_PHYS_BASE` / `MID_PHYS_BASE` | `mkadt.py:19, 24` | Topaz upper DDR bank: `0x140000000` | None (`REMOVE`) | **`REMOVE`** | Specific to Topaz 8 GB memory map with gaps; Lavender has contiguous DDR banks (`0x80000000-0x17e4c0000`). Remove flag logic. |
| `TIMEBASE` (Architectural Timer) | `mkadt.py:38`, `0017` | Sweet/Topaz: `19200000` | `19200000` (19.2 MHz) | **`KNOWN` (CONFIRMED)** | Confirmed on physical hardware in Stage 0b (`CNTFRQ_EL0 = 0x0124F800` = 19.2 MHz), matching `live.dts` `/clocks/xo_board`. Identical across all three devices. |
| `VTIMER_INTID` (Virtual Timer PPI) | `mkadt.py:39`, `0017` | Sweet/Topaz: `19` (PPI 3) | `18` or `27` | **`UNVERIFIED`** | `live.dts` line 1605 defines virtual timer as `<GIC_PPI 2 ...>`, corresponding to PPI 2 (INTID 18 or 27). Stage 2 timer diagnostic will verify whether PPI 18 or 19 is routed. |
| `PSHOLD` (Power-Hold Reset) | `shim/shim.c:18` | Sweet: `0x0c264000`<br>Topaz: `0x0440b000` | `0x010AC000` | **`KNOWN`** | Corroborated by `live.dts` lines 9161-9164 (`restart@10ac000`) and Mu-Silicium `MemoryMapLib.c` line 36. Length: `0x1000`. Replace Sweet/Topaz addresses. |
| `IMEM_RESTART_REASON` | `shim/shim.c:15` | Sweet: `0x146bf65c`<br>Topaz: `0x0c12565c` | `0x146BF65C` | **`KNOWN`** | Corroborated by `live.dts` lines 9152-9154 (`imem@146bf000`, `restart_reason@65c`) and Mu-Silicium `MemoryMapLib.c` line 42 (`IMEM_BASE = 0x146BF000`). Matches Sweet. |
| `USB30_PRIM` (DWC3 Base) | `0072`, `0073` | Sweet/Topaz: `0x0a600000` | `0x0A800000` | **`KNOWN`** | Corroborated by `live.dts` lines 9516-9524 (`dwc3@a800000`) and Mu-Silicium `MemoryMapLib.c` line 39. Length: `0x0011B000`. Replace `0x0a600000` with `0x0A800000`. |
| `QSCRATCH` (USB Session Override) | `0074` | Sweet: `0x0a6f8800` | `0x0A8F8800` | **`KNOWN`** | Offset `0xf8800` from DWC3 base `0x0A800000` (`live.dts`). Replace Sweet `0x0a6f8800` with `0x0A8F8800`. |
| `SPMI` (PMIC Arbiter Base) | `0062` | Sweet: `0x09400000`<br>Topaz: `0x04200000` | `0x08000000` | **`KNOWN`** | Corroborated by `live.dts` line 9260 (`spmi@8000000`) and Mu-Silicium `MemoryMapLib.c` line 37. Length: `0x02800000`. Governs PM660 SPMI access. |
| `RPM_MSG_RAM` (Legacy RPM) | `0062` | Sweet/Topaz: RPMh at `0x0c200000` | `0x00778000` | **`KNOWN`** | Corroborated by `live.dts` line 9081 and Mu-Silicium `MemoryMapLib.c` line 41. SDM660 uses Legacy RPM shared memory, NOT RPMh command DB. |
| `MDP5` Display Hardware Planes | `0092`, `0098`, `0104` | Topaz DPU: `0x05e02000`, `0x05e6b000` | `0x0C900000` (`REMOVE`) | **`REMOVE`** | Lavender uses simplefb CPU copy path exclusively. Direct MDP5 register programming is DISABLED; remove all DPU MMIO accesses. |
| `CPUFREQ_HW` | `0094` | Topaz: `0x0f523000` | None (`REMOVE`) | **`REMOVE`** | SM6225 cpufreq-hw MMIO does not exist on SDM660 (which uses CPR3/RPM). Remove patch `0094` completely. |

---
*End of XNU Patch Triage Document. Authored for Xiaomi Redmi Note 7 (`lavender`).*
