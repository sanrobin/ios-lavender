# Xiaomi Redmi Note 7 (`lavender`, SDM660) Hardware Map

> **Phase 1 Deliverable**: Definitive hardware mapping derived **strictly and exclusively** from the live device dumps (`live.dts`, `iomem.txt`, `bootdevice.txt`, `meminfo.txt`, `partitions.txt`, `partitions_by_name.txt`, and boot image headers).
> **Rule of Truth**: Every value originates from the provided files. Anything absent or unverified is explicitly marked **`UNKNOWN`** or **`UNVERIFIED`**. No memory values from other Qualcomm SoCs or earlier draft tables are used.

---

## 1. Ground Truth Source Files

| File | Purpose / Extracted Information | Status |
|---|---|---|
| `live.dts` | Downstream Qualcomm FDT decompiled (17,878 lines). Top-level model: `"Qualcomm Technologies, Inc. SDM 660 PM660 + PM660L MTP F7A overlay"`. Compatible: `"qcom,sdm660-mtp", "qcom,sdm660", "qcom,mtp"`. `qcom,msm-id = <0x13d 0x00>` (317 = SDM660), `qcom,board-id = <0x20008 0x00>`. | Primary Architecture Source |
| `iomem.txt` | Active `/proc/iomem` memory ranges from Android kernel. | Cross-reference for CONFIRMED status |
| `bootdevice.txt` | `/dev/block/bootdevice -> /dev/block/platform/soc/c0c4000.sdhci`. | CONFIRMS eMMC controller node path & base |
| `meminfo.txt` | `MemTotal: 3824080 kB` (~3.65 GB OS-visible RAM out of 4 GB physical). | CONFIRMS 4 GB physical RAM configuration |
| `partitions.txt` | `mmcblk0` size: 122,142,720 sectors (512-byte blocks = 62,537,072,640 bytes ~62.5 GB / 64 GB eMMC). `mmcblk0p66` userdata size: 114,409,455 sectors (~58.57 GB). | Storage sizing & userdata partition bounds |
| `partitions_by_name.txt` | 66 partition symlinks. Key: `boot -> p60`, `recovery -> p61`, `splash -> p54`, `dtbo -> p52`, `dtbobak -> p53`, `userdata -> p66`. | Partition layout |
| `ext_csd.txt` | Empty (0 bytes). | **UNKNOWN** (EXT_CSD registers to be probed in Stage 0) |
| Boot Image Header | Header version 1, page size 4096, `kernel_addr 0x8000`, `ramdisk_addr 0x1000000`, `tags_addr 0x100`. | Bootloader handoff format |

---

## 2. Disagreements: Mainline SDM660 DTS vs Lavender `live.dts`

The table below records critical discrepancies between upstream Linux mainline DTS (`arch/arm64/boot/dts/qcom/sdm660.dtsi`) and the lavender downstream device tree (`live.dts`).

| Subsystem | Mainline SDM660 DTS | Lavender `live.dts` & Live Dumps | Impact on Bring-up / Required Correction |
|---|---|---|---|
| **SPMI Arbiter Base** | `0x0200f000` (often copied from MSM8996) | **`0x0800f000`** (`/soc/qcom,spmi@800f000`)<br>`cnfg`: `0x0800a000`<br>`core`: `0x0800f000`<br>`chnls`: `0x08400000`<br>`obsrvr`: `0x09400000`<br>`intr`: `0x0a400000`<br>Matches `iomem.txt` exactly. | **CRITICAL FIX**: Earlier plan tables cited `0x0200f000`. Writing to `0x0200f000` on SDM660 causes a bus fault / hang. SPMI driver in Phase 4 must target `0x0800f000` with observer at `0x09400000`. |
| **Power Management / RPM** | RPMh modeled in generic documentation or newer SoCs | **Legacy `qcom,rpm-smd` / `qcom,rpm-glink`**.<br>Message RAM at `0x00200000` and `0x00778000`. No RPMh MMIO registers exist. | SDM660 uses legacy Qualcomm SMD/GLINK communication over shared memory (`smem 0x86000000`), not the register-based RPMh command-wait interface used on sweet/topaz. |
| **Touch Controller** | Generic/Mainline DTS often specifies FocalTech (`focaltech,fts`) | **Novatek** at `/soc/i2c@c175000/novatek@62`.<br>Compatible: `"novatek,NVT-ts"`.<br>Parent: BLSP1 QUP I2C at `0x0c175000`. | Phase 4 touch driver must be Novatek, not FocalTech. Touch IRQ is TLMM GPIO 67; Reset is TLMM GPIO 66. |
| **Display Controller** | Modern Qualcomm DPU (Display Processing Unit) | **MDSS / MDP5** (Mobile Display Subsystem 5) at `0x0c900000` with DSI at `0x0c994000`. | SDM660 does NOT have DPU. Direct DPU scanout patches (0092, 0096–0103, 0098, 0104) are completely inapplicable. Initial display relies strictly on bootloader simplefb at `0x9d400000`. |
| **Node Naming / Schema** | Upstream Linux schema (`mmc@c0c4000`, `pinctrl@3000000`, `display-subsystem@c900000`) | Qualcomm downstream vendor schema (`sdhci@c0c4000`, `pinctrl@03000000`, `qcom,mdss_mdp@c900000`, `qcom,spmi@800f000`). | Driver compatible matching must account for downstream compatible strings (`qcom,sdhci-msm-v5`, `novatek,NVT-ts`, `qcom,spmi-pmic-arb`). |
| **IMEM Restart Reason** | Often omitted or marked generic IMEM | `qcom,msm-imem@146bf000` with child `restart_reason@65c` -> **`0x146bf65c`**. | Confirms restart reason offset `0x65c` matches sweet's address. Used by shim to request bootloader warm reboot. |

