#!/usr/bin/env python3
# -*- coding: utf-8 -*-
import os, re

patch_dir = 'xnu/patches'
patches = sorted([f for f in os.listdir(patch_dir) if f.endswith('.patch')])

patch_meta = {}
for p in patches:
    path = os.path.join(patch_dir, p)
    with open(path, 'r', encoding='utf-8', errors='ignore') as f_in:
        content = f_in.read()
    files = []
    for line in content.splitlines():
        if line.startswith('diff --git a/'):
            m = re.match(r'diff --git a/(.*?) b/', line)
            if m: files.append(m.group(1))
        elif line.startswith('+++ b/'):
            f_path = line[6:].strip()
            if f_path != '/dev/null': files.append(f_path)
        elif line.startswith('--- a/') and not files:
            f_path = line[6:].strip()
            if f_path != '/dev/null': files.append(f_path)
    files = list(dict.fromkeys(files))
    
    addrs = re.findall(r'\b(0x0[0-9a-fA-F]{6,8}|0x1[0-9a-fA-F]{7,9}|0x[459abcdf][0-9a-fA-F]{6,8})\b', content)
    filtered = []
    for a in addrs:
        al = a.lower()
        if al in ('0xffffffff', '0x80000000', '0x00000000', '0x100000000', '0x8000000000000000', '0xa0a0a0a0', '0x42475241', '0x7f7f7f7f', '0x4b4e454c', '0xffffff80', '0xff000000', '0xff00ff00', '0x00000001', '0x00000002'):
            continue
        filtered.append(al)
    patch_meta[p[:4]] = {'patch': p, 'files': files, 'addrs': sorted(list(dict.fromkeys(filtered)))}

