---
name: shuhe-ostl-deploy
description: |
  OpenSTLinux shuhe 定制项目(STM32MP135F 多板型 / meta-mp135)的 AI 工作手册。
  触发词:"一键部署"、"复刻到新电脑"、"新环境构建 OpenSTLinux"、"shuhe 部署"、
  "客户机器搭建"、"bitbake 全流程"、"出个镜像"、"构建镜像"、"调网口/HDMI/USB/
  摄像头/PHY/LCD"、"改外设"、"新增外设"、"新板子适配"、"板卡适配"、"新板建层"、
  "meta-mp135"、"本地改 dts"、"烧录包检查"。
  本 skill 是知识库:官方 BSP 流程除 envsetup.sh 外不塞临时脚本;
  meta-mp135/tools/*.sh 与已评审 recipe 脚本是层资产。AI 读取本手册后用自身
  工具完成部署、构建、板卡适配(dts/dtsi)、新板建层与验证。(shuhe)
---

# /shuhe-ostl-deploy — OpenSTLinux shuhe 项目 AI 工作手册

## 0. 铁律(AI 每次会话必读,违反任何一条都算事故)

1. **脚本边界**:官方 BSP 流程除 `source layers/meta-st/scripts/envsetup.sh` 外,
   不引用/编写临时 `.sh`;`meta-mp135/tools/*.sh` 和已评审 recipe 内的
   `phy-tune.sh`/`time-sync.sh` 是层资产,允许使用和维护。禁止往产品仓库、
   官方 `meta-st` 或临时目录塞一次性脚本。
2. **dts 优先**:修改/新增外设**尽量只改 dts/dtsi**(+pinctrl 引脚组、内核 config fragment)。
   **任何 C 代码与非配置文件不得随意修改** —— 必须先向用户说明理由并获得明确批准。
3. **现有构建目录保护区**:未经用户逐项批准，不得修改已有构建目录的 `conf/`
   （尤其 V10 的 `build-container` 与 GK 的 `build-openstlinuxweston-stm32mp13-disco-test`）；
   也不要改带 `-test` 后缀的共享板级资产。实验请用独立 build 目录。
4. **分支纪律**:试验性改动一律先建/用 `shuhe-dev-<主题>` 分支;
   `shuhe-dev` 主分支只收"**构建通过 + 板上验证通过 + 人工审核**"的版本,禁止 force-push 主分支。
5. **回滚文档**:任何改动前,先在工程内记录"原状 + 回滚方式"(改动文件/原值/还原命令),
   改动后更新记录。历史提交不可改写(禁止 rebase 已推送分支)。
6. **官方板不归本项目维护**(官方有现成镜像包),相关内容仅作附录参考,不主动展开。

## 1. 项目速查

| 板型 | 机器 | 镜像 | 内存 | 介质 | 设备树 |
|------|------|------|------|------|--------|
| MP13xSIP V10（唯一上板验证板） | `mp13xsip-v10-adc` | `shuhe-test-image-core` | 256MB | eMMC | `layers/meta-mp135` |
| GK_MP135 V01（机器配置保留，未上板验证） | `gk-mp135-v01-opteemin` | `shuhe-test-image-core` | 256MB | eMMC | `layers/meta-mp135` |

> 标准 `meta-st` 的 `stm32mp13-disco-dk/-test/-disco`、`stm32mp1`、`stm32mp1-efi`
> 保留给官方流程，**不是我们的板子**；自研板一律走 `layers/meta-mp135`（一板一
> machine conf + 一板一 board-dts 目录），不要复制 test 体系。
> 干净 clone 里 `meta-mp135` 由 `shuhe-ostl-lvglsharp` 的 `install-layer.sh`
> 从 skill 模板落地；详见 §5 与 `MULTIBOARD_MAP.md`。

- manifest:`github.com/stm32mp9527/oe-manifest`(branch `shuhe-dev`)
- fork 全部在 `github.com/stm32mp9527/`(linux / u-boot / optee_os / arm-trusted-firmware /
  meta-st-stm32mp / meta-st-openstlinux)
- **版本基线(2026-09 实测校准)**:meta 层 fork 基线 `v25.06.11`(分支名
  `shuhe-dev-v26.06.10` 为"向 v26.06.10 升级"的目标分支,与 `shuhe-dev` 同指向);
  addons 层 `v26.06.10`;**BSP 四件套 recipe 全部声明 ST r3.1**(u-boot/tf-a 挂官方
  r3.1 patch;linux/optee fork 代码含 r3.1 内容);组件版本:内核 6.6.129 /
  U-Boot 2023.10 / OP-TEE 4.0.0 / TF-A 2.10.24

## 1.5 分发与安装（集中在 agents/）

完整手册随 `oe-manifest` 仓库分发，`repo sync` 后位于
`<ROOT>/.repo/manifests/agents/skills_core/shuhe-ostl-deploy/`。
opencode / Claude Code / OpenClaw 等 agent 统一通过相对路径脚本注册，不需要复制文件：

```bash
cd <ROOT>
sh .repo/manifests/agents/setup.sh
```

`setup.sh` 会扫描 `.repo/manifests/agents/skills_*/*/` 并在
`~/.config/opencode/skills/`、`~/.claude/skills/`、`~/.openclaw/skills/` 下建立软链接；
也可用 `SKILL_TARGET_DIRS="<dir1> <dir2>"` 自定义目标目录。

- 装完自检：下一轮对话 agent 应能在 skill 清单中看到 `shuhe-ostl-deploy`
- **硬约束**：bitbake 只能跑在 Linux（Ubuntu，≥100GB 磁盘）。agent 主机不是 Linux 时，
  让 agent ssh 到 Linux 构建机执行，手册流程不变
- 装好后的开场白：**"一键部署"** / "shuhe 部署" / "新板子适配"
- 上层应用开发走 `shuhe-ostl-app`；.NET + LVGLSharp + `/dev/fb0` 图形程序 + 开机自启
  走 `.repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/SKILL.md`

## 1.6 BSP 组件指向表(SRCREV 纪律)

四个 BSP 组件由 meta 层 recipe 专门指向 fork 的 `shuhe-dev` 分支(你改源码后 push,
**必须同步更新对应 SRCREV**,否则新机器构建的组件与本机不一致):

| 组件 | meta 层指向文件 | 分支 | SRCREV 字段 |
|------|----------------|------|------------|
| linux | `meta-st-stm32mp/recipes-kernel/linux/linux-stm32mp_6.6.bb` | `shuhe-dev` | `SRCREV:class-devupstream` |
| u-boot | `meta-st-stm32mp/recipes-bsp/u-boot/u-boot-stm32mp-common_2023.10.inc` | `shuhe-dev` | 同上 |
| optee | `meta-st-stm32mp/recipes-security/optee/optee-os-stm32mp-common_4.0.0.inc` | `shuhe-dev` | 同上 |
| tf-a | `meta-st-stm32mp/recipes-bsp/trusted-firmware-a/tf-a-stm32mp-common.inc` | `shuhe-dev` | 同上 |

**更新纪律**(改完源码必走):

1. 向 BSP fork 的 `shuhe-dev` push 新提交
2. 取 fork tip 完整 SHA(`git ls-remote git@github.com:stm32mp9527/<repo>.git refs/heads/shuhe-dev`)
3. 更新对应 recipe 的 `SRCREV:class-devupstream`,commit 后 push:
   `git push ShuHeLinux HEAD:refs/heads/shuhe-dev`(本地分支为 `shuhe-dev-v26.06.10`,
   与 `shuhe-dev` 同指向,推一个即可,或两分支同推)
4. 新机器 `repo sync` 后即与本机一致;本机如有该组件 devtool workspace,内容同步后
   `devtool reset <组件>` 回到 recipe 驱动

## 2. 全新环境部署(AI 按步执行,每步向用户汇报进度)

1. **环境检查**:`df -h`(≥100GB)、`lsb_release -a`(Ubuntu 20.04/22.04/24.04)、
   `curl -sI https://github.com`(网络)、`locale | grep LANG`(需 en_US.UTF-8)