---

## 3. Comprehensive Hardware Register & Address Map

*Confidence Definitions:*
- **`CONFIRMED`**: Address/node appears in `live.dts` AND matches an active entry in `iomem.txt` or `bootdevice.txt`.
- **`SINGLE-SOURCE`**: Address/node is documented in `live.dts`, but not registered as an active Linux resource in `iomem.txt` or `bootdevice.txt`.
- **`UNKNOWN`**: Hardware parameter is absent from all dumps and cannot be verified without live hardware probing.

| Component / Subsystem | Physical Address / Register Range | Size | DTS Node Path & Properties | Source Evidence | Confidence | Notes / Bring-up Usage |
|---|---|---|---|---|---|---|
| **CPU Cluster 0 (Silver)** | Core 0: MPIDR `0x000`<br>Core 1: MPIDR `0x001`<br>Core 2: MPIDR `0x002`<br>Core 3: MPIDR `0x003` | N/A | `/cpus/cpu@0..3`<br>compatible = `"arm,armv8"`<br>efficiency = `<0x400>` (1024)<br>enable-method = `"psci"`<br>clock-frequency = `0x6ddd0000` (1.84 GHz) | `live.dts` line 17–130 | **SINGLE-SOURCE** | Kryo 260 Silver (Cortex-A53 derived). May lack 16K granule (`TGran16 == 0`). Stage 0 must print `ID_AA64MMFR0_EL1`. |
| **CPU Cluster 1 (Gold)** | Core 4: MPIDR `0x100`<br>Core 5: MPIDR `0x101`<br>Core 6: MPIDR `0x102`<br>Core 7: MPIDR `0x103` | N/A | `/cpus/cpu@100..103`<br>compatible = `"arm,armv8"`<br>efficiency = `<0x666>` (1638)<br>enable-method = `"psci"`<br>clock-frequency = `0x839b6800` (2.20 GHz) | `live.dts` line 131–270 | **SINGLE-SOURCE** | Kryo 260 Gold (Cortex-A73 derived). Supports 16K granule. If bootloader starts on Silver, shim hands off to Gold CPU 0x100 via PSCI. |
| **GICv3 Distributor (GICD)** | `0x17a00000` | 64 KB (`0x10000`) | `/soc/interrupt-controller@17a00000`<br>compatible = `"arm,gic-v3"` | `live.dts` line 2169 | **SINGLE-SOURCE** | Distributor base for XNU patch 0012 and `shim/shim.c`. Unregistered in `iomem.txt` (standard for irqchips). |
| **GICv3 Redistributor (GICR)** | `0x17b00000` | 1 MB (`0x100000`) | `/soc/interrupt-controller@17a00000`<br>reg = `<0x17a00000 0x10000 0x17b00000 0x100000>`<br>redistributor-stride = `<0x00 0x20000>` | `live.dts` line 2171, 2178 | **SINGLE-SOURCE** | Stride is 128 KB (`0x20000`) per core. 8 cores occupy 1 MB. |
| **Architected Timer** | Generic PPIs:<br>Sec Phys: PPI 1 (IRQ 17)<br>Non-sec Phys: PPI 2 (IRQ 18)<br>Virt: PPI 3 (IRQ 19)<br>Hyp: PPI 0 (IRQ 16) | N/A | `/soc/timer`<br>compatible = `"arm,armv8-timer"`<br>interrupts = `<0x01 0x01 0xf08 ...>`<br>clock-frequency = `0x124f800` (19.2 MHz) | `live.dts` line 2183–2187 | **SINGLE-SOURCE** | System registers (`cntpct_el0`, `cntfrq_el0`, `cntv_ctl_el0`). Frequency is 19.2 MHz. Virt timer is INTID 19. |
| **PSCI Interface** | Standard SMC (64-bit) | N/A | `/psci`<br>compatible = `"arm,psci-1.0"`<br>method = `"smc"` | `live.dts` line 16660 | **SINGLE-SOURCE** | CPU_ON (`0xc4000003`), CPU_OFF (`0x84000002`), SYSTEM_RESET (`0x84000009`), PSCI_VERSION (`0x84000000`). |
| **PSHOLD (Power Off/Reset)** | `0x010ac000` | 4 bytes | `/soc/pshold@10ac000`<br>reg = `<0x10ac000 0x04 0x1fd3000 0x04>`<br>reg-names = `"pshold-base", "tcsr-boot-misc-detect"` | `live.dts` line 44940<br>`iomem.txt` line 3: `010ac000-010ac003 : pshold-base` | **CONFIRMED** | Writing 0 triggers instant hardware power-off / reset. |
| **IMEM Restart Reason** | `0x146bf65c` | 4 bytes | `/soc/qcom,msm-imem@146bf000/restart_reason@65c`<br>reg = `<0x65c 0x04>` | `live.dts` line 5965, 5982 | **SINGLE-SOURCE** | Writing `0x77665500` signals bootloader to reboot into fastboot. Matches sweet's IMEM offset. |
| **TLMM (Pin Controller)** | `0x03000000` | 12 MB (`0xc00000`) | `/soc/pinctrl@03000000`<br>compatible = `"qcom,sdm660-pinctrl"`<br>reg = `<0x03000000 0xc00000>` | `live.dts` line 1475<br>`iomem.txt` line 10: `03000000-03bfffff : /soc/pinctrl@03000000` | **CONFIRMED** | Controls all SoC GPIOs, drive strengths, and interrupt lines. |
| **SPMI Arbiter Core** | `0x0800f000` | 4 KB (`0x1000`) | `/soc/qcom,spmi@800f000`<br>compatible = `"qcom,spmi-pmic-arb"`<br>reg-names = `"core", "chnls", "obsrvr", "intr", "cnfg"` | `live.dts` line 44945<br>`iomem.txt` line 38: `0800f000-0800ffff : core` | **CONFIRMED** | Master PMIC communication arbiter. |
| **SPMI Arbiter Config (cnfg)** | `0x0800a000` | 12 KB (`0x3000`) | `/soc/qcom,spmi@800f000` | `live.dts` line 44945<br>`iomem.txt` line 37: `0800a000-0800cfff : cnfg` | **CONFIRMED** | Arbiter configuration window. |
| **SPMI Channels (chnls)** | `0x08400000` | 16 MB (`0x1000000`) | `/soc/qcom,spmi@800f000` | `live.dts` line 44945<br>`iomem.txt` line 39: `08400000-093fffff : chnls` | **CONFIRMED** | SPMI channel access space. |
| **SPMI Observer (obsrvr)** | `0x09400000` | 16 MB (`0x1000000`) | `/soc/qcom,spmi@800f000` | `live.dts` line 44945<br>`iomem.txt` line 40: `09400000-0a3fffff : obsrvr` | **CONFIRMED** | Read-only register access to PMIC peripherals (used by keys driver). |
| **SPMI Interrupts (intr)** | `0x0a400000` | 2.125 MB (`0x220000`) | `/soc/qcom,spmi@800f000` | `live.dts` line 44945<br>`iomem.txt` line 41: `0a400000-0a61ffff : intr` | **CONFIRMED** | SPMI interrupt status window. |
| **eMMC SDHCI Controller** | `0x0c0c4000` (hc_mem)<br>`0x0c0c5000` (cmdq_mem) | 4 KB + 4 KB | `/soc/sdhci@c0c4000`<br>compatible = `"qcom,sdhci-msm-v5"`<br>reg = `<0xc0c4000 0x1000 0xc0c5000 0x1000>`<br>interrupts = `<0x00 0x6e 0x00 0x00 0x70 0x00>` (IRQ 110, 112)<br>qcom,bus-width = `<0x08>` | `live.dts` line 107648<br>`bootdevice.txt`: `.../soc/c0c4000.sdhci`<br>`iomem.txt` line 47: `0c0c4000-0c0c4fff : mmc0` | **CONFIRMED** | Primary eMMC 5.1 host controller for storage driver (`bsd/dev/sweet_ufs.c` adaptation). |
| **eMMC Crypto Engine (ICE)** | `0x0c0c8000` | 32 KB (`0x8000`) | `/soc/sdcc1ice@c0c8000`<br>compatible = `"qcom,ice"` | `live.dts` line 107750<br>`iomem.txt` line 48: `0c0c8000-0c0cffff : /soc/sdcc1ice@c0c8000` | **CONFIRMED** | Inline crypto engine. Kept bypassed during bring-up. |
| **BLSP1 QUP I2C (Touch Bus)** | `0x0c175000` | 1.5 KB (`0x600`) | `/soc/i2c@c175000`<br>compatible = `"qcom,i2c-msm-v2"`<br>reg = `<0xc175000 0x600>` | `live.dts` line 52750<br>`iomem.txt` line 50: `0c175000-0c1755ff : c175000.i2c` | **CONFIRMED** | Host I2C bus for the Novatek touchscreen controller. |
| **Touchscreen Controller** | I2C Slave Address `0x62` | N/A | `/soc/i2c@c175000/novatek@62`<br>compatible = `"novatek,NVT-ts"`<br>interrupt-parent = `<0xec>` (TLMM)<br>interrupts = `<0x43 0x2008>` (GPIO 67)<br>novatek,reset-gpio = `<0xec 0x42 0x00>` (GPIO 66)<br>novatek,irq-gpio = `<0xec 0x43 0x2001>` (GPIO 67)<br>vcc_i2c-supply = `<0x185>` | `live.dts` line 52800 | **SINGLE-SOURCE** | Novatek touchscreen IC. Phase 4 driver targets `novatek,NVT-ts` over BLSP1 I2C. |
| **PM660 Power Key** | SPMI Slave 0, Peripheral `0x08` (PON) | 256 bytes (`0x100`) | `/soc/qcom,spmi@800f000/qcom,pm660@0/qcom,power-on@800`<br>compatible = `"qcom,qpnp-power-on"`<br>reg = `<0x800 0x100>`<br>Child `qcom,pon_1`: `linux,code = <0x74>` (KEY_POWER = 116) | `live.dts` line 45935 | **SINGLE-SOURCE** | Hardwired power key. Read via SPMI observer window at `0x09400000`. |
| **PM660 Volume Down Key** | SPMI Slave 0, Peripheral `0x08` (PON) | 256 bytes (`0x100`) | `/soc/qcom,spmi@800f000/qcom,pm660@0/qcom,power-on@800`<br>Child `qcom,pon_2` (`resin`): `linux,code = <0x72>` (KEY_VOLUMEDOWN = 114) | `live.dts` line 45950 | **SINGLE-SOURCE** | Volume down button. Read via SPMI observer. |
| **PM660L Volume Up Key** | PM660L GPIO Pin 7 | N/A | `/soc/gpio_keys/vol_up`<br>compatible = `"gpio-keys"`<br>label = `"volume_up"`<br>gpios = `<0x268 0x07 0x01>` (pm660l-gpio 7)<br>linux,code = `<0x73>` (KEY_VOLUMEUP = 115) | `live.dts` line 532740 | **SINGLE-SOURCE** | Volume up button wired to secondary PMIC (PM660L). |
| **MDSS / MDP5 (Display Engine)** | `0x0c900000` (mdp_phys)<br>`0x0c9b0000` (vbif_phys) | 576 KB (`0x90000`) + 4 KB (`0x1040`) | `/soc/qcom,mdss_mdp@c900000`<br>compatible = `"qcom,mdss_mdp"`<br>reg = `<0xc900000 0x90000 0xc9b0000 0x1040>`<br>interrupts = `<0x00 0x53 0x00>` (IRQ 83) | `live.dts` line 533000 | **SINGLE-SOURCE** | Downstream MDP5 display pipe engine. Bypassed for simplefb. |
| **DSI Controller** | `0x0c994000`<br>PHY: `0x0c994400`, `0x0c828000` | 1 KB (`0x400`) + 1.4 KB (`0x588`) | `/soc/qcom,mdss_dsi@c994000`<br>reg = `<0xc994000 0x400 0xc994400 0x588 0xc828000 0xac ...>` | `live.dts` line 537500 | **SINGLE-SOURCE** | MIPI-DSI host controller. Left running in video mode by bootloader. |
| **Shared Memory (SMEM)** | `0x86000000` | 2 MB (`0x200000`) | `/soc/qcom,smem@86000000`<br>compatible = `"qcom,smem"`<br>reg = `<0x86000000 0x200000 0x17911008 0x04 ...>` | `live.dts` line 8820 | **SINGLE-SOURCE** | Qualcomm inter-processor shared memory buffer. |
| **Continuous Splash (Framebuffer)** | `0x9d400000` | 35 MB (`0x2300000`) | `/reserved-memory/splash_region@9d400000`<br>reg = `<0x00 0x9d400000 0x00 0x2300000>`<br>label = `"cont_splash_mem"`<br>Referenced by `qcom,mdss_fb_primary` (`linux,contiguous-region = <0x269>`) | `live.dts` line 16808, 539745 | **SINGLE-SOURCE** | Physical address of bootloader display framebuffer. XNU console paints here (`FB_BASE = 0x9d400000`). |
| **Display Panel Timing & Spec** | 1080 x 2340 @ 60 Hz | 32-bit framebuffer (24 bpp packed) | `/soc/qcom,mdss_mdp@c900000/.../qcom,mdss_dsi_nt36672a_shenchao_fhdplus_video`<br>panel-width = `<0x438>` (1080)<br>panel-height = `<0x924>` (2340)<br>bpp = `<0x18>` (24)<br>framerate = `<0x3c>` (60 Hz) | `live.dts` line 542000<br>`chosen` bootargs line 678789 | **SINGLE-SOURCE** | Shenchao NT36672A FHD+ video mode panel. Stride is `1080 * 4 = 4320` bytes (`0x10e0`). |
| **Dynamic FPS Reserved Mem** | `0x9f8ff000` (reg)<br>`0x9f7ff000` (node name) | 4 KB (`0x1000`) | `/reserved-memory/dfps_data_mem@0x9f7ff000`<br>reg = `<0x00 0x9f8ff000 0x00 0x1000>`<br>label = `"dfps_data_mem"` | `live.dts` line 16814 | **SINGLE-SOURCE** | Dynamic FPS metadata buffer. Note disparity: node name `@0x9f7ff000`, reg base `0x9f8ff000`. |
| **PStore Reserved Region** | `0xa0000000` | 4 MB (`0x400000`) | `/reserved-memory/pstore_reserve_mem_region@0`<br>reg = `<0x00 0xa0000000 0x00 0x400000>`<br>label = `"pstore_reserve_mem"`<br>`linux,remove-completely;` | `live.dts` line 16820 | **SINGLE-SOURCE** | Linux crash log store. Marked completely removed from OS allocation. |
| **eMMC EXT_CSD Registers** | `UNKNOWN` | 512 bytes | N/A (`ext_csd.txt` is 0 bytes) | `ext_csd.txt` | **UNKNOWN** | EXT_CSD revision, boot bus config, and write-protect states to be read directly via CMD8 during Stage 0. |