# Definitions for each patch: (Classification, Rationale)
patch_defs = {
    # 1. Platform Expert / Early Console
    '0003': ('REQUIRED', 'Redirects pe_serial console to simplefb linear framebuffer memory for visible boot logs.'),
    '0010': ('REWRITE', 'Early framebuffer debug before vm_init; hardcoded Sweet base 0x9c000000 must be rewritten to Lavender base 0x9d400000.'),
    '0012': ('REWRITE', 'Preserves early debug console after TTBR0 switch; Sweet base 0x9c000000 must be rewritten to Lavender base 0x9d400000.'),
    '0016': ('REWRITE', 'SweetPlatformExpert device tree matching; rename to LavenderPlatformExpert matching compatible xiaomi,lavender.'),
    '0043': ('REQUIRED', 'Hooks exception handlers to print register state and crash logs directly to console.'),
    '0044': ('REQUIRED', 'Prints Mach-O task exit reasons (SIGABRT/EXC_CRASH) to console to debug daemon crashes.'),
    '0047': ('REWRITE', 'Flushes console log to persistent storage; rewrite to flush to 4 MB pstore ramoops buffer at 0xa0000000.'),
    '0048': ('OPTIONAL', 'Tees /dev/null writes to serial console when debug boot-arg is present.'),
    '0067': ('REQUIRED', 'Mutes console output via sweetfb_noconsole=1 once SpringBoard GUI takes over.'),
    '0095': ('REQUIRED', 'Configures Write-Combined memory attribute for video console framebuffer mapping for fast redraw.'),
    '0112': ('OPTIONAL', 'Filters console logs matching keywords via sweetlog=WORDS boot-arg.'),
    '0120': ('REQUIRED', 'Keeps console on screen over GUI via sweetfb_console=1 for diagnosing early userspace bringup.'),

    # 2. GIC & Timer
    '0017': ('REQUIRED', 'Routes ARM architectural timer PPI interrupt dynamically from device tree virtual-timer-intid property.'),

    # 3. PSCI / SMP / CPU Startup
    '0018': ('REWRITE', 'SweetCPU driver matching CPU DT nodes; adapt to LavenderCPU matching Kryo 260 Gold cores 0x100..0x103.'),
    '0065': ('REQUIRED', 'Implements PSCI CPU_ON_64 (function 0xc4000003, conduit smc) for secondary core bringup.'),
    '0078': ('REWRITE', 'Defines 8-core topology; rewrite for Lavender 4-core SMP running exclusively on Gold cluster 0x100..0x103.'),
    '0080': ('REWRITE', 'Topaz CPU topology adaptation; rewrite topology tables and MPIDR matching for Lavender Kryo 260 Gold cores.'),
    '0082': ('REQUIRED', 'Enforces booting XNU on Gold core 0x100 and parking Silver core 0 due to lack of 16 KB granule.'),
    '0094': ('DISABLE', 'SM6225 cpufreq-hw MMIO scaling at 0x0f523000; SDM660 uses legacy RPM/CPR3, not compatible.'),

    # 4. 16 KB Granule / Memory Management / ARMv8.0 Architecture
    '0004': ('REWRITE', 'Defines board machine configuration and proc registers; rewrite SWEET macros to LAVENDER memory bounds.'),
    '0005': ('REQUIRED', 'Fixes open-source pmap compilation for non-PAC ARMv8.0/v8.2 CPUs lacking pointer authentication.'),
    '0006': ('REWRITE', 'MASTER kernel configuration for asm pmap; rewrite MASTER.arm64.sweet to MASTER.arm64.lavender.'),
    '0008': ('REQUIRED', 'Provides stubs for closed-source Apple PPL, AMCC, and KPC performance counter functions.'),
    '0011': ('REQUIRED', 'Adds alignment padding to physmap to avoid translation faults during early VM bootstrap.'),
    '0081': ('REQUIRED', 'Compiles for Cortex-A53, replaces CASA with LDAXR/STXR, and adds userland LSE atomic emulation in sleh.c.'),

    # 5. Ramdisk / Boot-Args / Filesystem Root
    '0021': ('OPTIONAL', 'Enables MockFS ramdisk root filesystem support for ramdisk-only testing.'),
    '0022': ('OPTIONAL', 'Allows MockFS ramdisk root mounting without requiring IOMedia driver registration.'),
    '0024': ('OPTIONAL', 'Implements virtual ramdisk block I/O operations for MockFS.'),
    '0026': ('REQUIRED', 'Compiles built-in open-source HFS+ filesystem driver into kernel for booting from HFS+ partition.'),
    '0029': ('REQUIRED', 'Allows booting from unsealed root filesystem volume without requiring APFS cryptographic seal.'),
    '0031': ('REQUIRED', 'Enables read-write root filesystem mounting needed for persistent state and preferences.'),
    '0037': ('REQUIRED', 'Enables bindfs support in kernel configuration for iOS sandbox directory binding.'),
    '0041': ('REQUIRED', 'Fixes HFS+ catalog hardlink lookup semantics to prevent daemon launch failures.'),
    '0052': ('REQUIRED', 'Implements exchange/swap rename semantics required by CoreData on HFS+.'),
    '0070': ('REQUIRED', 'Implements missing pid_hibernate syscall (435) to prevent SpringBoard SIGSYS crashes on app exit.'),

    # 6. UFS Storage (To be Replaced by eMMC)
    '0028': ('REWRITE', 'Initial UFS block driver; must be replaced by lavender_emmc.c SDHCI driver for eMMC root mount.'),
    '0030': ('REWRITE', 'UFS write enablement; rewrite as strictly write-fenced eMMC userdata partition write path.'),
    '0034': ('REWRITE', 'UFS 64-bit DMA bounce buffer logic; adapt to SDHCI ADMA2 32/64-bit descriptor chains.'),
    '0069': ('REWRITE', 'UFS transaction speed optimizations; adapt to SDHCI clock and block transfer routines.'),
    '0088': ('REWRITE', 'GPT watchdog thread monitoring LUN0; rewrite to monitor eMMC primary and backup GPT CRCs.'),

    # 7. Display Subsystem
    '0046': ('REQUIRED', 'Basic SweetSurface and SweetFramebuffer driver implementing IOMobileFramebuffer user client.'),
    '0056': ('REQUIRED', 'Throttles frame presentation to 30/60 Hz to prevent userland render loops from starving CPU.'),
    '0061': ('REWRITE', 'Presents 1125x2436 iPhone X canvas; adapt crop centering for Lavender 1080x2340 physical panel.'),
    '0068': ('REQUIRED', 'Returns base -1 for already-mapped surfaces to resolve backboardd snapshot assertion crash.'),
    '0079': ('REQUIRED', 'Handles display power state transitions to keep panel lit when lock screen activates.'),
    '0085': ('REQUIRED', 'Prevents display driver from powering down framebuffer during early userspace handoff.'),
    '0092': ('DISABLE', 'Direct MDP scanout plane configuration (0x05e02000); disabled for lavender in favor of simplefb CPU blit.'),
    '0093': ('DISABLE', 'Allocates scanout surfaces from contiguous physical RAM for MDP; disabled for lavender.'),
    '0096': ('DISABLE', 'Smooth display-off fade animation tied to hardware scanout; disabled for lavender.'),
    '0097': ('DISABLE', 'Shadow frame unified scanout tied to hardware planes; disabled for lavender.'),
    '0098': ('DISABLE', 'DPU INTF1 refresh timing diagnostics (0x05e6b000); disabled for lavender.'),
    '0099': ('OPTIONAL', 'Tracks surface in-use state and batches console flushes.'),
    '0100': ('DISABLE', 'Double-buffered kernel frames for hardware flip; disabled for lavender.'),
    '0101': ('REQUIRED', 'Overrides Apple coherent-I/O no-op cache operations with real dc civac cache clean for display.'),
    '0102': ('DISABLE', 'Console copy under putc lock and frame flip for hardware scanout; disabled for lavender.'),
    '0103': ('DISABLE', 'Multi-layer frame compositing in back buffer for hardware scanout; disabled for lavender.'),
    '0104': ('DISABLE', 'Panel brightness control over DSI DCS registers (0x05e94000); disabled for simplefb.'),
    '0105': ('DISABLE', 'AppleARMBacklight service interfacing with DSI hardware; disabled for lavender.'),
    '0106': ('DISABLE', 'DSI DCS display on/off commands; disabled for lavender.'),
    '0107': ('REQUIRED', 'Display-specific cache clean operations for CPU-blitted frame updates.'),
    '0110': ('DISABLE', 'Backlight opt-in boot-arg sweetbl=1; disabled for simplefb.'),
    '0111': ('REQUIRED', 'Real dcache operations for display memory ranges to avoid rendering artifacts.'),
    '0114': ('REWRITE', 'Re-centers iPhone X canvas (1125x2436); adapt centering math to 1080x2340 panel.'),
    '0127': ('OPTIONAL', 'Logs IOServices blocking IOKit quiesce via sweetbusy=N boot-arg.'),
    '0131': ('REQUIRED', 'Refuses SweetSurface calls answering with zero clients to prevent userland crashes.'),
    '0132': ('REQUIRED', 'Wraps client memory allocations into IOSurface objects for QuartzCore/CoreAnimation.'),
    '0133': ('REQUIRED', 'Preserves surface properties (values 9/10/11) required by CoreAnimation compositor.'),
    '0134': ('REQUIRED', 'Allows IOSurfaceAddress to create surfaces from userland virtual memory addresses.'),
    '0135': ('REQUIRED', 'Fixes trap 4 deallocation size calculation in SweetSurface.'),
    '0136': ('REQUIRED', 'Detaches task views cleanly on surface destruction to prevent memory corruption.'),
    '0137': ('REQUIRED', 'Preserves state page of last 256 destroyed surfaces to avoid dangling pointer kernel panics.'),
    '0138': ('REQUIRED', 'Publishes empty IOAcceleratorES service so QuartzCore does not hang for 30s searching for GPU.'),
    '0139': ('REQUIRED', 'Publishes client memory addresses in SweetSurface registry for software OpenGL renderers.'),

    # 8. Touchscreen Drivers
    '0060': ('REWRITE', 'Early touch driver over GENI I2C; rewrite for Shenchao NT36672A panel over BLSP QUP I2C.'),
    '0063': ('DISABLE', 'Goodix GT9896 GENI FIFO packing fix; not applicable to Lavender touch controller.'),
    '0071': ('REQUIRED', 'Injects kIOHIDDigitizerEventFromEdgeTip for edge touches (essential for iPhone X home swipe gesture).'),
    '0083': ('DISABLE', 'Topaz FocalTech FT5452 driver on QUP0 SE2; not applicable to Lavender Shenchao panel.'),
    '0084': ('DISABLE', 'Diagnostic panics on FocalTech touch probe failure; disabled for lavender.'),
    '0086': ('DISABLE', 'FocalTech packet parser; not applicable to Lavender.'),
    '0087': ('DISABLE', 'Fixes QUP0 RCG clock offset (0x1f3a8) for Topaz; not applicable to Lavender BLSP.'),
    '0089': ('DISABLE', 'FocalTech diagnostic register logging; disabled for lavender.'),
    '0090': ('DISABLE', 'FocalTech 0xff release frame workaround; disabled for lavender.'),

    # 9. Wi-Fi & Baseband Modem
    '0113': ('DISABLE', 'TopazModem TrustZone PAS boot; modem is out of scope for Lavender early bringup.'),
    '0115': ('DISABLE', 'Loads modem firmware from stock modem_a partition; disabled for Lavender.'),
    '0116': ('DISABLE', 'PAS capability check; disabled for Lavender.'),
    '0117': ('DISABLE', 'Modem ELF hash parsing; disabled for Lavender.'),
    '0118': ('DISABLE', 'GLINK over SMEM and QRTR router protocols; disabled for Lavender.'),
    '0119': ('DISABLE', 'Modem service arrival logging; disabled for Lavender.'),
    '0121': ('DISABLE', 'Modem host services pd-mapper, tftp, and rmtfs; disabled for Lavender.'),
    '0122': ('DISABLE', 'WLFW QMI handshake for WCN3988; disabled for Lavender.'),
    '0123': ('DISABLE', 'WLAN SMMU identity and scan logic; disabled for Lavender.'),
    '0124': ('DISABLE', 'WLFW restart capability retry logic; disabled for Lavender.'),
    '0125': ('DISABLE', 'WLAN HTT data ring buffer setup; disabled for Lavender.'),
    '0126': ('DISABLE', 'WLAN radio control API; disabled for Lavender.'),
    '0129': ('DISABLE', '802.11 station association and WPA2-PSK 4-way handshake; disabled for Lavender.'),
    '0130': ('DISABLE', 'WLAN join via ready PMK; disabled for Lavender.'),

    # 10. PMIC, Keys & Battery
    '0058': ('REQUIRED', 'IOHIDEventServiceUserClient implementation for physical button events (Power, Vol+, Vol-).'),
    '0062': ('REWRITE', 'Sweet SPMI observer and RPMh votes; rewrite for Lavender PM660 SPMI and Legacy RPM at 0x00778000.'),
    '0091': ('DISABLE', 'Topaz SM5602 battery gauge driver on QUP0; disabled for Lavender (uses PM660 gauge).'),

    # 11. USB
    '0072': ('REWRITE', 'DWC3 controller probe; update Sweet base 0x0a600000 to Lavender USB3 base 0x0a800000.'),
    '0073': ('OPTIONAL', 'DWC3 ep0 control transfer state machine for USB high-speed device mode.'),
    '0074': ('REWRITE', 'QSCRATCH VBUS session override; adapt to Lavender USB wrapper registers at 0x0a8f8800.'),
    '0075': ('OPTIONAL', 'CDC-ECM USB ethernet function providing ue0 network interface with IP 192.168.7.2.'),
    '0076': ('OPTIONAL', 'Fixes receive mbuf allocation panic in CDC-ECM driver.'),
    '0077': ('OPTIONAL', 'UDP streaming of live kernel console over USB ethernet to 192.168.7.1:5140.'),

    # 12. Anything Else (Core Kernel, Crypto, AMFI, Security, Userspace Compatibility)
    '0001': ('REQUIRED', 'Drops removed auto-var-init clang compiler flag for modern toolchain compatibility.'),
    '0002': ('REQUIRED', 'Backports UIO_STACKBUF definition for clang compiler compatibility across BSD subsystems.'),
    '0007': ('REQUIRED', 'Stubs proprietary Apple internal headers (SART, UAT) to allow compiling open-source XNU.'),
    '0009': ('REQUIRED', 'Drops proprietary Apple SoC exports from symbol export tables.'),
    '0013': ('REQUIRED', 'Provides PRNG implementation during early kmem initialization without CoreCrypto.'),
    '0014': ('REQUIRED', 'Implements kernel HMAC-PRNG entropy source for general cryptographic needs.'),
    '0015': ('REQUIRED', 'Permits runtime execution without requiring Apple TrustCache signature database.'),
    '0019': ('REQUIRED', 'Implements in-kernel POSIX thread synchronization and support for libsystem_pthread.'),
    '0020': ('REQUIRED', 'Integrates BearSSL constant-time AES-CBC implementation into libkern.'),
    '0023': ('REQUIRED', 'Integrates BearSSL SHA256 implementation into libkern.'),
    '0025': ('REQUIRED', 'Relaxes AppleMobileFileIntegrity (AMFI) enforcement for binaries lacking Apple signatures.'),
    '0027': ('REQUIRED', 'Integrates BearSSL MD5 implementation into libkern.'),
    '0032': ('REQUIRED', 'Integrates BearSSL SHA1 implementation into libkern.'),
    '0033': ('REQUIRED', 'Integrates BearSSL SHA384 and SHA512 implementations into libkern.'),
    '0035': ('REQUIRED', 'Grants platform binary credentials to iOS userspace binaries to bypass task_for_pid checks.'),
    '0036': ('REQUIRED', 'Forces CS_SIGNED flag on processes to satisfy launchd code signature requirements.'),
    '0038': ('REQUIRED', 'Provides dummy AppleKeyStore service allowing systembag decryption without SEP.'),
    '0039': ('REQUIRED', 'Disables automatic core dump generation on crashes to prevent filling disk.'),
    '0040': ('REQUIRED', 'Provides dummy IOWatchDog driver preventing kernel panics from missing PMU watchdog.'),
    '0042': ('OPTIONAL', 'Logs process execution events to console for debugging.'),
    '0045': ('REQUIRED', 'Prevents watchdogd daemon from crashing when PMU is absent.'),
    '0049': ('OPTIONAL', 'Enables tracing of IOKit user client calls.'),
    '0050': ('REQUIRED', 'Relaxes sandbox MAC policy hooks to allow processes to access HFS+ paths.'),
    '0051': ('OPTIONAL', 'Dumps heap strings during userland exceptions for diagnostic crash reports.'),
    '0053': ('OPTIONAL', 'Enables specific crash scanning for SpringBoard launch failures.'),
    '0054': ('OPTIONAL', 'Implements sweetsample kernel thread sampler for hung processes via boot-arg.'),
    '0055': ('OPTIONAL', 'Extends AppleKeyStore state sampling depth.'),
    '0057': ('REQUIRED', 'Disables external dyld resolver to avoid shared cache mapping panics.'),
    '0059': ('REQUIRED', 'Sets hw.machine = iPhone10,3 and hw.product = D22AP to match iPhone X userspace.'),
    '0064': ('REQUIRED', 'Grants PRIV_WORK_INTERVAL entitlement to SpringBoard to prevent scene watchdog termination.'),
    '0066': ('OPTIONAL', 'Logs memory region details for faulting addresses in crash handler.'),
    '0128': ('OPTIONAL', 'Disables registry-root busy hold on shutdown to prevent daemon hangs.')
}

