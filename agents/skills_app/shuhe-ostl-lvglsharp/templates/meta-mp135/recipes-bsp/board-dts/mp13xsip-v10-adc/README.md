# mp13xsip-v10 —— MP13xSIP V10

## 硬件

- SoC：STM32MP135F（MP13xSIP LQFP216 SIP 模块）
- DDR：256MB DDR3L（2Gb）
- 存储：eMMC（BGA153），eMMC 启动
- 以太网：2× Motorcomm YT8531C，RGMII；**千兆已跑通**
- 显示：50P FPC RGB LCD，800×480；**无 HDMI**
- PMIC：无（OP-TEE `CFG_STPMIC1=n`）
- 供电：+5V DC
- 依据：`docs/mp13/MP13xSIP_V10.pdf`、`stm32mp135d-256M-firmware`（千兆 golden reference）

## 文件说明（2026-11-12 起）

| 文件 | 内容 |
|---|---|
| `kernel.dts` | **源码形态**内核板级 DTS：ETH 千兆配置 + RGB LCD/背光 |
| `stm32mp135-test.dtsi` / `stm32mp131-test.dtsi` / `stm32mp133-test.dtsi` | 板级 SoC dtsi（源码形态，随内核一起安装） |
| `stm32mp13-test-pinctrl.dtsi` | 板级 pinmux（含 LTDC 28 根、PD3/TIM2_CH1 PWM2） |
| `u-boot.dts` | U-Boot 板级 DTS（256M golden flat DTS，含 ETH 千兆配置） |
| `u-boot.dtsi` | U-Boot overlay（按节点路径，eMMC/串口/GPIO bootph） |
| `tf-a.dts` | TF-A BL2 DTS（PLL4 VCO 1000MHz，`pqr=<7 29 5>`） |
| `tf-a-fw-config.dts` / `ddr.dtsi` | 256MB FW_CONFIG + 2Gb/533MHz DDR 参数 |
| `optee.dts` | OP-TEE DTS（PLL4 `pqr=<7 29 11>`，ETH ETZPC 放行） |
| `kernel.cfg` | 当前 6.6.129 全量内核配置 |
| `uboot.cfg` | U-Boot defconfig 片段（Motorcomm PHY、随机 MAC、版本标签） |

## 时钟：千兆 + LCD 共用一套 PLL4

| 输出 | 分频 | 频率 | 用途 |
|---|---|---|---|
| PLL4P | P=7（/8） | **125MHz** | ETH1/ETH2 RGMII（千兆） |
| PLL4Q | Q=29（/30） | **33.333MHz** | LTDC 像素时钟（800×480） |
| PLL4R | R=5/11 | 166.7/83.3MHz | 其它（未改） |

VCO = 1000MHz；`divmn=<2 124>`。**不要**再把 Q 改成 59（那是只跑 ETH 的旧值，LCD 只有 16.67MHz）。

## LCD 配置（统一时序 + LTDC 硬件方向，单 rootfs 多屏）

- 现有 J8 50P FPC 接口没有屏幕 ID/EEPROM/EDID 引脚，无法自动识别屏型；采用
  “同一 rootfs + 每屏一个 DTB”方案。**7"/5" 使用同一套 5" 公共时序**
  （33.333MHz、HSW36/HFP180/HBP40/VSW13/VFP22/VBP10，已在大屏和 5" 屏实板
  同时验证正常），只有 `/chosen` 中的方向/触摸配置不同：

  | DTB `/chosen` 属性 | 含义 | 7" | 5" |
  |---|---|---:|---:|
  | `v10,ltdc-rotation` | LTDC 硬件翻转（DRM plane rotation） | `0x21`（REFLECT_Y） | `0x01`（ROTATE_0） |
  | `v10,panel-flip-x` | 软件左右翻转 `GK_FLIP_X`（兼容旧内核） | 0 | 0 |
  | `v10,panel-flip-y` | 软件上下翻转 `GK_FLIP_Y`（兼容旧内核） | 0 | 0 |
  | `v10,panel-invert-x` | 触摸 X 反向 `GK_INVERT_X` | 0 | 0 |
  | `v10,panel-invert-y` | 触摸 Y 反向 `GK_INVERT_Y` | 1 | 0 |

