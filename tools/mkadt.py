#!/usr/bin/env python3
"""Build the minimal Apple Device Tree that the TOPAZ xnu needs to boot.

Only what the early boot path actually reads (see NOTES.md); every MMIO
address comes from the topaz (Redmi Note 12 4G, SM6225 khaje) live FDT. Usage:  mkadt.py OUT.adt [--dump] [--qemu] [--highmem]
"""
import hashlib, os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import adt  # noqa: E402

# Kernel-managed RAM: above every Qualcomm XPU carve-out (see NOTES.md)
PHYS_BASE = 0xb0000000
MEM_SIZE = 0x4d000000
# --highmem (phone only): the whole upper DDR bank. The topaz live FDT memory
# node is <0x40000000 0x3bb00000>, <0x80000000 3G>, <0x1_40000000 4G>; every
# fixed reserved-memory carve-out is below 0x63900000 and the dynamic pools are
# limited below 4G.
HIGH_PHYS_BASE = 0x140000000
HIGH_MEM_SIZE = 0x100000000
# --midmem (phone only): the middle and upper banks as one range, 0x80000000 +
# 3G + 4G = 7G up to 0x2_40000000. No fixed carve-out is above 0x63900000, and it
# gives the kernel RAM below 4 GiB, which the GPU needs (it does not reach above).
MID_PHYS_BASE = int(__import__("os").environ.get("MIDBASE", "0x80000000"), 16)
MID_MEM_SIZE = int(__import__("os").environ.get("MIDSIZE", "0x1c0000000"), 16)
# /arm-io children are relative to this; it must not be 0 (serial_init bails)
SOC_BASE = 0x01000000

# interrupt-controller@f200000 (redistributor-stride 0x20000, 8 cores)
GICD, GICD_SIZE = 0x0f200000, 0x10000
GICR, GICR_SIZE = 0x0f300000, 0x100000
# cont_splash_region left lit by ABL
FB, FB_SIZE = 0x5c000000, 0xf00000
SWEET_ECID = 0x544f50415a000001  # 'TOPAZ' + 1, synthetic
FB_W, FB_H, FB_STRIDE = 1080, 2400, 1080 * 4
# Internal UFS host (ufshc@4804000 "ufs_mem"); QEMU virt has none
UFS, UFS_SIZE = 0x04804000, 0x3000
TIMEBASE = 19200000
VTIMER_INTID = 19
# QEMU virt (-M virt,gic-version=3 -cpu cortex-a76): GICD/GICR and the generic timer's CNTFRQ
QEMU_GICD, QEMU_GICR, QEMU_TIMEBASE = 0x08000000, 0x080a0000, 62500000
QEMU_VTIMER_INTID = 27

# --lavender: Redmi Note 7 (SDM660). Values from the lavender live.dts and the
# Stage 0-3 hardware runs (docs/lavender/XNU_PATCH_TRIAGE.md section 3). RAM:
# 0xa4000000 is above every fixed carve-out (ramoops ends 0xa0400000) and the
# window runs to the end of the second DDR bank (0x17e4c0000). Same gold MPIDRs (0x100-0x103) and vtimer PPI 3
# (INTID 19, live.dts timer 3rd entry) as topaz. No UFS (lavender is eMMC).
LAVENDER = dict(PHYS_BASE=0xa4000000, MEM_SIZE=0xda4c0000,
                GICD=0x17a00000, GICR=0x17b00000,
                FB=0x9d400000, FB_SIZE=0x2300000, FB_W=1080, FB_H=2340, FB_STRIDE=4320)
lavender = False

BOOT_MANIFEST_HASH = hashlib.sha384(b'topaz boot manifest').digest()

# The iOS userland is the iPhone X (iPhone10,3 / D22AP) IPSW. MobileGestalt
# derives product type, device class, home-button-less UI, artwork etc. from
# the root identity and /product of the real D22AP device tree. That tree is
# an Apple artifact (kept out of git): extract it from the IPSW with
#   tools/remotezip.py URL DeviceTree.d22ap.im4p DIR
#   ipsw img4 im4p extract DIR/Firmware/all_flash/DeviceTree.d22ap.im4p -o d22ap.adt
D22AP_ADT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../research/ipsw-x/d22ap.adt')


def d22ap_product(path=D22AP_ADT):
    """/product properties of the real D22AP tree, without the syscfg
    placeholders iBoot would fill in (flag bit set) and the node bookkeeping."""
    if not os.path.exists(path):
        print(f'warning: {path} missing, no /product node', file=sys.stderr)
        return None
    root, _ = adt.parse(open(path, 'rb').read())
    for c in root.children:
        if dict((k, v) for k, f, v in c.props).get('name') == b'product\0':
            return [(k, v) for k, f, v in c.props if not f and k not in ('name', 'AAPL,phandle')]
    raise SystemExit(f'{path}: no /product node')