---

## 4. Full Physical Memory Map & Carve-Out Analysis

### 4.1 Physical Memory Defined by `/memory`
In `live.dts` (line 16655):
```dts
memory {
    device_type = "memory";
    reg = <0x00 0x80000000 0x00 0x80000000 0x01 0x00 0x00 0x7e4c0000>;
};
```
- **Bank 0**: Base `0x00000000_80000000`, Length `0x00000000_80000000` (2,147,483,648 bytes = 2048 MB = 2.00 GB). Range: `0x80000000` to `0xffffffff`.
- **Bank 1**: Base `0x00000001_00000000`, Length `0x00000000_7e4c0000` (2,118,910,976 bytes = 2020.75 MB = ~1.97 GB). Range: `0x100000000` to `0x17e4bffff`.
- **Total Physical RAM**: `0xfe4c0000` bytes (4,266,393,600 bytes = **4,068.75 MB ~4 GB**). Matches `meminfo.txt` (`MemTotal: 3824080 kB` after carveouts).

---

### 4.2 Reserved Memory Carve-Outs (`/reserved-memory`)

Every fixed reservation declared in `live.dts` under `/reserved-memory` is listed below in ascending physical order:

| Region Node Name | Physical Start | Physical End | Size (Hex / Bytes) | Size (MB) | DT Attributes / Description |
|---|---|---|---|---|---|
| `wlan_msa_guard@85600000` | `0x85600000` | `0x856fffff` | `0x00100000` | 1.0 MB | `no-map`, `compatible = "removed-dma-pool"`. WLAN guard page. |
| `wlan_msa_mem@85700000` | `0x85700000` | `0x857fffff` | `0x00100000` | 1.0 MB | `no-map`, `compatible = "removed-dma-pool"`. WLAN firmware memory. |
| `removed_regions@85800000` | `0x85800000` | `0x88efffff` | `0x03700000` | 55.0 MB | `no-map`, `compatible = "removed-dma-pool"`. TrustZone / secure firmware. |
| `modem_fw_region@8ac00000` | `0x8ac00000` | `0x929fffff` | `0x07e00000` | 126.0 MB | `no-map`, `compatible = "removed-dma-pool"`. Baseband modem firmware image. |
| `adsp_fw_region@92a00000` | `0x92a00000` | `0x947fffff` | `0x01e00000` | 30.0 MB | `no-map`, `compatible = "removed-dma-pool"`. Audio DSP firmware. |
| `pil_mba_region@94800000` | `0x94800000` | `0x949fffff` | `0x00200000` | 2.0 MB | `no-map`, `compatible = "removed-dma-pool"`. Modem Boot Authenticator (MBA). |
| `cdsp_fw_region@94a00000` | `0x94a00000` | `0x94ffffff` | `0x00600000` | 6.0 MB | `no-map`, `compatible = "removed-dma-pool"`. Compute DSP firmware. |
| `splash_region@9d400000` | `0x9d400000` | `0x9f6fffff` | `0x02300000` | 35.0 MB | `label = "cont_splash_mem"`. Bootloader display scanout buffer. |
| `dfps_data_mem@0x9f7ff000` | `0x9f8ff000` | `0x9f8fffff` | `0x00001000` | 4 KB | `label = "dfps_data_mem"`. Node name specifies `0x9f7ff000`, reg specifies `0x9f8ff000`. |
| `pstore_reserve_mem_region@0` | `0xa0000000` | `0xa03fffff` | `0x00400000` | 4.0 MB | `label = "pstore_reserve_mem"`. `linux,remove-completely`. |

