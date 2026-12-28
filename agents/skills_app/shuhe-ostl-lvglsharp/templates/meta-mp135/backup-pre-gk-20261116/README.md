# gk-mp135-v01 —— GK_MP135 V01（骨架）

## 硬件（来自 `docs/mp13/GK_MP135_V01.pdf`）

- SoC：STM32MP135，LQFP140 核心板
- 项目：GK 项目，GK_MP135，REV 1.0
- 以太网：2× YT8521SH-CA，RGMII；RJ45 或 SFP
- 显示：HDMI（SII9022ACNU）
- 供电：+5V DC
- 形态：基于 MP135 核心板的工控板

## 状态

**只有 machine 骨架，DTS 还没做。** 直接选这个 machine 构建会在
`do_configure` 阶段报缺文件，这是故意的（防止拿错板子的 DTS 烧进去）。

## 补齐步骤

```bash
cd /home/lanyang/work/shuhe/layers/meta-mp135
tools/new-board.sh gk-mp135-v01 --from mp13xsip-v10 --desc "GK_MP135 V01"
```

然后按 `GK_MP135_V01.pdf` 核对：

- [ ] DDR 容量/型号（决定 `MP135_OPTEE_DRAM_SIZE`）
- [ ] 是否有 PMIC（决定 `MP135_OPTEE_STPMIC1`）
- [ ] 启动介质（eMMC/SD）
- [ ] 2× YT8521SH 的复位 GPIO、中断 GPIO、MDIO 地址
- [ ] RGMII 引脚组（和 MP13xSIP 不一定相同）
- [ ] HDMI SII9022 的 I2C 总线/地址、电源
- [ ] RJ45/SFP 的复用与控制
- [ ] 串口、USB、按键、LED

> 注意：YT8521SH 与 YT8531C 是不同 PHY（虽然都用 motorcomm 驱动），
> 内核/U-Boot 的 `CONFIG_PHY_MOTORCOMM` 都支持，但 RGMII 延时和复位时序要按
> GK 的原理图重新确认。