u32 = lambda *v: struct.pack('<%dI' % len(v), *v)
u64 = lambda *v: struct.pack('<%dQ' % len(v), *v)
cstr = lambda s: s.encode() + b'\0'


def node(name, props=(), children=()):
    n = adt.Node()
    n.props = [('name', 0, cstr(name))] + [(k, 0, v) for k, v in props]
    n.children = list(children)
    return n


def ipa_node():
    return node('sweet-ipa', [
        ('AAPL,phandle', u32(0x49504100)),
        ('reg', u64(0x147c0000, 0xf000, 0x14784000, 0x27000)),          # registers, BAM
        ('smmu-streams', u32(0x19c0, 0x19c2)),                          # apps, microcontroller
        ('rpm-clock', u32(0x617069, 0, 150000)),                        # "ipa", id, kHz
        ('network-interfaces', u32(5)),                                 # pdp_ip0 to 4, as an iPhone
        ('pipes', u32(2, 3, 4, 5)),                                     # LAN rx, commands, WAN tx, WAN rx
        # v4/v6 filters, size; v4/v6 routes, size, modem's last, our first; modem headers, size;
        # compression, size; modem memory, size; end
        ('memory-map', u32(648, 744, 88, 840, 904, 60, 6, 7, 968, 320, 1296, 512, 1812, 6376, 8192)),
    ])


def baseband_node():
    """There is a modem: launchd starts CommCenter for a node of this name (_LimitLoadToDeviceTree)."""
    return node('baseband', [
        ('AAPL,phandle', u32(0x49504101)),
        ('sweet-clients', cstr('CommCenter')),          # may open SweetBaseband (kernel 0341) besides root
        ('sweet-inserted', cstr('CommCenter') + cstr('locationd') + cstr('backboardd') + cstr('SpringBoard') + cstr('bluetoothd') + cstr('mediaserverd') + cstr('Camera') + cstr('MobileSMS') + cstr('IMTranscoderAgent')),      # get a variable from the kernel (0342): launchd drops DYLD_ ones
        ('sweet-inserted-variable', cstr('DYLD_INSERT_LIBRARIES=/private/var/sweet-SweetBaseband.dylib')),
        ('sweet-var-locationd', cstr('DYLD_INSERT_LIBRARIES=/private/var/sweet-gpsmodel.dylib')),       # its own (0366)
        # the window server makes one picture of everything with the GPU: apps' own Metal layers (Maps) are not handed to the display alone
        ('sweet-var-backboardd', cstr('CA_DISABLE_DETACHED=1')),
        ('sweet-var-SpringBoard', cstr('DYLD_INSERT_LIBRARIES=/private/var/sweet-flashlight.dylib')),     # the flashlight button
        ('sweet-var-bluetoothd', cstr('DYLD_INSERT_LIBRARIES=/private/var/sweet-bluefix.dylib')),        # else it crashes when turned off
        ('sweet-var-mediaserverd', cstr('DYLD_INSERT_LIBRARIES=/private/var/sweet-camfix.dylib')),       # the camera's pictures: no scaler chip
        ('sweet-var-Camera', cstr('DYLD_INSERT_LIBRARIES=/private/var/sweet-camapp.dylib')),             # no HEIC, no Live Photos: no video encoder
        ('sweet-var-MobileSMS', cstr('DYLD_INSERT_LIBRARIES=/private/var/sweet-linear.dylib')),          # previews of pictures: no Metal device
        ('sweet-var-IMTranscoderAgent', cstr('DYLD_INSERT_LIBRARIES=/private/var/sweet-linear.dylib')),
        # 0419: these start only when the lock screen is there (it comes 10 s sooner). SpringBoard waits for something among
        # healthd ... aggregated, wcd ... swcd and nsurlsessiond ... symptomsd (NOTES.md, 2026-12-31): do not add those
        # not sweet-vided and sweet-camd: each needs one large piece of memory, which is there only at the start
        ('sweet-late', b''.join(cstr(n) for n in (
            'fmflocatord findmydeviced homed corespeechd ScreenTimeAgent awdd PowerUIAgent syncdefaultsd touchsetupd '
            'audioclocksyncd mobilerepaird followupd analyticsd com.apple.siri.embeddedspeech '
            'WiFiCloudAssetsXPCService passd sharingd identityservicesd imagent nfcd seld seserviced routined '
            'ptpd calaccessd misd misagent mobileassetd atc AppleCredentialManagerDaemon '
            'ManagedSettingsAgent contextstored axassetsd storekitd watchlistd gamed nanotimekitcompaniond '
            'CallHistorySyncHelper siriknowledged symptomsd-diag amsengagementd StatusKitAgent searchpartyd '
            'SafariBookmarksSyncAgent transparencyd mediasetupd FamilyControlsAgent bookassetd fmfd suggestd '
            'familycircled fitcored UsageTrackingAgent triald sociallayerd avatarsd appstored itunesstored backupd '
            'cdpd wifianalyticsd IMDPersistenceAgent coreidvd'
        ).split())),
        ('sweet-late-rule', u32(70, 150, 10)),          # longest wait, s; ms between two; pictures until the lock screen
    ])



