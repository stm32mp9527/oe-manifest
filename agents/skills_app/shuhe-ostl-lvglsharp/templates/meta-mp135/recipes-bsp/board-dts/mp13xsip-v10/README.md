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

## LCD 配置

- 接口：24-bit RGB888，DE 模式，800×480
- 引脚：CLK=PD9、DE=PH9、HS=PH10、VS=PG4、PWM=**PD3(TIM2_CH1, AF3)**、PW_EN=**PD12**
- 背光：`pwm-backlight`，`&pwm2 0 50000 PWM_POLARITY_INVERTED`（20kHz，反相），`enable-gpios=<&gpiod 12>`，默认亮度 **3/10**
- 注意：硬件优化后默认 3/10；旧板亮度 >6 时 RT9293 升压可能打嗝（整屏黑闪），新板可继续实测更高档位。`panel-backlight`/`panel-rgb` 的 `power-supply` 用 `v3v3_ao`（当前 SCMI 固件未暴露 `v3v3_sw`）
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

- LCD timing 已按 HE050NA-01F 验证（33.333MHz、HSW48/HBP40/HFP40、VSW13/VBP10/VFP3）。
- 背光默认 **3/10**；硬件优化后可在新板实测更高档位，旧板亮度 >6 可能打嗝。
- PD3/TIM2_CH1 = **AF3**（已验证；AF1/AF2 都会导致 `invalid function`、PWM probe 失败）。
- `panel-dpi` 由 `panel-simple` 支持，内核配置已含。

## ADC 高速采集（2026-11-16 已验证）

- **ADC1 / INP0 = PC0 = 40PIN CN1 pin 7**；GND = CN1 pin 6（用万用表确认）；输入范围 **0–3.3V**。
- `&adc_1` 置 `disabled`，由 `shuhe,mp135-adc-stream` 独立驱动独占：
  `adc-stream@48003000`（clocks/ADC1_K、dmamux1 9、`ACCESS_CONTROLLER` ETZPC 32）。
- ADC2 在 OP-TEE 中是 **secure**（`DECPROT(ADC2, S_RW)` + `CLK_ADC2_CKPER`），
  Linux 没有 `adc2/adc2_k` 时钟节点，不能直接用；要用 ADC2 必须改 OP-TEE 并重刷。
- 实测 ADC1_K = 45.692308 MHz → 最高 **3.046 MS/s**（5 MS/s 需要 75 MHz，得改安全侧时钟）。
- 驱动/工具/报告：`/home/chao/workspace/adc-mp135`（备份包含 patch、DTB、.ko、工具和日志）。

## 构建

```bash
cd /home/lanyang/work/shuhe/layers/meta-mp135
tools/build-board.sh mp13xsip-v10
```