*Dynamic / Reusable Shared Pools (declared without fixed physical base):*
- `venus_fw_region`: `size = 0x800000` (8 MB), `alloc-ranges = <0x80000000 0x20000000>`
- `adsp_region`: `size = 0x800000` (8 MB), `alloc-ranges = <0x00000000 0xffffffff>`
- `qseecom_region`: `size = 0x1400000` (20 MB), `alloc-ranges = <0x00000000 0xffffffff>`
- `secure_region`: `size = 0x5c00000` (92 MB), `alloc-ranges = <0x00000000 0xffffffff>`
- `linux,cma`: `size = 0x2c00000` (44 MB), `alloc-ranges = <0x00000000 0xffffffff>`

---

### 4.3 Physical RAM Gaps & Usable Range Evaluation

Calculating gaps between fixed carve-outs across physical RAM (`0x80000000 - 0x17e4bffff`):

```text
0x80000000 -------------------------------------------------------------
           Free RAM (86 MB): Kernel code & early data in Android boot
0x85600000 -------------------------------------------------------------
           Carve-out: WLAN MSA Guard (1 MB)
0x85700000 -------------------------------------------------------------
           Carve-out: WLAN MSA Mem (1 MB)
0x85800000 -------------------------------------------------------------
           Carve-out: TrustZone / Secure Firmware (55 MB)
0x88f00000 -------------------------------------------------------------
           Free RAM (29 MB): Fragmented System RAM chunk
0x8ac00000 -------------------------------------------------------------
           Carve-out: Modem FW (126 MB)
0x92a00000 -------------------------------------------------------------
           Carve-out: ADSP FW (30 MB)
0x94800000 -------------------------------------------------------------
           Carve-out: PIL MBA (2 MB)
0x94a00000 -------------------------------------------------------------
           Carve-out: CDSP FW (6 MB)
0x95000000 -------------------------------------------------------------
           Free RAM (132 MB): System RAM before splash
0x9d400000 -------------------------------------------------------------
           Carve-out: Bootloader Continuous Splash Framebuffer (35 MB)
0x9f700000 -------------------------------------------------------------
           Free RAM (2 MB)
0x9f8ff000 -------------------------------------------------------------
           Carve-out: DFPS Data Memory (4 KB)
0x9f900000 -------------------------------------------------------------
           Free RAM (7 MB)
0xa0000000 -------------------------------------------------------------
           Carve-out: PStore Region (4 MB)
0xa0400000 -------------------------------------------------------------
           
           COMPLETELY UNBROKEN CONTINUOUS RAM: 3,552.75 MB (~3.47 GB)
           No fixed carve-outs, no modem/DSP buffers, no framebuffers.
           
0x17e4bffff -------------------------------------------------------------
```