2. **装依赖**:
   `sudo apt install -y chrpath diffstat lz4 gawk git-core texinfo gcc-multilib build-essential
   socat cpio python3 python3-pip python3-git python3-jinja2 xz-utils debianutils iputils-ping
   libegl1-mesa libsdl1.2-dev zstd liblz4-tool file repo bsdmainutils git-lfs`
3. **repo 同步**(在当前工作目录下新建 `shuhe/`，也可换用任意空目录):
   ```bash
   mkdir -p shuhe && cd shuhe
   repo init -u https://github.com/stm32mp9527/oe-manifest.git -b shuhe-dev -m default.xml
   repo sync -j8        # 网络失败递增间隔重试
   sh .repo/manifests/agents/setup.sh
   ```
4. **准备 build 目录**:
   - V10/GK 自研板：执行
     `.repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts/install-layer.sh`
     （自动落地 `layers/meta-mp135` + `layers/meta-lvglsharp`，并生成 `build-container` 或 GK build 目录）。
   - 其他/官方 machine：`DISTRO=openstlinux-weston MACHINE=<machine> source layers/meta-st/scripts/envsetup.sh`
     （首次缺包警告按提示回答 y）。
5. **写 local.conf**：V10/GK 由 skill 的 `templates/v10|gk/local.conf` 生成；其他机器按
   `agents/skills_app/shuhe-ostl-lvglsharp/templates/v10/local.conf` 参考，至少确认
   `MACHINE`/`DISTRO`/`DL_DIR`（只复用 downloads，不复用 sstate）。