- 内核补丁 `0006-v10-ltdc-panel-hardware-rotation.patch`（`drivers/gpu/drm/stm/ltdc.c`）
  在 probe 时读取 `/chosen/v10,ltdc-rotation`，将其 X/Y 反射位与 DRM plane
  rotation 组合后写入 LTDC 硬件：`0x21` = `ROTATE_0 | REFLECT_Y`（V 方向负 pitch
  + 底行首地址），`0x01` = 正常方向。`dmesg` 可见
  `[drm] panel hardware rotation 0x21`（7"）或 `0x1`（5"）。
- 硬件翻转后应用全部按正方向绘制（DTB 的 `panel-flip-x/y` 固定为 0），
  `v10-early-init` 仍按 DTB 生成 `/etc/v10-panel-flip`（含 `FLIP_*`/`INVERT_*`
  与 `GK_*`）供触摸反向和旧 DTB 回退使用；各 service 通过
  `EnvironmentFile=-/etc/v10-panel-flip`/脚本读取。当前 Yocto 镜像由
  `stm32mp-extlinux` 生成 `/extlinux/extlinux.conf`，`FDT` 指向
  `/stm32mp135f-mp13xsip-v10-adc.dtb`；`lcd-sync` 会解析实际 FDT 名并替换
  `/usr/share/v10-panel/panel-{5,7}.dtb`（同时兼容旧 `-dmaprio.dtb`）。
- 当前默认 `kernel.dts` 为 **5 寸小屏** `/chosen`（`v10,ltdc-rotation = <0x01>`、
  `v10,panel-invert-y = <0>`）；`panel-5.dtb` SHA256
  `1d93a8c79ed17d4e0ee921ec6675808560d67d9d086a20ef7de677f53af26da4`、
  `panel-7.dtb` SHA256 `a820df60230e3470f4b3a32e84076b56eb1b0b8f1b4c9674c6e617b6394da4e1`
  （2026-12-22 烧录前基线，经实板验证）。7" 用 `lcd-sync 7` 后 `reboot`。
- 兼容性：若旧 DTB 没有 `v10,ltdc-rotation`，内核硬件方向为 0，旧 `panel-flip`
  软件翻转仍可按原逻辑生效；若旧 DTB 没有 `panel-flip` 属性，early-init 回退读取
  现有 `/etc/v10-panel-flip`。

- 接口：24-bit RGB888，DE 模式，800×480
- 引脚：CLK=PD9、DE=PH9、HS=PH10、VS=PG4、PWM=**PD3(TIM2_CH1, AF3)**、PW_EN=**PD12**
- 背光：`pwm-backlight`，`&pwm2 0 50000 PWM_POLARITY_INVERTED`（20kHz，反相），`enable-gpios=<&gpiod 12>`；内核 DTB `default-brightness-level = 0` 防开机闪屏，`v10-early-init` 等 `fb0` 就绪后写 **brightness=2（2/10，亮度表 PWM 22/255 ≈ 8.6%）**
- 注意：当前默认亮度 2/10（HE050NA-01F 5" 实板和 7" 屏都可读）；旧板亮度 >6 时 RT9293 升压可能打嗝（整屏黑闪），新板可继续实测更高档位。`panel-backlight`/`panel-rgb` 的 `power-supply` 用 `v3v3_ao`（当前 SCMI 固件未暴露 `v3v3_sw`）；5V 1A 电源实测可带 5" 屏（亮度 2 档），5V 0.7A 在背光升压点亮时会掉压到约 2.7V 导致 eMMC 欠压读错/白屏，建议 5V ≥1A、最好 2A。
- 面板：`panel-dpi`，`data-mapping="rgb888"`，`panel-timing` 800×480@33.333MHz
- 这块板**没有 HDMI**：`&i2c1`、`sii9022`、`hdmi` 全部 disabled
- R79 是 NC：暂时只有 RC 上电复位；要软件复位需贴 R79 + PI2

## 千兆配置（来自 256M golden）

