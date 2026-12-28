# gk-mp135-v01 —— GK_MP135 V01

## 硬件（依据 `docs/mp13/GK_MP135_V01.pdf`，2026-11-16）

- SoC：STM32MP135F，ICI `MP135-LQFP140 CORE BOARD`（140 pin 核心板）
- DDR：**256MB DDR3L**（2Gb，按 256MB 配置；模块内部 DDR 型号需上板复核）
- 存储：eMMC 启动（核心板内部，载板无 SD 卡座）
- 以太网：**2× YT8531C-CA**，RGMII；PHY1 地址 0、PHY2 地址 1；2× HR911130A RJ45
- 显示：**HDMI SII9022ACNU**（I2C1 @0x39，PD12=SCL/PD3=SDA，复位 PI2，中断 PI0）
- LCD/LTDC：24-bit RGB888 输入到 SII9022（CLK=PD9、DE=PH9、HS=PH10、VS=PG4）
- 摄像头：**OV2640** 并口 DCMI（I2C3：PD7=SDA/PH3=SCL；复位 PI3；PWDN=PC0）
- USB：USB1 host → SL2.1A 2 口 Hub（U7）→ 双 USB-A；USB2 OTG → Micro USB
  - USB1_EN=PF13、USB2_EN=PG10、OTG_ID=PA10、OTG_VBUS=PI7
- 串口：UART4 调试口（PD6=TX、PD8=RX）
- 40PIN：树莓派兼容，I2C3/SPI5/UART7/UART4
- 供电：+5V DC（BL8072 3.3V、ME6211 1.2V、MT9700 USB 限流）
- PMIC：载板无 PMIC；核心板内部电源由模块处理（OP-TEE 按 `CFG_STPMIC1=n` 配置）
- 按键/LED：无用户按键；仅 PHY/RJ45 指示灯

## 引脚/复用（已按 GK 原理图核对）

| 功能 | 引脚 |
|---|---|
| ETH1 RGMII / 复位 / 中断 | 与 mp13xsip 一致：PA1/PA2/PA7/PB0/PB1/PB11/PC1/PC2/PC4/PC5/PE5/PG2/PG13/PG14；PA6 / PA14 |
| ETH2 RGMII / 复位 / 中断 | 与 mp13xsip 一致；PA13 / PA3；PHY 地址 **1** |
| LTDC | CLK=PD9、DE=PH9、HS=PH10、VS=PG4，24 位数据同 mp13xsip `ltdc_pins_mx` |
| HDMI I2C | I2C1：PD12=SCL、PD3=SDA |
| HDMI 复位/中断 | PI2 / PI0 |
| 摄像头 DCMI | D0=PA9、D1=PE0、D2=PH14、D3=PE1、D4=PD11、D5=PB6、D6=PB8、D7=PE14；HS=PH8、VS=PG9、PCLK=PB7 |
| 摄像头 I2C3 | PD7=SDA、PH3=SCL（AF4） |
| 摄像头复位/PWDN | PI3 / PC0 |
| UART4 | PD6=TX、PD8=RX |
| USB 使能 | PF13=USB1_EN、PG10=USB2_EN |

## 文件

| 文件 | 内容 |
|---|---|
| `kernel.dts` | 内核板级 DTS：双 YT8531、HDMI SII9022、OV2640、USB Hub、UART4 |
| `stm32mp13-test-pinctrl.dtsi` | GK pinmux（含 DCMI、I2C3、I2C1、LTDC、ETH） |
| `stm32mp135-test.dtsi` / `stm32mp131-test.dtsi` / `stm32mp133-test.dtsi` | SoC dtsi |
| `u-boot.dts` / `u-boot.dtsi` / `uboot.cfg` | U-Boot 256MB、Motorcomm PHY、随机 MAC |
| `tf-a.dts` / `tf-a-fw-config.dts` / `ddr.dtsi` | TF-A BL2、256MB FW_CONFIG、2Gb/533MHz DDR 参数 |
| `optee.dts` | OP-TEE 256MB、无 PMIC（fixed regulator） |
| `kernel.cfg` | 6.6.129 全量配置 + `DRM_SII902X` / `VIDEO_OV2640` |

## 编译（隔离目录）

```bash
cd /home/ubuntu/work/shuhe
BUILD_DIR=build-gk-mp135-v01 \
  layers/meta-mp135/tools/build-board.sh gk-mp135-v01 shuhe-test-image-core
```

`MACHINE=gk-mp135-v01` 决定板级；`shuhe-test-image-core` 只是镜像 recipe，不会编到
mp13xsip-v10。旧 build 的 `local.conf` 仍是 `MACHINE=mp13xsip-v10`。

## 待上板验证

- DDR 参数沿用 mp13xsip 256MB（2Gb/16bit/533MHz）；若核心板 DDR 型号不同需重算。
- 核心板内部 PMIC 未在载板图体现；当前按无 PMIC（`CFG_STPMIC1=n`）构建。
- HDMI 需确认 SII9022 EDID/DTD；OV2640 的 PWDN 极性/供电需上板确认。
- YT8531C 千兆仍依赖 `phy-tune` 服务写 tap 寄存器；PHY2 地址已改为 1。