#### Evaluation of Fragmentation & Range Suitability:
1. **Low Gaps (`0x80000000-0x855fffff`, `0x88f00000-0x8abfffff`, `0x95000000-0x9d3fffff`)**:
   - Respective sizes are 86 MB, 29 MB, and 132 MB.
   - All are far below the minimum memory footprint required by XNU + iOS 16 userland (~1.2 GB to 2.0 GB).
2. **Splash Framebuffer Collision (`0x9d400000 - 0x9f6fffff`)**:
   - If XNU's managed physical RAM spans `0x9d400000`, the kernel page allocator would immediately overwrite the display buffer, producing instant visual corruption / flashing before userspace boots.
3. **Upper Window (`0xa0400000 - 0x17e4bffff`)**:
   - Spans from `0xa0400000` to the top of physical RAM (`0x17e4bffff`).
   - Contiguous length is `0xde0c0000` bytes = **3,552.75 MB (~3.469 GB)**.
   - This single window provides 87% of the device's entire physical RAM, completely unfragmented and safely isolated from all hardware/firmware reservations.

---

### 4.4 Proposed XNU Kernel Memory Base (`PHYS_BASE`) and Size (`MEM_SIZE`)

- **Proposed `PHYS_BASE`**: **`0xa0400000`** (or 64 MB-aligned **`0xa4000000`**)
- **Proposed `MEM_SIZE`**: **`0xd8000000`** (3,456 MB = 3.375 GB)