- ETH1/2 时钟源：`CLK_ETH1/2_PLL4P`，`assigned-clock-rates=125MHz`
- `phy-mode="rgmii-txid"`；PHY RX 延时 1950ps、TX 延时 0
- ETH1：复位 PA6，中断 PA14（低有效）
- ETH2：复位 **PA13**，中断 PA3（低有效）
- 不再声明错误的 `ethernet-phy-id0000.011a`（YT8521）；让驱动读真实 YT8531 ID
- **YT8531 的 RX/TX tap 不能只靠 DT**：内核 motorcomm 的 YT8531 分支不读
  `rx/tx-internal-delay-ps`；必须由 `recipes-core/phy-tune` 的
  `phy-tune.service` 在开机后写 `0xA012=0x00F0`、`0xA003=0x20F8`、
  `0xA00D=0x0180`、`0xA00E=0x0070`。否则 link 1000M 但 `rx_packets` 不增长、
  ARP incomplete、ping 全丢。
- 手动 `ip link set end0 down/up` 后，驱动的 `config_init` 会再次清掉延时，
  需要重跑 `/usr/bin/phy-tune.sh`。
- 静态 IP：**end0 10.0.0.101/24，end1 10.0.1.102/24**，`DHCP=no`，不设默认网关
  （`recipes-core/network-config`，与 256M 金标一致）。

## 已知问题 / 待上板验证

- 实板验证（2026-12-19 硬件翻转版）：7" 大屏与 5" HE050NA-01F 小屏均使用统一 5" 时序；
  7" DTB `v10,ltdc-rotation = <0x21>`（dmesg `panel hardware rotation 0x21`）方向/颜色/触摸正常；
  5" DTB `v10,ltdc-rotation = <0x01>`（dmesg `panel hardware rotation 0x1`）方向/颜色/触摸正常；
  rootfs 完全同一文件，启动耗时（logo 0.69 s / dashboard 0.74 s）保持不变。
- 背光默认 **2/10**（内核 DTB 默认 0，`v10-early-init` 在 fb0 就绪后点亮）；旧板亮度 >6 可能打嗝。
- PD3/TIM2_CH1 = **AF3**（已验证；AF1/AF2 都会导致 `invalid function`、PWM probe 失败）。
- `panel-dpi` 由 `panel-simple` 支持，内核配置已含。

## ADC 高速采集（当前 V10 ADC5 单端基线：SDR PB1/ch5 + SCOPE PF12/ch6）

- **当前实板是 ADC5 单端改造 V10（2026-12-22 烧录前基线，已恢复）**：
  - **SDR**：`PB1 = ADC1_INP5`，单端，`shuhe,channels = <5>`（默认 Fast channel 5）；
  - **SCOPE**：`PF12 = ADC1_INP6`，单端，`shuhe,scope-channel = <6>`；
  - `adc1_in0_pins_a: adc1-in0-0` 同时把 PF12 和 PB1 配为 ANALOG；
  - PB0/PB1 与 ETH1 共用，因此 `&ethernet1 { status = "disabled"; }`（**end0 不可用**，
    end1 静态 `10.0.1.102/24` 正常工作；仪表盘显示 NET/END1）；
  - 热保护恢复为 passive 90 °C / critical 105 °C；
  - `adc-stream@48003000` 使用 `pinctrl-0 = <&adc1_in0_pins_a>`、
    `shuhe,channels = <5>`、`shuhe,scope-channel = <6>`，
    `dmas = <&dmamux1 9 0x30400 ...>`；`&adc_1` disabled，ADC1 IIO `channel@6` + `channel@12`。
- 用户侧 `adc_capture` 不传 `-c`，由驱动读取 DTB 的 `shuhe,channels=<5>`；SDR 以
  `-r 3947368`（SMP=1，约 3.947 MS/s）采样；SCOPE 有限采集模块
  `mp135_pf12_wave_smp.ko` 读取 `shuhe,scope-channel`，固定 PF12/ch6，支持
  `samples=30000`。
- 若把 DTB 改回标准板的 `shuhe,channels=<6>` 并删除 `scope-channel`，SDR 会读错
  PF12 而不是 PB1，SCOPE 也会回归；`check-image.sh` 会检查 bootfs DTB 同时存在
  `channels=<0x05>` 和 `scope-channel=<0x06>`，并检查 `panel-5/7.dtb` 哈希。
