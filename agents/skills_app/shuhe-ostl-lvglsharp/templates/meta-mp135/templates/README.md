# 新板模板说明

本目录不是自动生成器的输入（生成器用 `--from` 复制一块已调通的板），
而是给新板做 checklist 和 machine conf 参考。

## 新板 checklist

### 1. 硬件信息（从原理图抄）

- [ ] SoC 型号 / 封装（MP135A/C/D/F，LQFP140 或 SIP LQFP216）
- [ ] DDR 容量、型号、位宽、频率
- [ ] 存储：eMMC / SD / NAND / NOR，启动介质
- [ ] PMIC：有 / 无（决定 OP-TEE `CFG_STPMIC1`）
- [ ] 以太网：PHY 型号、数量、MDIO 地址、复位 GPIO、中断 GPIO、RGMII 引脚
- [ ] 显示：HDMI / RGB / MIPI，I2C 总线/地址
- [ ] 串口：调试串口是哪个 UART、引脚
- [ ] USB：host / device / OTG
- [ ] 电源：+5V / +12V / +24V，上电时序
- [ ] 按键 / LED / 看门狗

### 2. 生成 machine + 板目录

```bash
tools/new-board.sh <machine> --from <closest-working-board> --desc "<板名>"
```

### 3. 改 conf/machine/<machine>.conf

- `MP135_DTS` / `MP135_DTS_DIR`
- `MP135_BOOTDEVICE`（emmc / sdcard）
- `MP135_OPTEE_DRAM_SIZE`（如 `0x10000000` = 256MB）
- `MP135_OPTEE_STPMIC1`（有 PMIC 留空，无 PMIC 填 `n`）
- 分区尺寸

### 4. 改板目录 DTS

- `kernel.dts` / `u-boot.dts` / `optee.dts`：`model`、`compatible`、pinmux、
  PHY 复位/中断、I2C、HDMI、SFP、USB
- `tf-a.dts`：时钟/PLL、DDR 控制器、串口、SD/eMMC
- `tf-a-fw-config.dts`：`DDR_SIZE`、MCE 段
- `ddr.dtsi`：DDR 时序（按 DDR 型号/频率）
- `kernel.cfg` / `uboot.cfg`：PHY 驱动、网络、显示等配置

### 5. 编译

```bash
tools/build-board.sh <machine>
```

先只编启动链验证：

```bash
bitbake -R conf/machine-override.conf virtual/trusted-firmware-a virtual/bootloader virtual-optee-os fip-stm32mp
```

## machine conf 模板（参考）

```bitbake
#@TYPE: Machine
#@NAME: <machine>
#@DESCRIPTION: <板名 / 硬件一句话>

require conf/machine/stm32mp13-disco.conf
require conf/machine/include/mp135-board.inc

MP135_DTS = "stm32mp135f-<machine>"
MP135_BOOTDEVICE = "emmc"
MP135_DTS_DIR = "<machine>"

MP135_OPTEE_DRAM_SIZE = "0x10000000"
MP135_OPTEE_STPMIC1 = "n"

STM32MP_BOOTFS_SIZE = "12288"
STM32MP_VENDORFS_SIZE = "1024"
STM32MP_ROOTFS_SIZE = "36864"
STM32MP_USERFS_SIZE = "1024"
```