def memory_share_node():
    """Memory lent to the modem (kernel 0368), sizes as in the phone's own device tree (qcom,memshare): client 0 = GPS, 2 MB;
    client 1, which asks at every start, 15 MB. The place is unused RAM."""
    return node('memory-share', [
        ('AAPL,phandle', u32(0x4d530100)),
        ('client-ids', u32(0, 1)),
        ('reg', u64(0x97000000, 0x200000, 0x97200000, 0xf00000)),
    ])


def gpu_speed_node():
    """Kernel 0373: the GPU's and the memory's clock, {idle, busy}, and the GPU memories' timing (Android's gfx_mem_acc_corner)."""
    return node('gpu-speed', [
        ('AAPL,phandle', u32(0x47500100)),
        ('core-mhz', u32(200, 600)),
        ('memory-khz', u32(1000000, 1804000)),
        ('mem-acc', u32(0x1fcf004, 0, 0)),
        ('boost-mhz', u32(0)),              # 0413: off. This phone's chip is only good for 647 (Android's list); 750 stops its GPU, 647 brings no more frames
        ('boost-celsius', u32(85, 75)),     # Android: 95
        ('boost-sensor', u32(8)),           # Android's name for it: gpu
    ])


def cpu_boost_node():
    """Kernel 0408: the fast cores above 1747 MHz, with Android's numbers for this chip (its fuses say 898 mV at 2150 MHz,
    the stock ceiling is 908; the caches change their supply at 872). rail: PMIC slave 1, converters S2 and S3."""
    return node('cpu-boost', [
        ('AAPL,phandle', u32(0x43505501)),
        ('mhz', u32(1747, 2150)),
        ('rail', u32(1, 0x17, 0x1a)),
        ('millivolts', u32(872, 904)),
        ('celsius', u32(70, 60, 85, 75)),    # the chip's sensor as Android's kernel; the hottest spot: ours (Android: 95 and more)
        ('sensor', u32(1)),
        ('battery', u32(15)),
    ])


def torch_node():
    """Kernel 0375: the flashlight's current at the lowest and the highest level (Android's own is 100 mA; iOS starts at a quarter)."""
    return node('torch', [
        ('AAPL,phandle', u32(0x544f5201)),
        ('milliamps', u32(67, 200)),
    ])


def backlight_node():
    """Kernel 0383: the panel's luminance in nits (16.16; names as on the iPhone), its LEDs' current in mA, limits of automatic brightness (lux, nits)."""
    f = lambda x: u32(int(x * 65536))
    return node('backlight', [
        ('AAPL,phandle', u32(0x424c4b00)),
        ('LmaxProduct', f(500)), ('LmidProduct', f(140)), ('LminProduct', f(2)),
        ('current-max', f(20)), ('current-mid', f(5.6)), ('current-limit', f(20)), ('nits-per-ma', f(25)),
        ('aab-constraint-emax', u32(5000)), ('aab-constraint-lmax', u32(500)),
        ('backlight-marketing-table', u32(*[int((2 + 498 * (i / 100) ** 1.85) * 65536) for i in range(101)])),  # nits per slider step, through the three above
    ])