# Subsystem grouping
subsystems = [
    ('1. Platform Expert & Early Console', [
        '0003', '0010', '0012', '0016', '0043', '0044', '0047', '0048', '0067', '0095', '0112', '0120'
    ]),
    ('2. GIC (Interrupt Controller)', [
        '0017'
    ]),
    ('3. Architectural Timer', [
        '0017'
    ]),
    ('4. PSCI, SMP & CPU Startup', [
        '0018', '0065', '0078', '0080', '0082', '0094'
    ]),
    ('5. 16 KB Granule, Memory Management & ARMv8.0 Architecture', [
        '0004', '0005', '0006', '0008', '0011', '0081'
    ]),
    ('6. Ramdisk, Boot-Args & Filesystem Root', [
        '0021', '0022', '0024', '0026', '0029', '0031', '0037', '0041', '0052', '0070'
    ]),
    ('7. UFS Storage (To be Replaced by eMMC)', [
        '0028', '0030', '0034', '0069', '0088'
    ]),
    ('8. Display Subsystem (0092 & Direct MDP Scanout Disabled for Lavender)', [
        '0046', '0056', '0061', '0068', '0079', '0085', '0092', '0093', '0096', '0097', '0098',
        '0099', '0100', '0101', '0102', '0103', '0104', '0105', '0106', '0107', '0110', '0111',
        '0114', '0127', '0131', '0132', '0133', '0134', '0135', '0136', '0137', '0138', '0139'
    ]),
    ('9. Touchscreen Drivers', [
        '0060', '0063', '0071', '0083', '0084', '0086', '0087', '0089', '0090'
    ]),
    ('10. Wi-Fi & Baseband Modem', [
        '0113', '0115', '0116', '0117', '0118', '0119', '0121', '0122', '0123', '0124', '0125', '0126', '0129', '0130'
    ]),
    ('11. PMIC, Hardware Keys & Battery', [
        '0058', '0062', '0091'
    ]),
    ('12. USB (DWC3 & CDC-ECM)', [
        '0072', '0073', '0074', '0075', '0076', '0077'
    ]),
    ('13. Core Kernel, Crypto, AMFI & Userspace Compatibility (Anything Else)', [
        '0001', '0002', '0007', '0009', '0013', '0014', '0015', '0019', '0020', '0023', '0025',
        '0027', '0032', '0033', '0035', '0036', '0038', '0039', '0040', '0042', '0045', '0049',
        '0050', '0051', '0053', '0054', '0055', '0057', '0059', '0064', '0066', '0128'
    ])
]

