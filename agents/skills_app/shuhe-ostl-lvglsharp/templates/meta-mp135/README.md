# meta-mp135 —— 自研 STM32MP13 板级层

把“官方 ST 板”和“我们自己的板”彻底分开：

- **官方**：`stm32mp13-disco` / `stm32mp13-disco-dk` 留在 `layers/meta-st`，官方 DTS 一个字不改。
- **自研**：全部在本层。每块板一个 `conf/machine/<machine>.conf` + 一个
  `recipes-bsp/board-dts/<machine>/` 目录。
- **新增板子**：只加目录和 conf，不改已有板子、不改官方层。
- 本层所有 bbappend 都带 `MP135_DTS` 守卫：构建官方 machine 时自动 no-op。

## 板型清单

| machine | 硬件 | 状态 |
|---|---|---|
| `mp13xsip-v10` | MP13xSIP V10：256MB、eMMC、2× YT8531C、无 PMIC | **已迁移，可构建** |
| `gk-mp135-v01` | GK_MP135 V01：LQFP140 核心板、2× YT8521SH、HDMI SII9022、+5V | 骨架，待补 DTS |
| `ncuc-mp135-v10` | NCUC_MP135 V10：LQFP140 TBOX、2× YT8521SH、HDMI、+24V、RJ45/SFP | 骨架，待补 DTS |

> 硬件依据请向项目负责人索取对应 PDF 原理图/引脚表（不随本仓库分发）。

## 新增一块板（以后都走这个流程）

```bash
cd <ROOT>/layers/meta-mp135

# 1) 以一块已调通的板为起点，生成新 machine + 板目录
tools/new-board.sh ncuc-mp135-v10 --from mp13xsip-v10 --desc "NCUC TBOX V10"

# 2) 按原理图改 conf/machine/ncuc-mp135-v10.conf
#    （DDR 容量、PMIC、分区、启动介质）
#    以及 recipes-bsp/board-dts/ncuc-mp135-v10/ 下的 DTS
#    （model/compatible、pinmux、PHY 复位/中断、SFP 控制、HDMI）

# 3) 编译（不改 local.conf，用 -R 覆盖 MACHINE）
tools/build-board.sh ncuc-mp135-v10
```

`new-board.sh` 会把源板的 DTS 代号、`compatible` 自动替换成新板；
剩下的是硬件差异，必须按原理图改。

## 目录结构

```
meta-mp135/
├── conf/
│   ├── layer.conf
│   └── machine/
│       ├── include/mp135-board.inc      # 所有自研板共用
│       ├── mp13xsip-v10.conf
│       ├── gk-mp135-v01.conf
│       └── ncuc-mp135-v10.conf
├── recipes-bsp/
│   ├── board-dts/<machine>/             # 每块板的全部 DTS/配置
│   │   ├── kernel.dts                   # 内核（自包含，无 include）
│   │   ├── u-boot.dts                   # U-Boot（自包含）
│   │   ├── tf-a.dts                     # TF-A BL2（源码形态）
│   │   ├── tf-a-fw-config.dts           # DDR_SIZE / MCE
│   │   ├── ddr.dtsi                     # DDR 时序参数
│   │   ├── optee.dts                    # OP-TEE 内嵌 DT（自包含）
│   │   ├── kernel.cfg                   # 内核配置片段/全量
│   │   └── uboot.cfg                    # U-Boot defconfig 片段
│   ├── trusted-firmware-a/tf-a-stm32mp_%.bbappend
│   ├── u-boot/u-boot-stm32mp_%.bbappend
│   └── fip-stm32mp/fip-stm32mp.bbappend
├── recipes-kernel/linux/linux-stm32mp_%.bbappend
├── recipes-security/optee/optee-os-stm32mp_%.bbappend
├── tools/
│   ├── new-board.sh
│   ├── build-board.sh
│   └── rollback.sh
├── templates/                            # 新板说明/模板
└── README.md
```

## 关键设计

1. **machine conf 只 require 官方 disco.conf（只读）**，然后覆盖：
   - 启动介质（eMMC/SD）
   - `STM32MP_DT_FILES_*` → 本板 DTS 代号
   - `KERNEL_DEVICETREE` → 本板 dtb
   - OP-TEE DRAM_SIZE / PMIC
   - 分区尺寸

2. **DTS 归属**：
   - 内核 / U-Boot / OP-TEE 用**自包含扁平 DTS**（从已调通的 dtb 反编译），
     每块板一个文件，不存在跨板 dtsi 污染。
   - TF-A 保留源码形态（include 官方 dtsi），DDR 参数在板目录里。

3. **官方 DK 不受影响**：
   - 本层不修改 `meta-st` 的任何文件；
   - bbappend 用 `MP135_DTS` 守卫，官方 machine 构建时全部 no-op；
   - OP-TEE 的 DK 文件名只是 ST 构建机制要求，`work-shared` 按 machine 隔离。

4. **构建**：`tools/build-board.sh <machine>` 会临时把 `local.conf` 的 `MACHINE`
   改成目标板，编译结束后用 trap 自动恢复；默认 V10 用 `build-container`，GK 用
   `build-openstlinuxweston-stm32mp13-disco-test`，也可用 `BUILD_DIR=...` 显式指定。
   跨 build 只允许复用 `downloads`，不要复用 sstate/tmp。
   （不能用 `bitbake -R`：machine conf 在 `-R` 之前就按 local.conf 选好了，
   会出现“MACHINE 显示新板、配置还是旧板”的假切换。）

## 已验证（2026-11-12，mp13xsip-v10）

| 产物 | 结果 |
|---|---|
| `bitbake -p` | 0 errors |
| `virtual/trusted-firmware-a` | 通过，产物 `tf-a-stm32mp135f-mp13xsip-v10-optee-emmc.stm32` |
| `virtual/bootloader` | 通过，产物 `u-boot-stm32mp135f-mp13xsip-v10-default.dtb` |
| `virtual-optee-os` | 通过 |
| `fip-stm32mp` | 通过，FIP 清单里 TF-A / OP-TEE / U-Boot / FW_CONFIG 全部是本板名 |
| `shuhe-test-image-core` | 见构建日志 |

### OP-TEE 的命名细节（重要）

ST 的 `conf.mk` 靠 **文件名** `stm32mp135f-dk.dts` 判定 `CFG_STM32MP13=y`；
换成板名会把 MP13 当 MP15 编。所以：

- OP-TEE 这一层继续用 DK 文件名，**内容**是本板的 `optee.dts`；
- 同时装到 `work-shared/<machine>/external-dt/stm32mp1/optee/`（ST 会先在这里找）；
- FIP 层再把 DK 名的 tee 产物复制成本板名（`do_deploy:prepend` 的 alias）。

这不是“混用”：官方 DK 的源码树/产物没有被改，自研板的 DTS 仍然只在本层。

### 已知限制

OP-TEE 的 devtool workspace 源码树是所有 machine 共用的；自研板构建时会把
`core/arch/arm/dts/stm32mp135f-dk.dts` 的内容换成板级 DTS。若之后要构建官方 DK，
先执行 `devtool reset optee-os-stm32mp` 让源码回到官方版本，或直接用独立构建目录。


## 回滚

```bash
cd <ROOT>/layers/meta-mp135
tools/rollback.sh [备份目录]
```

默认备份目录 `<ROOT>/backup-pre-multiboard-20261111/`；也可用 `SHUHE_ROOT`/`BUILD_DIR`
指定工作区与构建目录。回滚后 `meta-mp135` 目录保留现场，确认不需要后可手动删除。