def camera_node():
    """Kernel 0387: what its camera commands may touch (format: bsd/dev/sweet_cam.c). From the phone's own device tree."""
    fast = [0x26, 0x38, 0x28, 0x28, 0x16, 0x23, 0x3e, 0, 6, 3]          # I2C at 400 kHz from a 37.5 MHz clock
    windows = [
        (0xc8c0000, 0x10000),                                           # multimedia clocks and power switches
        (0xc824000, 0x3000), (0xca00000, 0x1000), (0xca30000, 0x2000),  # receivers, their multiplexers, decoders and router
        (0xca0c000, 0x1000), (0xca10000, 0x8000), (0xca40000, 0x3000),  # I2C controller, two picture front ends, their bus port
        (0xcd00000, 0x40000),                                           # the multimedia SMMU
    ] + [(0x3100000 + 0x1000 * g, 0x1000) for g in (32, 33, 35, 36, 37, 38, 39, 45, 46, 47, 48, 50, 52)] + [(0x3900000 + 0x1000 * 62, 0x1000)]
    ldoa, clk, uv, swen, khz = 0x616f646c, 0x69786d6d, 0x7675, 0x6e657773, 0x7a484b
    return node('camera', [
        ('AAPL,phandle', u32(0x43414d00)),
        ('windows', u32(*[x for w in windows for x in w])),
        ('supplies', u32(ldoa, 11, uv, 1950000, ldoa, 11, swen, 1, clk, 0, khz, 500000)),      # sensor I/O voltage; multimedia bus clock
        ('pmic', u32(0x800f000, 0x800a000, 0x8400000, 0x9400000)),
        ('pmic-write', u32(0x2c2, 0x2c3)),                              # PM660L pins 3 and 4: switches of the sensors' core supplies
        # kernel 0388: what iOS's camera plug-in asks for by number, {sensor width, height, binned, frames per second}: the numbers of its
        # preset table for the back camera of this model, the sizes of CMCapture's D22/AVCaptureSession.plist
        ('configs', u32(4032, 3024, 0, 30, 4032, 3024, 0, 60, 4224, 2376, 0, 60, 2112, 1188, 1, 240, 4224, 2376, 0, 120,
                        2112, 2376, 0, 120, 4224, 3024, 0, 30, 4224, 3024, 0, 30, 2112, 1512, 1, 60)),
        ('exposure', u32(333333, 13, 25, 96)),                          # longest, shortest time (us), base ISO, most gain
        # kernel 0395: the sensor ID iOS is told for each channel; the plug-in has the front camera as channel 2, this model's is 0x354
        ('sensors', u32(0x343, 0, 0x354)),
        ('configs-2', u32(3856, 2340, 0, 30, 3120, 2340, 0, 30, 3840, 2160, 0, 30, 3088, 2320, 0, 30, 3856, 1170, 1, 60)),
        ('exposure-2', u32(333333, 13, 25, 96)),
        ('cci', u32(0xca0c000, 0x0f73f3f7)), ('cci-timing', u32(*fast, *fast)),
    ])


def video_node():
    """Kernel 0397: the video unit (Venus). Registers, clocks and the secure world's number 9 are from the phone's own device tree; the
    firmware's place is the second part of the memory kept for a processor that is never started (cdsp_fw_region)."""
    return node('video', [
        ('AAPL,phandle', u32(0x56494400)),
        ('windows', u32(0xcc00000, 0x100000, 0xc8c0000, 0x10000, 0xcd00000, 0x40000)),
        ('firmware', u32(9, 0x94b00000, 0x500000)),
        ('protect', u32(0, 0x79000000, 0x1000000, 0x28000000)),
        ('highest', u32(0xd9000000)),
        ('queues', u32(0x94a10000, 0xf0000)),                           # the first part has the GPU's start program in its first page
        ('supplies', u32(0x69786d6d, 0, 0x7a484b, 500000,                # the multimedia bus clock
                         0x326b6c63, 0, 0x7a484b, 1804000)),            # the memory's clock (0399: shared with the GPU)
    ])


def sd_card_node():
    """Kernel 0400: the microSD slot. Interrupt and supplies are from the phone's own device tree (sdhci@c084000); each supply is
    {RPM type, id, mA, microvolts (vdd-io also the low one)}."""
    return node('sd-card', [
        ('AAPL,phandle', u32(0x53444300)),
        ('interrupt', u32(125)),
        ('vdd', u32(0x626f646c, 5, 800, 2950000)),                      # pm660l_l5
        ('vdd-io', u32(0x626f646c, 2, 22, 2950000, 1800000)),           # pm660l_l2
        # 0416: the buses to the memory (aggre2 noc, system noc), kHz: at the lowest clock they let a third of the card's speed through
        ('bus-clocks', u32(0x72676761, 2, 200000, 0x316b6c63, 1, 200000)),
        # 0417: during the start a missing page is read with this many KB around it, for this many seconds
        ('early-reads', u32(256, 60)),
    ])


def touch_node():
    """Kernel 0400: the touch panel's line reaches the processor through the pin controller's common interrupt."""
    return node('touch', [
        ('AAPL,phandle', u32(0x544f5500)),
        ('interrupt', u32(208)),
    ])


def isp_node():
    """The camera processor's place in an iPhone's tree. iOS (MobileGestalt still-camera) shows the Camera app only with it."""
    return node('isp', [
        ('AAPL,phandle', u32(0x49535000)),
        ('device_type', cstr('isp')), ('compatible', cstr('sweet,isp')),
        ('camera-front', u32(1)), ('camera-rear', u32(1)),
    ])


