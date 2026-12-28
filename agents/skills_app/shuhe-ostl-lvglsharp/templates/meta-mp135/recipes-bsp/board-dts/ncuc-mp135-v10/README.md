# ncuc-mp135-v10 —— NCUC_MP135 V10（骨架）

## 硬件（来自 `docs/mp13/NCUC_MP135_V10.pdf`）

- SoC：STM32MP135，LQFP140 核心板
- 项目：NCUC 项目，NCUC_MP135，V1.00，2025.04.05
- 形态：基于 MP135 核心板的 TBOX
- 以太网：2× YT8521SH-CA，RGMII；RJ45 或 SFP（SFP1/SFP2）
- 显示：HDMI（SII9022ACNU）
- 供电：+24V DC
- 关键词：NCUC 实时以太网现场总线

## 状态

**只有 machine 骨架，DTS 还没做。** 直接选这个 machine 构建会在
`do_configure` 阶段报缺文件，这是故意的（防止拿错板子的 DTS 烧进去）。

## 补齐步骤

```bash
cd /home/lanyang/work/shuhe/layers/meta-mp135
tools/new-board.sh ncuc-mp135-v10 --from mp13xsip-v10 --desc "NCUC TBOX V10"
```

然后按 `NCUC_MP135_V10.pdf` 核对：

- [ ] DDR 容量/型号（决定 `MP135_OPTEE_DRAM_SIZE`）
- [ ] 是否有 PMIC（决定 `MP135_OPTEE_STPMIC1`）
- [ ] 启动介质（eMMC/SD）
- [ ] 2× YT8521SH 的复位 GPIO、中断 GPIO、MDIO 地址
- [ ] RGMII 引脚组
- [ ] SFP1/SFP2 的 I2C/控制 GPIO、与 RJ45 的复用
- [ ] HDMI SII9022 的 I2C 总线/地址、电源
- [ ] +24V 电源时序、看门狗
- [ ] 串口、USB、按键、LED

> 注意：NCUC 是 +24V 供电，与 GK 的 +5V 不同；上电时序和防护电路要单独确认。