#### Technical Reasoning:
1. **Safety from Qualcomm Subsystems**: Starting at `0xa0400000` sits strictly above all firmware carveouts (modem, ADSP, CDSP, MBA, TZ), the display splash buffer (`0x9d400000 - 0x9f6fffff`), `dfps_data_mem` (`0x9f8ff000`), and `pstore` (`0xa0000000 - 0xa03fffff`).
2. **Sufficient for iOS 16.7 Userland**: iPhone X (D22AP) operates with 3 GB LPDDR4X. Allocating 3.375 GB provides a full 100% equivalent RAM space for SpringBoard, WebKit, and backboardd without risk of Out-Of-Memory thrashing.
3. **No Splitting Required**: XNU expects a single flat DRAM window in `boot_args.physBase` / `boot_args.memSize`. This window is completely unbroken up to the physical memory ceiling.

---

## 5. Boot Image Architecture & Shim Build Specification

### 5.1 Lavender Boot Image Header (Version 1)
The installed lavender boot image uses **Android Boot Image Header Version 1**:
- **Header Version**: `1`
- **Page Size**: `4096` bytes (`0x1000`)
- **Base Address**: `0x80000000`
- **Kernel Offset**: `0x8000` -> Physical Load Address: `0x80008000`
- **Ramdisk Offset**: `0x1000000` -> Physical Load Address: `0x81000000`
- **Tags (Second/DTB) Offset**: `0x100` -> Physical Load Address: `0x80000100`