# Calculate classification statistics
counts = {'REQUIRED': 0, 'OPTIONAL': 0, 'DISABLE': 0, 'REWRITE': 0}
for p, (cls, _) in patch_defs.items():
    counts[cls] += 1

doc = []
doc.append('# Comprehensive XNU Patch Triage & Hardware Constant Audit')
doc.append('**Target Device: Xiaomi Redmi Note 7 (`lavender`, Snapdragon 660 / SDM660)**\n')
doc.append('> [!NOTE]')
doc.append('> **Documentation Only**: This document establishes the classification and porting roadmap for all 137 patches in `xnu/patches`. No kernel source modifications or builds are performed until designated bring-up gates are cleared.\n')
doc.append('---')
doc.append('## 1. Executive Summary & Triage Statistics\n')
doc.append(f'- **Total Patches Analyzed**: {len(patch_defs)}')
doc.append(f'- **`REQUIRED`**: {counts["REQUIRED"]} patches (Foundational architecture, pmap, BearSSL crypto, HFS+, AMFI bypass, 4-core SMP, userland LSE atomics, SweetSurface)')
doc.append(f'- **`REWRITE`**: {counts["REWRITE"]} patches (Board config, eMMC storage replacing UFS, simplefb base 0x9d400000 replacing 0x9c000000, 1080x2340 panel geometry, PM660 SPMI keys, Legacy RPM)')
doc.append(f'- **`DISABLE`**: {counts["DISABLE"]} patches (Direct MDP hardware scanout 0092+, DSI DCS brightness, Topaz FocalTech touch, WCN3988 modem/WLAN, cpufreq-hw)')
doc.append(f'- **`OPTIONAL`**: {counts["OPTIONAL"]} patches (USB networking / live log over UDP, process sampling, execution tracing, mockfs ramdisk root)\n')
doc.append('---')
doc.append('## 2. Exhaustive Subsystem Patch Classification\n')