- ADC2 在 OP-TEE 中为 `DECPROT_NS_RW`（本 machine 已放开），VREFINT channel 13；
  但 SDR/SCOPE 产品路径只使用 ADC1。
- 历史：标准 V10 原为 PF12/ch6 单端；`adc5diff/` 为更早的 PB1/PB0 差分实验模板
  （当前基线**不用**差分，不要加 `shuhe,diff-mask`）；`adc5se/` 存放 2026-12-22
  双屏模板（与 rootfs `/usr/share/v10-panel/panel-{5,7}.dtb` 相同哈希）。

## 历史：标准 V10 PF12/ADC1_INP6（channel 6）说明

- 标准 V10 的 ADC 输入为 PF12 = ADC1_INP6 = channel 6；不是 PC0/INP0。用户侧
  `adc_capture` 传 `-c 0` 会覆盖 DTB 配置把采样切到 PC0。
- 历史 PLL4R 说明：ADC1_K=75 MHz 时 5 MS/s 满速；当前 SDR 使用 SMP=1 →
  3.947 MS/s（见 2026-12-22 基线说明）。

## 构建

```bash
cd <ROOT>/layers/meta-mp135
tools/build-board.sh mp13xsip-v10
```


## ADC5P/ADC5N 差分改造板（2026-12-21 验证）

- 硬件改造：PB1 → ADC5P（`ADC1_INP5`），PB0 → ADC5N（`ADC1_INN5`）；PB0/PB1 原为
  ETH1_RGMII_RXD2/RXD3，因此改造板 DTB 需 `&ethernet1 { status = "disabled"; }`
  （end0 不可用，end1 千兆保留），pinctrl 使用 PB1/PB0 ANALOG。
- 差分通道为 ADC1 通道 5（Fast channel），DIFSEL bit5=1（`shuhe,diff-mask = <0x20>`），
  `shuhe,channels = <5>`；驱动在 ADEN=0 时写 DIFSEL，并执行 `CR.ADCALDIF=1` 的差分
  校准（同时保留单端校准以兼容混合通道）。
- RM0475 26.4.7：差分输出为无符号偏移码，VINP=VINN 时 raw=0x800（2048），
  换算成带符号差分值为 raw-2048=0。实测 P/N 短接：raw 均值约 2047.3（范围约
  2042..2052），居中差分均值约 -0.7 LSB（≈0），5 MS/s 无 overrun/gap/lost。
- 已验证的 DTB 模板：`adc5diff/panel-5.dtb`（SHA256
  `fa5cc85ad6fda703282889509459c8d04782d4269a8de9b32323314206332655`）与
  `adc5diff/panel-7.dtb`（SHA256 `20b29809…`，统一时序 + 7" 方向 + ADC5 差分）。
  标准板 `kernel.dts` 保持 PF12/channel 6 single-ended 与 ETH1 不变。


## ADC5 单端改造板（2026-12-22 当前基线，已恢复到 Yocto 模板）

- 单端只用 PB1（`ADC1_INP5`，通道 5 Fast channel）给 SDR；PF12（`ADC1_INP6`，通道 6）
  给 SCOPE；PB0/ADC5N 不参与单端通道。DTB 中 `adc1_in0_pins_a` 同时配置 PB1+PF12 ANALOG，
  不加 `shuhe,diff-mask`，`shuhe,channels = <5>`、`shuhe,scope-channel = <6>`；
  `&ethernet1 { status = "disabled"; }`；热保护 90/105 °C。
- 单端输入范围 0–3.3V，PB1 需 1.65V 偏置（隔直+偏置网络）；有源天线屏蔽/负端接板子 GND。
- 已验证模板：`adc5se/panel-5.dtb`（`1d93a8c7…`）与 `adc5se/panel-7.dtb`
  （`a820df60…`）。1MHz 信号发生器和有源天线单端接法已能测到 1MHz 谱线；
  2026-12-22 实板验证 SDR 3.947 MS/s 连续 100 s+ 无 overrun/gap、16 kHz 音频无 underrun。