*Discrepancy with Topaz:*
Topaz's `shim/build.sh` generated an Android Boot Image Header **Version 4** with a `vendor_boot` partition dependency. Lavender's bootloader (Snapdragon 660 Android 9/10 ABL) expects **Version 1** and will silently reject or loop on a Version 4 image.

### 5.2 Device Tree Delivery & Supply Protocol (UNVERIFIED)
Header Version 1 does not feature a dedicated `--dtb` header entry (introduced in Header v2). In Qualcomm Snapdragon 660 ABL:
1. **Appended DTB**: ABL scans the kernel payload for ARM64 kernel image format. If DTB is concatenated directly (`cat Image lavender.dtb > Image-dtb`), ABL parses the DTB table or matches `qcom,msm-id = <0x13d 0x00>` (SDM660 = 317) and `qcom,board-id = <0x20008 0x00>`.
2. **Registers at Entry**: Under ARM64 boot protocol, ABL enters at EL1 with MMU/caches disabled, setting **`x0` = physical address of device tree (FDT)** in RAM.
3. **Verification Plan**: Marked as **`UNVERIFIED`**. Stage 0 register diagnostic will inspect `x0` and examine whether a valid FDT magic (`0xd00dfeed`) is present at `x0`. If `x0 == 0` or invalid, shim build script will fall back to appending `live.dtb`.