for sub_name, patch_list in subsystems:
    doc.append(f'### {sub_name}\n')
    doc.append('| Patch | Class | Files Touched | Hardware Addresses | Technical Evidence & Lavender Rationale |')
    doc.append('|---|---|---|---|---|')
    for pid in patch_list:
        meta = patch_meta[pid]
        p_name = meta["patch"]
        files_str = ", ".join(f"`{os.path.basename(f)}`" for f in meta["files"]) if meta["files"] else "*None*"
        addrs_str = ", ".join(f"`{a}`" for a in meta["addrs"]) if meta["addrs"] else "*None*"
        cls, rat = patch_defs[pid]
        cls_badge = f"**`{cls}`**"
        doc.append(f'| `{p_name}` | {cls_badge} | {files_str} | {addrs_str} | {rat} |')
    doc.append('')

doc.append('---')
doc.append('## 3. SoC-Specific Address Constants Audit: Patches vs `mkadt.py` vs Lavender\n')
doc.append('Every hardware address constant identified across `xnu/patches` and `tools/mkadt.py` has been audited against downstream Android `live.dts`, Project Mu [`NazgulPkg.dsc.inc`](https://raw.githubusercontent.com/Project-Silicium/Mu-Silicium/main/Silicon/Qualcomm/NazgulPkg/NazgulPkg.dsc.inc), and [`MemoryMapLib.c`](https://raw.githubusercontent.com/Project-Silicium/Mu-Silicium/main/Platforms/Xiaomi/lavenderPkg/Library/MemoryMapLib/MemoryMapLib.c):\n')