def usb_start_node():
    """USB without fastboot (kernel 0372): what the driver's cold start does, in triples {what, physical address, value}: 1 write,
    2 set bits, 3 clear bits, 4 wait for set, 5 wait for clear, 6 microseconds. The values are what fastboot leaves (boot498)."""
    W, S, C, UP, LOW, US = 1, 2, 3, 4, 5, 6
    gcc, phy, dwc = 0x100000, 0xc012000, 0xa800000
    off = [
        (C, dwc + 0xc704, 1 << 31), (US, 0, 20000),                     # device controller stopped
        (S, gcc + 0xf000, 1), (S, gcc + 0x12000, 1), (US, 0, 1000),     # controller and PHY held in reset
    ] + [(C, gcc + r, 1) for r in (0xf008, 0xf00c, 0xf010, 0xf03c, 0x5018, 0x6a004)] + [
        (US, 0, 1000), (S, gcc + 0xf004, 1), (LOW, gcc + 0xf004, 1 << 31), (C, gcc + 0x88018, 1), (US, 0, 20000),
    ]
    on = [
        (C, gcc + 0xf004, 1), (UP, gcc + 0xf004, 1 << 31),              # power domain
        (S, gcc + 0x88018, 3),                                          # PHY reference clock
        (W, gcc + 0xf018, 0x109), (W, gcc + 0xf01c, 5), (W, gcc + 0xf020, 0xec), (W, gcc + 0xf024, 0xe7),
        (S, gcc + 0xf014, 1), (LOW, gcc + 0xf014, 1),                   # master clock 120 MHz
        (W, gcc + 0xf02c, 0x60e), (S, gcc + 0xf028, 1), (LOW, gcc + 0xf028, 1),         # utmi clock
        (S, gcc + 0xf000, 1), (S, gcc + 0x12000, 1), (US, 0, 200), (C, gcc + 0xf000, 1), (C, gcc + 0x12000, 1), (US, 0, 200),
        (S, gcc + 0xf008, 0xc221),
    ] + [(S, gcc + r, 1) for r in (0xf00c, 0xf010, 0xf03c, 0x5018, 0x6a004)] + [
        (LOW, gcc + r, 1 << 31) for r in (0xf008, 0xf00c, 0xf010, 0xf03c, 0x5018, 0x6a004)] + [
        (W, 0x1fcb24c, 1),                                              # TCSR: the PHY's 1.8 V clamp open
        (W, phy + 0xb4, 0x23), (US, 0, 10),                             # PHY off, its settings, on
    ] + [(W, phy + r, v) for r, v in ((0x80, 0xf8), (0x84, 0xa3), (0x88, 0x83), (0x8c, 0xc0), (0x08, 0x30), (0x0c, 0x79),
                                      (0x10, 0x21), (0x9c, 0x14), (0x1c, 0x9f), (0x18, 0))] + [
        (US, 0, 100), (W, phy + 0xb4, 0x22), (US, 0, 150), (C, phy + 0x04, 0x80), (US, 0, 200), (UP, phy + 0x38, 0x20),
        # no SuperSpeed PHY: its clock comes from the USB 2 side
        (S, dwc + 0xf8808, 0x100), (US, 0, 200), (S, dwc + 0xf8808, 0x9), (US, 0, 200), (C, dwc + 0xf8808, 0x100), (US, 0, 200),
        (S, dwc + 0xc110, 1 << 11), (S, dwc + 0xc2c0, 1 << 31), (S, dwc + 0xc200, 1 << 31), (US, 0, 20000),
        (C, dwc + 0xc2c0, 1 << 31), (C, dwc + 0xc200, 1 << 31), (US, 0, 20000), (C, dwc + 0xc110, 1 << 11), (US, 0, 1000),
        (W, dwc + 0xc200, 0x2400), (S, dwc + 0xc2c0, 1 << 17),
        (W, dwc + 0xc110, 0x112001),                                    # snps,disable-clk-gating; the SuperSpeed side asleep
        (W, dwc + 0xc700, 0x4809b4),
    ] + [(W, dwc + 0xc300 + 4 * i, v) for i, v in enumerate((66, 66 << 16 | 388, 454 << 16 | 388, 842 << 16 | 388, 1230 << 16 | 388))]
    ldo = lambda kind, i, uv: (kind, i, 2, 0x6e657773, 1, 0x7675, uv)   # RPM: on, microvolts
    return node('usb-start', [
        ('interrupt', u32(131)),                                        # the controller's (0401)
        ('AAPL,phandle', u32(0x55530100)),
        ('rpm-requests', u32(*ldo(0x626f646c, 1, 925000), *ldo(0x616f646c, 10, 1800000), *ldo(0x626f646c, 7, 3088000))),
        ('off', u32(*(v for t in off for v in t))),
        ('on', u32(*(v for t in on for v in t))),
    ])