6. **构建**：`bitbake shuhe-test-image-core`（首次 1~2 小时，可中断续跑；只需构建应用包时
   `bitbake lvglsharp-demo`）。
7. **产物验证(必做,防 bootfs 空)**:
   ```bash
   IMG=<BUILD>/tmp-glibc/deploy/images/<MACHINE>
   debugfs -R "ls -p /" $IMG/shuhe-test-image-core-*.splitted-bootfs-*.ext4 | grep -E 'uImage|dtb|extlinux|initrd'
   ls $IMG/flashlayout_shuhe-test-image-core/optee/FlashLayout_emmc_*-optee.tsv
   ```
8. **烧录指引**:STM32CubeProgrammer 加载上述 tsv 烧 eMMC(板子 USB DFU 模式)

## 3. 本地修改流程(devtool workspace,改源码必走此路)

用户要本地改内核/固件源码时,**先建 workspace,再在 workspace 里改**:

```bash
cd <BUILD>
source <ROOT>/layers/openembedded-core/oe-init-build-env .
devtool modify linux-stm32mp        # → workspace/sources/linux-stm32mp
devtool modify u-boot-stm32mp       # (workspace 里默认没有 u-boot,需单独执行)
devtool modify optee-os-stm32mp
devtool modify tf-a-stm32mp
```

- 修改位置:`workspace/sources/<recipe>/`(externalsrc 生效,bitbake 直接编译工作区)
- 改完 `bitbake <recipe>` 增量重编,产物自动更新
- **内核 dts 无需注册 Makefile**(dtb 按 KERNEL_DEVICETREE 显式编译);u-boot 新 dts 需注册

## 4. 板卡适配流程(领导报硬件 → AI 特异性适配)

领导/用户懂硬件,能从原理图说出外设接在核心板哪个 IO。AI 的任务:

1. **逐外设问答收集**(用 HARDWARE_MAP.md 的问题清单):
   - 网口:PHY 型号?MDIO 地址(**必须与 PHY 地址 strap 一致**)?RGMII/RMII?复位脚?
   - HDMI:桥芯片型号?I2C 总线与地址?
   - USB:Host/OTG?HUB?使能脚?
   - 摄像头:型号?I2C 地址?接 DCMIPP 哪路?
   - 内存大小(256M/512M,影响 DDR 参数与四层 dts)?启动介质?
   - 按键/LED:GPIO 编号(**注意核对是否与 USB 使能等引脚冲突**)
2. **输出修改计划**(列出每个外设要动的文件与属性,四层:内核/u-boot/tf-a/optee
   + 连锁项:PLL4P 时钟双处一致、内核 CONFIG、pinctrl 冲突检查)