constants_table = [
    ('`GICD` (Distributor Base)', '`mkadt.py:30`', 'Sweet: `0x17a00000`<br>Topaz: `0x0f200000`', '`0x17A00000`', '**`KNOWN`**', 'Corroborated by `live.dts` line 1603 (`intc@17a00000`), Mu-Silicium `MemoryMapLib.c` line 34, and `NazgulPkg.dsc.inc` line 125 (`PcdGicDistributorBase`). Length: `0x10000`. Replace Topaz `0x0f200000` with `0x17A00000`.'),
    ('`GICR` (Redistributors Base)', '`mkadt.py:31`', 'Sweet: `0x17a60000`<br>Topaz: `0x0f300000`', '`0x17B00000`', '**`KNOWN`**', 'Corroborated by `live.dts` line 1604, Mu-Silicium `MemoryMapLib.c` line 35, and `NazgulPkg.dsc.inc` line 126 (`PcdGicRedistributorsBase`). Stride: `0x20000` per core. Replace Topaz `0x0f300000` with `0x17B00000`.'),
    ('`FB` (Continuous Splash)', '`mkadt.py:33`, `0010`, `0012`', 'Sweet: `0x9c000000`<br>Topaz: `0x5c000000`', '`0x9D400000`', '**`KNOWN` (CONFIRMED)**', 'Confirmed by live physical Stage 0/0b/1a execution. Size: `0x02300000` (32-bit XRGB, 1080x2340, stride 4320). Replace Sweet `0x9c000000` and Topaz `0x5c000000` with `0x9D400000`.'),
    ('`UFS` Controller Base', '`mkadt.py:37`, `0028`, `0030`', 'Sweet: `0x01d84000`<br>Topaz: `0x04804000`', 'None (`REMOVE`)', '**`REMOVE`**', 'Lavender features an eMMC 5.1 interface on SDCC1, NOT UFS! Remove UFS node from ADT completely; substitute eMMC SDHCI block driver at `0x0C0C4000`.'),
    ('`SDCC1` (eMMC Controller)', '`lavender_emmc.c`', 'None in sweet/topaz', '`0x0C0C4000`', '**`KNOWN`**', 'Corroborated by `live.dts` lines 9753-9781 (`sdhc@c0c4000`), `iomem.txt`, and `MemoryMapLib.c` line 44 (`PERIPH_SS`). Length: `0x1000`. Governs internal eMMC storage.'),
    ('`PHYS_BASE` (Kernel DRAM Base)', '`mkadt.py:13`, `0004`', 'Sweet: `0xb0000000`<br>Topaz: `0xb0000000`', '`0xA4000000`', '**`KNOWN`**', 'Derived from live DRAM scan: sits immediately above highest fixed carveout (persistent ramoops at `0xa0000000-0xa0400000`). Free DRAM spans `0xa4000000` to `0x17c000000` (~3.375 GB).'),
    ('`MEM_SIZE` (DRAM Window)', '`mkadt.py:14`, `0004`', 'Sweet: `0x4d000000`<br>Topaz: `0x4d000000`', '`0xD8000000` (3.375 GB)', '**`KNOWN`**', 'Total free memory managed by XNU. Topaz restricted size to 1.2 GB; Lavender has 4 GB physical RAM. Window `0xa4000000` to `0x17c000000` provides 3.375 GB.'),
    ('`HIGH_PHYS_BASE` / `MID_PHYS_BASE`', '`mkadt.py:19, 24`', 'Topaz upper DDR bank: `0x140000000`', 'None (`REMOVE`)', '**`REMOVE`**', 'Specific to Topaz 8 GB memory map with gaps; Lavender has contiguous DDR banks (`0x80000000-0x17e4c0000`). Remove flag logic.'),
    ('`TIMEBASE` (Architectural Timer)', '`mkadt.py:38`, `0017`', 'Sweet/Topaz: `19200000`', '`19200000` (19.2 MHz)', '**`KNOWN` (CONFIRMED)**', 'Confirmed on physical hardware in Stage 0b (`CNTFRQ_EL0 = 0x0124F800` = 19.2 MHz), matching `live.dts` `/clocks/xo_board`. Identical across all three devices.'),
    ('`VTIMER_INTID` (Virtual Timer PPI)', '`mkadt.py:39`, `0017`', 'Sweet/Topaz: `19` (PPI 3)', '`18` or `27`', '**`UNVERIFIED`**', '`live.dts` line 1605 defines virtual timer as `<GIC_PPI 2 ...>`, corresponding to PPI 2 (INTID 18 or 27). Stage 2 timer diagnostic will verify whether PPI 18 or 19 is routed.'),
    ('`PSHOLD` (Power-Hold Reset)', '`shim/shim.c:18`', 'Sweet: `0x0c264000`<br>Topaz: `0x0440b000`', '`0x010AC000`', '**`KNOWN`**', 'Corroborated by `live.dts` lines 9161-9164 (`restart@10ac000`) and Mu-Silicium `MemoryMapLib.c` line 36. Length: `0x1000`. Replace Sweet/Topaz addresses.'),
    ('`IMEM_RESTART_REASON`', '`shim/shim.c:15`', 'Sweet: `0x146bf65c`<br>Topaz: `0x0c12565c`', '`0x146BF65C`', '**`KNOWN`**', 'Corroborated by `live.dts` lines 9152-9154 (`imem@146bf000`, `restart_reason@65c`) and Mu-Silicium `MemoryMapLib.c` line 42 (`IMEM_BASE = 0x146BF000`). Matches Sweet.'),
    ('`USB30_PRIM` (DWC3 Base)', '`0072`, `0073`', 'Sweet/Topaz: `0x0a600000`', '`0x0A800000`', '**`KNOWN`**', 'Corroborated by `live.dts` lines 9516-9524 (`dwc3@a800000`) and Mu-Silicium `MemoryMapLib.c` line 39. Length: `0x0011B000`. Replace `0x0a600000` with `0x0A800000`.'),
    ('`QSCRATCH` (USB Session Override)', '`0074`', 'Sweet: `0x0a6f8800`', '`0x0A8F8800`', '**`KNOWN`**', 'Offset `0xf8800` from DWC3 base `0x0A800000` (`live.dts`). Replace Sweet `0x0a6f8800` with `0x0A8F8800`.'),
    ('`SPMI` (PMIC Arbiter Base)', '`0062`', 'Sweet: `0x09400000`<br>Topaz: `0x04200000`', '`0x08000000`', '**`KNOWN`**', 'Corroborated by `live.dts` line 9260 (`spmi@8000000`) and Mu-Silicium `MemoryMapLib.c` line 37. Length: `0x02800000`. Governs PM660 SPMI access.'),
    ('`RPM_MSG_RAM` (Legacy RPM)', '`0062`', 'Sweet/Topaz: RPMh at `0x0c200000`', '`0x00778000`', '**`KNOWN`**', 'Corroborated by `live.dts` line 9081 and Mu-Silicium `MemoryMapLib.c` line 41. SDM660 uses Legacy RPM shared memory, NOT RPMh command DB.'),
    ('`MDP5` Display Hardware Planes', '`0092`, `0098`, `0104`', 'Topaz DPU: `0x05e02000`, `0x05e6b000`', '`0x0C900000` (`REMOVE`)', '**`REMOVE`**', 'Lavender uses simplefb CPU copy path exclusively. Direct MDP5 register programming is DISABLED; remove all DPU MMIO accesses.'),
    ('`CPUFREQ_HW`', '`0094`', 'Topaz: `0x0f523000`', 'None (`REMOVE`)', '**`REMOVE`**', 'SM6225 cpufreq-hw MMIO does not exist on SDM660 (which uses CPR3/RPM). Remove patch `0094` completely.')
]

doc.append('| Constant / Subsystem | Source Location | Sweet / Topaz Value | Lavender Equivalent | Status | Evidence & Action |')
doc.append('|---|---|---|---|---|---|')
for name, src, old_val, lav_val, status, ev in constants_table:
    doc.append(f'| {name} | {src} | {old_val} | {lav_val} | {status} | {ev} |')

doc.append('\n---')
doc.append('*End of XNU Patch Triage Document. Authored for Xiaomi Redmi Note 7 (`lavender`).*')

out_path = 'docs/lavender/XNU_PATCH_TRIAGE.md'
with open(out_path, 'w', encoding='utf-8') as f_out:
    f_out.write('\n'.join(doc) + '\n')

print(f'Successfully generated {out_path} ({len(doc)} lines).')