def bluetooth_node():
    """The Bluetooth half of the WCN3990 (kernel 0363, sweet_bt.c) and what bluetoothd reads: 1 = plain H4 packets, the speed."""
    ldo = lambda i, uv: (0x616f646c, i, 2, 0x6e657773, 1, 0x7675, uv)       # RPM "ldoa": on, microvolts
    return node('bluetooth', [
        ('AAPL,phandle', u32(0x42540100)),
        ('compatible', cstr('lavender,wcn3990-bt')),
        ('device_type', cstr('bluetooth')),
        ('transport-encoding', u32(1)),
        ('transport-speed', u32(3000000)),
        ('uart', u32(0xc1af000, 0x200)),                                # BLSP2 UART1
        ('uart-spi', u32(113)),
        ('gic', u32(0x17a00000)),
        ('clock-regs', u32(0x100000, 0x27004, 0x2700c, 0x52004, 15)),   # GCC, branch, divider, bus vote and its bit
        ('pins', u32(0x03510000, 1, 0x03511000, 1, 0x03512000, 1, 0x03513000, 1)),      # GPIO 16 to 19, function
        # baud, the UART's divider code, the clock's source and divider, M, N
        ('uart-speeds', u32(2400, 0x44, 0x2100, 96, 15625, 115200, 0xee, 0x2100, 96, 15625, 3000000, 0xff, 0x118, 0, 0)),
        ('forgive-commands', u32(0x0c5b)),      # refused by the chip, fatal for bluetoothd: erroneous data reporting (calls)
        ('claim-commands', u32(18, 0x0c)),      # and missing in its list of commands: {byte, bits}
        ('unknown-command-bytes', u32(8)),      # data in our answers to Broadcom commands: without, bluetoothd waits for ever (0367)
        ('debug-handle', u32(0xedc)),           # the firmware's own log comes as data of this connection
        ('rpm-requests', u32(*ldo(9, 1800000), *ldo(6, 1304000), *ldo(19, 3312000))),
    ])


def sandbox_node():
    """Programs whose signature asks for one of these profiles are confined by the kernel (0344): they read messages of strangers."""
    return node('sweet-sandbox', [
        ('AAPL,phandle', u32(0x53425801)),
        ('confined-profiles', cstr('blastdoor-messages') + cstr('blastdoor-ids')),
    ])