3. **用户确认后修改**:只改 dts/dtsi(pinctrl/config fragment 允许),试验分支上做
4. **构建 + 给用户板端验证命令**(按 `MULTIBOARD_MAP.md` 与板级 `README.md` 验证)

## 5. 新板：meta-mp135 多板层

- 层：`<ROOT>/layers/meta-mp135`（干净 clone 里由 `shuhe-ostl-lvglsharp` 的
  `install-layer.sh` 从 `templates/meta-mp135/` 自动落地，不随标准 `default.xml` 拉取）；
  每块自研板 = `conf/machine/<machine>.conf` + `recipes-bsp/board-dts/<machine>/`；
  新板只加文件，不改已有板，不改官方 `meta-st`。
- 生成：`cd <ROOT>/layers/meta-mp135 && tools/new-board.sh <machine> --from mp13xsip-v10 --desc "..."`。
- 四层仍要改：`kernel.dts` / `tf-a.dts`(+fw-config/ddr) / `optee.dts` /
  `u-boot.dts`(+dtsi/defconfig)；外加 pinctrl、machine conf、U-Boot defconfig。
- 构建：`tools/build-board.sh <machine>`（临时改 local.conf 的 `MACHINE`，
  结束自动恢复；不要用 `bitbake -R` 假切换）。
- 官方隔离：bbappend 全部带 `MP135_DTS` 守卫；构建前复核
  `bitbake -e stm32mp13-disco | grep MP135_` → `MP135_ACTIVE=0`、`MP135_DTS` 空。
- 已验证要点：PD3/TIM2_CH1=**AF3**；`panel-backlight`/`panel-rgb` 电源用
  `v3v3_ao`；YT8531 由 `recipes-core/phy-tune` 写 `0xA003=0x20F8`
  (内核 YT8531 分支不读 `rx/tx-internal-delay-ps`)；extlinux 用
  `root=PARTLABEL=rootfs` + 显式 `FDT /...dtb`；eMMC 设备名可能
  `mmcblk0/mmcblk1` 变化；默认亮度 3。
- **详细步骤 / 微调表 / 烧录包完整性检查见 `MULTIBOARD_MAP.md`**。

## 6. 网络说明(实测经验,直接引用)

- **接口命名是 `end0`/`end1`**,不是 eth0/eth1(end0=5800a000=ethernet1;end1=5800e000=ethernet2)
- **镜像刻意精简,无网络管理器**:插线不会自动拿 IP,需手动 `udhcpc -i end0` / `udhcpc -i end1`
  (busybox 自带);**双口同插同网段会有路由干扰**,建议一次只用一个口或分网段
- **MAC 地址**:dts 引用 OTP nvmem;板子 OTP 为空时由 U-Boot env 的
  `ethaddr`/`eth1addr` 提供(当前板是占位值 00:11:22:33:44:55/66,可在 U-Boot 里
  `setenv ethaddr <本地管理MAC>; saveenv` 永久修改;每台板要唯一)
- 双网口排错顺序:① `ip a` 看接口与链路(LOWER_UP=物理通)② `ping -I endX <目标>`
  (**必须加 -I**,否则可能走另一个口)③ `cat /proc/net/dev | grep end` 看 TX/RX 计数变化
- **meta-mp135 新 rootfs** 用 systemd-networkd 静态 IP:`end0 10.0.0.101/24`、
  `end1 10.0.1.102/24`、`DHCP=no`、不设默认网关(`recipes-core/network-config`)。
  不要再同时跑 `udhcpc`,否则会多出 10.0.0.14x 地址,iperf/源地址选错。

## 7. 官方板(附录,不维护)

官方 DK 板(512MB/SD 卡)有 ST 现成镜像包,本项目仅在 `stm32mp13-disco-dk` 机器 +
`shuhe-image-core` 上保留构建能力(dk.dts 已还原官方 512MB 版),不主动展开维护。

## 8. 故障排查表