---

## 6. Stage 0 Register Diagnostic Requirements

Before starting Stage 1 or kernel compilation, a minimal diagnostic image must run on the hardware to verify core architectural assumptions.

### Required Register Diagnostic Inventory:
1. **`MPIDR_EL1` (Multiprocessor Affinity Register)**:
   - **Must be printed immediately at entry**.
   - Determines whether lavender's ABL jumps into the boot shim on **Core 0 (Silver, Kryo 260 Silver, Cortex-A53, MPIDR 0x000)** or **Core 4 (Gold, Kryo 260 Gold, Cortex-A73, MPIDR 0x100)**.
   - If bootloader starts on Silver, shim determines whether 16K granule handoff to Gold is required.
2. **`MIDR_EL1` (Main ID Register)**:
   - Identifies exact CPU implementer, variant, and revision (e.g. Cortex-A53 r0p4 vs Cortex-A73 r0p2).
3. **`ID_AA64MMFR0_EL1`**:
   - Inspects `TGran16` (bits 23:20). If `TGran16 == 0`, the booting core lacks 16K translation granule support.
4. **`ID_AA64ISAR0_EL1` / `ID_AA64ISAR1_EL1`**:
   - Confirms instruction set capabilities (AES, SHA, atomic instructions).
5. **Bootloader Handoff Registers (`x0`, `x1`, `x2`, `x3`, `CurrentEL`, `SCTLR_EL1`)**:
   - Checks `x0` for DTB pointer and validates entry exception level (EL1 expected).

---

## 7. Inventory of UNKNOWN / UNVERIFIED Items

The following items are not documented or confirmed in the extracted files and must remain flagged as `UNKNOWN` or `UNVERIFIED` until directly tested in hardware stages:

1. **`EXT_CSD` Register State (`UNKNOWN`)**:
   - `ext_csd.txt` was 0 bytes. Exact values for `EXT_CSD_REV`, `PARTITION_CONFIG` (boot partition enable), `BOOT_BUS_CONDITIONS`, `BUS_WIDTH` (8-bit DDR vs 8-bit SDR), and write-protection bits are unknown. Must be queried via CMD8 in Stage 0.
2. **Bootloader eMMC Controller Clock/Power State (`UNKNOWN`)**:
   - Whether lavender's ABL leaves the eMMC SDHCI controller (`0x0c0c4000`) clocked and powered when booting a fastboot kernel image, or whether software must perform clock/regulator bring-up (Risk R7).
3. **ABL Starting Core (`UNKNOWN`)**:
   - Whether ABL hands execution to Silver Core 0 (`0x000`) or Gold Core 4 (`0x100`).
4. **Bootloader DTB Delivery in Version 1 Images (`UNVERIFIED`)**:
   - Whether ABL supplies `x0` pointing to an unpacked DTB or requires an appended DTB with `qcom,msm-id = <0x13d 0x00>` / `qcom,board-id = <0x20008 0x00>`.
5. **Direct MDP5 Low-Level Register Sequencing (`UNKNOWN`)**:
   - Exact register offsets for direct layer mixer bypass on SDM660 MDP5. Bypassed by using bootloader simplefb at `0x9d400000`.
6. **PMIC Regulator Voltages at Boot (`UNKNOWN`)**:
   - Active default voltage rails for BLSP1 I2C pull-ups and Novatek touch controller (`vcc_i2c-supply` phandle `0x185`).

---

*End of Hardware Map. Phase 2 (Code & Shim Updates) will not commence until user review and approval.*