def build(seed=None, qemu=False, highmem=False, native=False, midmem=False):
    """qemu=True: same tree, but with QEMU virt's GIC addresses and CNTFRQ (tools/qemu-sweet.py)."""
    phys_base, mem_size = ((MID_PHYS_BASE, MID_MEM_SIZE) if midmem else
                           (HIGH_PHYS_BASE, HIGH_MEM_SIZE) if highmem else (PHYS_BASE, MEM_SIZE))
    gicd, gicr, timebase = (QEMU_GICD, QEMU_GICR, QEMU_TIMEBASE) if qemu else (GICD, GICR, TIMEBASE)
    seed = seed if seed is not None else os.urandom(64)
    phandle = iter(range(1, 1000))
    ph = lambda: ('AAPL,phandle', u32(next(phandle)))

    chosen = node('chosen', [
        ph(),
        ('dram-base', u64(phys_base)),
        ('dram-size', u64(mem_size)),
        ('random-seed', seed),
        ('debug-enabled', u32(1)),
        ('firmware-version', cstr('topaz-shim')),
        ('system-firmware-version', cstr('topaz-shim')),
        # iBoot's SHA-384 of the boot manifest; /sbin/mount -P 1 exits unless
        # it exists (bind mounts /private/preboot/<hex>/usr/standalone/firmware,
        # tolerating a missing directory). Fixed stand-in value.
        ('boot-manifest-hash', BOOT_MANIFEST_HASH),
        # libimg4 (cryptexd) aborts "failed to get crypto algorithm" without
        # it; real A11+ device trees say sha2-384.
        ('crypto-hash-method', cstr('sha2-384')),
        # MobileGestalt's screen class: display-scale (u32, default 0) comes
        # from /chosen, the pixel size from IOMobileFramebuffer. Scale 0 makes
        # SpringBoard's FBSDisplayMode "infxinf@0x" invalid. 1080x2400 @3x =
        # 360x800 points (like iPhone X class devices).
        ('display-scale', u32(3)),
        # XNU derives IOPlatformUUID (gethostuuid) from these on arm; without
        # them CFPreferences cannot use kCFPreferencesCurrentHost (no ByHost
        # files), so e.g. DataMigration never records LastSystemVersion and
        # migrates on every boot. Synthetic ECID (not the phone's); chip-id
        # of the A11 that the iPhone X userland expects.
        ('unique-chip-id', struct.pack('<Q', SWEET_ECID)),
        ('chip-id', u32(0x8015)),
        # Security status as on a dev-fused, undemoted board (tuple 0,0,1,1):
        # MobileGestalt reads these from /chosen, and mobileactivationd's
        # DeviceType then takes its native "Hactivation" branch (state
        # Activated without an activation record; no SEP, no baseband here).
        ('certificate-production-status', u32(0)),
        ('effective-production-status-ap', u32(0)),
        ('certificate-security-mode', u32(1)),
        ('effective-security-mode-sep', u32(1)),
    ], [node('memory-map', [ph()]),
        # Local boot policy (kern_csr.c): SIP relaxed like `csrutil disable`
        # (lp-sip0: untrusted kexts, unrestricted FS, task_for_pid, kernel
        # debugger, dtrace, nvram), lp-sip1: unauthenticated (unsealed) root.
        # The iOS shared cache is in no trust cache, so dyld can only map it
        # with CSR_ALLOW_UNRESTRICTED_FS (vm_unix.c shared region checks).
        node('asmb', [ph(), ('lp-sip0', u64(0x6f)), ('lp-sip1', u32(1))])])

    # TOPAZ SMP: only the four Cortex-A73 (gold) cores, MPIDR 0x100-0x103:
    # the Kryo 260 Silver cores have no 16K granule, so the shim boots xnu
    # on gold CPU 0x100 and parks the silver cluster. One cluster. The kernel defaults to one
    # and uses cpus=N to select an initial prefix (N <= 8).
    # QEMU retains its original single-CPU tree: its MPIDRs differ from sweet.
    cpu_nodes = []
    for core in range(1 if qemu else 4):
        cpu_nodes.append(node(f'cpu{core}', [
            ph(),
            ('device_type', cstr('cpu')),
            ('compatible', cstr('qcom,kryo260') + cstr('qcom,kryo470') + cstr('ARM,v8')),
            ('reg', u32(core if qemu else 0x100 | core)),  # actual MPIDR Aff1:Aff0, NOT logical ID
            ('cpu-id', u32(core)),   # descriptive: XNU assigns IDs by DT order
            ('cluster-id', u32(0)),  # descriptive; see ml_parse_cpu_topology
            ('cluster-type', u32(0)),  # homogeneous CLUSTER_TYPE_SMP, not AMP
            ('die-cluster-id', u32(0)),
            ('cluster-core-id', u32(core)),
            ('l2-cache-id', u32(0)),  # gold L2
            ('l3-cache-id', u32(0)),
            ('state', cstr('running' if core == 0 else 'stopped')),
            ('timebase-frequency', u32(timebase)),
            ('clock-frequency', u32(2803200000)),
            ('bus-frequency', u32(100000000)),
            ('memory-frequency', u32(1866000000)),
            ('peripheral-frequency', u32(timebase)),
            ('fixed-frequency', u32(timebase)),
        ]))
    cpus = node('cpus', [ph(), ('#address-cells', u32(1)),
                         ('#size-cells', u32(0))], cpu_nodes)

    gic = node('gic', [
        ph(),
        ('compatible', cstr('arm,gic-v3')),
        ('interrupt-controller', b''),
        ('virtual-timer-intid', u32(QEMU_VTIMER_INTID if qemu else VTIMER_INTID)),
        ('reg', u64(gicd - SOC_BASE, GICD_SIZE, gicr - SOC_BASE, GICR_SIZE)),
    ])
    # lavender: no wlan/disp0. AppleCLCD::start (disp0) reads the SM6225
    # DSI/MDP at 0x05e94000/0x05e05000 and writes INTF1 0x05e6b000; on SDM660
    # that hangs the boot (first XNU boots stopped at a varying IOKit line).
    arm_io = node('arm-io', [
        ph(),
        ('device_type', cstr('sweet-io')),
        ('compatible', cstr('sweet-io') + cstr('arm-io')),
        ('#address-cells', u32(2)),
        ('#size-cells', u32(2)),
        ('ranges', u64(0, SOC_BASE, 0x100000000 - SOC_BASE)),
    ], [gic,
        # No hardware: watchdogd checks IODeviceTree:/arm-io/wdt for no-pmu and
        # otherwise crashes trying to set the PMU boot stage (customer builds
        # ignore the -wdt_no_pmu boot-arg).
        node('wdt', [ph(), ('no-pmu', u32(1))]),
        # Main display: IOMobileFramebuffer.framework counts /arm-io children
        # with this device_type and reads the canvas size from the node
        # (the presented iPhone X size, see SweetFramebuffer.cpp);
        # the kernel's AppleCLCD matches the compatible string.
        # launchd starts wifid only when the device tree has a "wlan" node
        # (com.apple.wifid _LimitLoadToDeviceTree = wlan, marconi-wifi)
        node('wlan', [
            ph(),
            ('device_type', cstr('wlan')),
            ('compatible', cstr('topaz,wcn3988')),
        ]),
        node('disp0', [
            ph(),
            ('device_type', cstr('display-subsystem')),
            ('compatible', cstr('sweet,display')),
            # --native: present the real 1080x2400 panel (needed for direct MDP scanout,
            # which must match the canvas: sweetfb_native=1 with a 1125x2436 canvas makes
            # backboardd ask for a hardware scaler that does not exist)
            ('canvas-width', u32(1080 if native else 1125)),
            ('canvas-height', u32(2400 if native else 2436)),
        ])])
    if lavender:
        # lavender: no wlan. disp0 stays with "no-mdp" (kernel 0157): AppleCLCD
        # then maps no display registers and copies frames into the ABL
        # splash framebuffer, which the SDM660 MDP keeps scanning out.
        arm_io.children = [c for c in arm_io.children
                           if c.props[0][2] != cstr('wlan')]
        for c in arm_io.children:
            if c.props[0][2] == cstr('disp0'):
                c.props.append(('no-mdp', 0, u32(1)))
        arm_io.children.append(isp_node())

    fbcon = node('sweet-fbcon', [
        ph(),
        ('reg', u64(FB, FB_SIZE)),
        ('width', u32(FB_W)),
        ('height', u32(FB_H)),
        ('stride', u32(FB_STRIDE)),
    ])

    # lavender (patch 0141): xnu appends its console to the Linux ramoops
    # console zone (shim/console.h PSTORE_BASE/SIZE); recovery shows it as
    # /sys/fs/pstore/console-ramoops-0 after a warm reset.
    pstore = node('sweet-pstore', [ph(), ('reg', u64(0xa0000000, 0x200000))])

    # bsd/dev/sweet_ufs.c: the UFS host ABL leaves running (absolute physical reg).
    ufs = node('sweet-ufs', [
        ph(),
        ('compatible', cstr('qcom,ufshc')),
        ('reg', u64(UFS, UFS_SIZE)),
    ])

    # lavender: the IPA between the modem and the network (kernel 0339). Addresses, streams and
    # clock as in the phone's own FDT (qcom,ipa@14780000); pipes and memory map are those of IPA v2.6L.
    ipa, baseband = ipa_node(), baseband_node()

    # pmap_compute_max_asids requires the node even when no overrides are set.
    # An absent pmap-max-asids property selects XNU's own MAX_ASIDS default.
    # No effaceable storage: keybagd then reads /private/var/keybags/systembag.kb
    # as a plain plist instead of decrypting it with the effaceable key.
    defaults = node('defaults', [ph(), ('no-effaceable-storage', u32(1))])

    # MobileGestalt HomeButtonType = IODeviceTree:/buttons home-button-type
    # (D22AP: 2, no Home button; absent = 0 = Home-button device).
    buttons = node('buttons', [
        ph(),
        ('button-names', cstr('volup') + cstr('voldown') + cstr('hold')),
        ('home-button-type', u32(2)),
        ('opposed-power-vol-buttons', u32(1)),
    ])

    product_props = d22ap_product()
    # Our framebuffer is sRGB 8-bit. With the iPhone X's 'P3' MobileGestalt says
    # HasExtendedColorDisplay and WebKit renders page tiles into 10-bit surfaces
    # ('w30r', 'b3a8') that this kernel does not provide: Safari pages stay blank.
    if product_props:
        product_props = [(k, cstr('sRGB') if k == 'artwork-display-gamut' else v) for k, v in product_props]
    product = [node('product', [ph()] + product_props)] if product_props else []

    # Identity of the iPhone X whose userland runs here: compatible[0] is
    # hw.model/hw.target (D22AP), model is hw.machine/hw.product
    # (iPhone10,3). 'xiaomi,sweet' and qcom,kryo470 stay because the
    # SweetPlatformExpert and CPU IONameMatch still use them.
    return node('device-tree', [
        ph(),
        ('compatible', cstr('D22AP') + cstr('iPhone10,3') + (cstr('xiaomi,lavender') if lavender else cstr('xiaomi,topaz')) + cstr('xiaomi,sweet') + cstr('qcom,khaje') + cstr('AppleARM')),
        ('model', cstr('iPhone10,3')),
        ('target-type', cstr('D22')),
        ('target-sub-type', cstr('D22AP')),
        ('manufacturer', cstr('Apple Inc.')),
        ('#address-cells', u32(2)),
        ('#size-cells', u32(2)),
    ], [chosen, defaults, cpus, arm_io, fbcon, buttons] + product + ([pstore, ipa, baseband, sandbox_node(), memory_share_node(), torch_node(), backlight_node(), usb_start_node(), gpu_speed_node(), bluetooth_node(), camera_node(), video_node(), sd_card_node(), touch_node(), cpu_boost_node()] if lavender else [] if qemu else [ufs]))


if __name__ == '__main__':
    if '--lavender' in sys.argv:
        globals().update(LAVENDER, lavender=True)
    root = build(qemu='--qemu' in sys.argv, highmem='--highmem' in sys.argv,
                 native='--native' in sys.argv, midmem='--midmem' in sys.argv)
    blob = adt.serialize(root)
    open(sys.argv[1], 'wb').write(blob)
    if '--dump' in sys.argv:
        adt.dump(adt.parse(blob)[0])
    print(f'{sys.argv[1]}: {len(blob)} bytes', file=sys.stderr)