| 症状 | 原因 | 处理 |
|------|------|------|
| 烧录后卡 U-Boot `Cannot load any image` | bootfs 空 | 确认镜像 recipe 含 bootfs 修复行,重烧 |
| `TMPDIR has changed location` | build 目录被移动 | `echo "$PWD/tmp-glibc" > tmp-glibc/saved_tmpdir` |
| `version-going-backwards` 报错 | 版本回退检查 | local.conf 加 `ERROR_QA:remove = "version-going-backwards"` |
| envsetup 缺包警告卡住 | 交互确认 | 管道 `echo y \| source ...` 或补装依赖 |
| 网口 link up 但无 IP | 镜像无 DHCP 客户端(正常) | `udhcpc -i end0` |
| ping 不通但另一口通 | ping 没加 -I,走了别的口 | `ping -I end0 ...` |
| github https 拉取失败 | 网络不稳 | 用 ssh 协议;或本地建 git 镜像到 `downloads/git2/` 离线 fetch |
| locale 报错 | 非 en_US.UTF-8 | `sudo locale-gen en_US.UTF-8` |
| 烧录报 file not found | TSV 引用的 TF-A/FIP/optee/kernel 文件缺失/空 | 跑 `MULTIBOARD_MAP.md` §4.2 验包;重编 |
| `arm-trusted-firmware/`、`optee/`、`kernel/` 空 | 构建/部署未完成(fetch 失败/增量) | 只复用已有 downloads（`YOCTO_DL_DIR`/`DL_DIR`）重编；不要复用 sstate/tmp |
| GitHub timeout 且 URL 出现 `/git/` | 原始 fetch 失败 + MIRRORS 回退 | 复用本地 mirror;取消强制 github |
| WIC 与 TSV 的 vendorfs/rootfs 偏移不一致 | TSV/WIC 来自不同配方 | 用匹配的 TSV/WIC 或重新生成 |
| link 1000M 但 rx_packets 不增长/ARP incomplete | YT8531 `0xA003` RX tap 被清 0 | `phy-tune` 写 `0xA003=0x20F8` |
| `invalid function 2 on pin 51` | PD3 写 AF1/AF2 | 改 AF3 |
| panel-backlight deferred 原因为空 | `v3v3_sw` 未注册 | `power-supply` 改 `v3v3_ao` |
| LCD 高亮度整屏黑闪 | RT9293 最大电流/升压打嗝 | 默认亮度 3;旧板 ≤5 |
| `root ... doesn't exist` | extlinux 旧 PARTUUID/FDTDIR | `PARTLABEL` + 显式 `FDT` |

## 9. 知识文件索引

- `MULTIBOARD_MAP.md` —— **meta-mp135 新板建层/微调/烧录包完整性(2026-11 起首选)**
- `HARDWARE_MAP.md` —— 硬件参数 → 修改点映射(板卡适配问答库;新板结合 MULTIBOARD_MAP)
- `ROLLBACK.md` —— 历史改动的原状与还原方式(铁律 #5,每次改动必须更新)
## 10. 交付物与磁盘清理（2026-11 起）

每块板只保留三类东西：

1. 最新**完整可烧录镜像** 1 个；
2. 最终**源码/UI 备份** 1 个（tar.xz，含 DTS/脚本/二进制/媒体）；
3. `meta-mp135` 的 DTS/patch/提交（真正可回退的源）。

可删：

- 旧 `stm32mp13-disco-test-lcd-*.tar.xz` 的 fix1/fix2/fix3/base（每个约 436MB）；
- `fix4`/`fix5`、`fix4-pkg`、旧中间 `backup-mp13xsip-v10-pwm-*`；
- 空 `build` 目录。

不要删：

- `layers/`、当前 `build-openstlinuxweston-stm32mp13-disco-test/`；
- 最新完整镜像备份、最终 UI 备份 tar；
- `meta-mp135` 提交和 skill 文档。

非活跃 build（如 `build-openstlinuxweston-stm32mp13-disco-dk` 25G、`build-openstlinuxweston-stm32mp2-m33td` 21G）确认不再使用后再删；清理前 `du -sh` / `ls -lt`，清理后 `df -h`。官方 `meta-st` 代码不改。
