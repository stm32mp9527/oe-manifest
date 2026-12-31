# 给 AI 智能体的任务：从零复现 STM32MP13 V10 的 LVGLSharp .NET 图形程序 + 仪表盘 06 入口

> **把这整份文件交给你的电脑上的 AI 智能体，让它直接执行到底。**
> 你不需要懂 Yocto；这份文件是给智能体的操作手册和验收单。智能体不要只给建议，要实际运行命令、检查结果、遇到失败按「排障」继续处理。
> 本文不假设你使用某台实验室服务器或某个用户名：所有路径用 `$WS`/`$HOME`/相对路径，板子地址用 `BOARD_HOST` 显式传入。

## 0. 一句话目标

从 GitHub 上的 `oe-manifest`（`release` 固定版本分支；日常开发用 `develop`，`shuhe-dev` 兼容保留）**全新 repo init/sync** 一份工作区，不改动任何已有旧工作区；**不要求新电脑预先有 downloads 缓存**——没有时由 bitbake 自动联网下载到新 build 的 `downloads/`；如果已有下载缓存，只允许复用 `downloads`（不能复用别人的 sstate-cache / tmp-glibc / 编译产物 / layer 拷贝），用标准 Yocto 流程完成：

1. 安装自建板级层 `meta-mp135`（V10/GK machine 在这里，**不在**标准 `meta-st` 里）和 LVGLSharp 应用层 `meta-lvglsharp`；
2. 在 V10 的构建目录 `build-container` 里 `bitbake lvglsharp-demo`，生成 `/opt/lvglsharp-demo` 的 .deb；
3. 若需要完整系统镜像（推荐用于验证从空 eMMC 启动），在同一环境执行 `./build.sh --image` 构建 `shuhe-test-image-core`：镜像内包含 V10 的 `/usr/bin/v10-early-init`（kernel `init=`）、背光点亮（DTS 默认 0，early-init 写 brightness=2）和带 `06 LVGLSharp` 入口的 `mp13-dashboard`；默认**不**开机自启 `lvglsharp-demo.service`，开机进入仪表盘，点 06 启动 .NET 10 应用，退出回仪表盘；
4. 若本机能访问 V10 板（用 `BOARD_HOST=root@<V10-IP>` 指定），把 `.deb` 装到已有 rootfs 验证应用包（或把完整镜像烧到空白 eMMC 验证完整启动链路）；最后输出可核对证据（路径、`MACHINE`、deb、镜像时间、启动 cmdline、背光亮度、服务状态、抓屏 PNG）。

## 1. 先认清板型，不要选错

标准 `oe-manifest` clone 里 `layers/meta-st` 只有 5 个标准 ST machine：
`stm32mp13-disco-dk`、`stm32mp13-disco-test`、`stm32mp13-disco`、`stm32mp1`、`stm32mp1-efi`。
**这 5 个都不是我们的板子**（`-dk`/`-test` 是保留的标准配置，不要给 V10/GK 用）。

我们的板子：

| 板子 | machine | DTS 目录 | 正式构建目录 |
|---|---|---|---|
| MP13xSIP V10（当前唯一上板验证的板） | **`mp13xsip-v10-adc`**（基础 `mp13xsip-v10`） | `meta-mp135/recipes-bsp/board-dts/mp13xsip-v10*` | `build-container` |
| GK MP135 V01（当前没有板，先不复现上板） | `gk-mp135-v01-opteemin`（基础 `gk-mp135-v01`） | `meta-mp135/recipes-bsp/board-dts/gk-mp135-v01` | `build-openstlinuxweston-stm32mp13-disco-test` |

`meta-mp135` 不在 `default.xml` 里；**本仓库的 LVGLSharp skill 模板已带它的快照**：
`.repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/meta-mp135/`
运行 skill 里的 `install-layer.sh` 会自动复制到 `<工作区>/layers/meta-mp135`，并生成 `build-container`。
所以 clone 后还没运行 `install-layer.sh` 之前看不到 V10/GK machine 是正常的；不要在 `layers/meta-st` 里找它们。

> **当前 V10 发布模板/发布包（`20261231-183302`）的 SDR/SCOPE 基线（SDR 短波 5–15 MHz 版 + SCOPE 2026-12-22 基线；2026-12-31 更新）**
>
> 当前 5 寸小屏 V10 是 **ADC5 单端改造板**：`PB1 = ADC1_INP5`（SDR，channel 5）、
> `PF12 = ADC1_INP6`（SCOPE，channel 6）；PB0/PB1 与 ETH1 共用，因此 DTB 禁用
> `&ethernet1`（end0 不可用），**end1 静态 10.0.1.102/24 工作**。模板已恢复：
> `kernel.dts` 中 `adc-stream@48003000` 的 `shuhe,channels = <5>`、
> `shuhe,scope-channel = <6>`，`adc1_in0_pins_a` 同时把 PB1/PF12 配成 ANALOG，
> 热保护 90/105 °C，5 寸默认方向 `v10,ltdc-rotation=<0x01>`、`v10,panel-invert-y=<0>`；
> `/usr/share/v10-panel/panel-5.dtb` 哈希 `1d93a8c7…`、`panel-7.dtb` 哈希 `a820df60…`。
> **SDR 使用 2026-12-24 短波版源码（SW 5–15 MHz，5 kHz 栅格；5 MS/s ADC 在 4 个
> 2.5 MHz Nyquist 区折叠到 0–2.5 MHz 基带；2 阶 CIC R=20 + 64 抽头 FIR ÷5 + 81 抽头
> 信道 FIR；48 kHz 立体声音频；32768 点搜索 FFT 按短波米波段扫描；UI 显示
> `V10 SDR / SW 5-15 MHz`）**，源码已去掉第三方机型名 `2000OK`；`gk-sdr-radio` 由
> recipe 以 `-DNO_ADC_ENTER -fno-tree-vectorize` 构建。`SCOPE` 仍为 PF12/ch6 2026-12-22
> 基线（3 点中值/64 点平滑/AC 去斜率/2px/30000 点/线性触发）；`snd-pwm-dac` 同时支持
> 16k/48k Hz，`adc_capture` 直接写 FIFO、支持 SIGTERM 优雅退出。**不要**把上述 DTB
> 改回标准板的 `channels=<6>` 或删除 `scope-channel`，也不要改回 0.1–1.7 MHz 中波 SDR，
> 否则 SDR/SCOPE 会再次回归。

## 2. 硬性规则（必须遵守）

1. **干净工作区**：在当前 Linux 构建机上新建空目录（例如 `$HOME/work/lvgl-demo-YYYYmmdd-HHMMSS`，或任意空目录）；**不要动已有工作区/构建目录，也不要覆盖别人的 `layers/meta-mp135`**。
2. **downloads 规则（新电脑不需要预先准备 downloads）**：
   - 如果你从同事/实验室拿到已有的 `downloads` 目录，可以 `export YOCTO_DL_DIR=<已有 downloads 目录>`；**全新电脑没有这个目录就跳过**，bitbake 会自动联网下载到新 build 自己的 `$BUILD_DIR/downloads`；
   - **绝对不要设置 `SSTATE_DIR`/`SSTATE_MIRRORS` 指向旧构建，不要拷贝旧 `sstate-cache`、`tmp-glibc`、`build-*` 或已编译产物**。新 build 必须在自己的 `build-container/sstate-cache` 里从源码编译；
   - 不要从别人的工作区拷贝 `meta-mp135`/其它层，必须用本仓库 skill 模板自带的层（这样才是 clone 可复现）。
3. 不要在模板之外手改 kernel / U-Boot / TF-A / OP-TEE / DTS / 分区；V10 的板级启动配置已经在 `templates/meta-mp135/` 模板里（稳定交付）：
   - `stm32mp-extlinux.bbappend` 按 machine 的 `MP135_EARLY_INIT` 生成 `init=`（V10=`/usr/bin/v10-early-init`，GK=`/usr/bin/gk-early-init`）；
   - `v10-demo-assets` recipe 编译安装 `/usr/bin/v10-early-init`、`/usr/bin/v10-dashboard-{stop,resume,run}`、面板/仪表盘运行时和 `/etc/v10-panel-flip`；
   - V10 的 `mp13xsip-v10-adc` DTS 默认背光为 0（避免上电闪屏），由 `v10-early-init` 在 fb0 就绪后写 `brightness=2`；
   - 默认只由 early-init supervisor 拉起仪表盘，`mp13-dashboard.service` 和 `lvglsharp-demo.service` 都不 enabled，避免两个图形程序同时开机启动。
   - 04 SCOPE / 05 SDR 基线固定为：SCOPE 用 2026-12-22 PF12/ch6 基线；SDR 用 2026-12-24
     短波 5–15 MHz 版（`V10 SDR / SW 5-15 MHz`，无第三方品牌 `2000OK`）。`kernel.dts` 必须保留
     ADC5 单端配置（`shuhe,channels = <5>`、`shuhe,scope-channel = <6>`、PB1/PF12 ANALOG、
     `&ethernet1` disabled、thermal 90/105 °C）；`panel-5.dtb` / `panel-7.dtb` 必须为
     `1d93a8c7…` / `a820df60…`；`gk-sdr-radio` 必须由短波源码构成（`check-image.sh` 会检查
     bootfs DTB 属性、面板哈希以及 SDR 二进制中的 `SW 5-15 MHz` / 无 `2000OK`）。
   - 字体/素材/第三方许可必须保留：`/opt/lvglsharp-demo/THIRD-PARTY-NOTICES.md` 与
     `/opt/lvglsharp-demo/licenses/`（Noto OFL、SixLabors 许可与 Apache-2.0、LVGLSharp/LVGL MIT、
     .NET MIT/第三方声明、font8x8 公有领域）；`check-image.sh` 会检查这些文件存在。
   若你是在已有旧工作区更新模板，先执行 `FORCE_BOARD_LAYER=1 FORCE_LAYER=1 ./install-layer.sh` 刷新 `layers/meta-mp135` 与 `layers/meta-lvglsharp` 再构建。
4. 每一步失败都要停下来查原因并修复，不要伪造成功；最终报告必须包含实际命令输出摘要。
5. 直接 `git clone oe-manifest` 只得到 manifest 和 `agents/`，**不是完整 Yocto 工作区**；必须按第 4 节 `repo init` + `repo sync` 拉齐 `layers/openembedded-core` 等层。

## 3. 先检查并准备这台新电脑（不要假设实验室环境存在）

### 3.1 最低要求

- **Linux 构建机**：推荐 x86_64 的 Ubuntu 22.04/24.04 或其他等效 Linux（arm64 未在本文验证）；Windows/macOS 需要 WSL2、Docker 或 Linux VM，脚本不能原生跑在非 Linux shell。
- **磁盘**：至少 60GB 可用（只构建 `lvglsharp-demo`；若还要 `--image` 完整镜像需要更多空间，建议 ≥100GB）。
- **网络**：能访问 GitHub（`repo sync`）和 `dot.net`（首次安装 .NET 10 SDK；若预装 SDK 可离线）；没有 `downloads` 缓存时，bitbake 需要联网下载 Yocto/工具链/源码包（数据量可能数 GB 到数十 GB，视构建目标而定）；若已有 downloads 缓存可只复用下载缓存加速。
- **基础命令**：`git`、`repo`、`python3`、`curl`（或 `wget`）、`ssh`（仅上板部署需要）。
- **可选板子**：能通过 SSH 到达 V10（板端 dropbear，默认 22 端口）。**没有板子也能完成阶段 A 并汇报构建产物**，不要猜密码或改网络。

### 3.2 安装 Ubuntu 构建依赖（AI 执行；需要 sudo 时先向用户确认）

```bash
sudo apt-get update
sudo apt-get install -y \
  chrpath diffstat lz4 gawk git git-lfs texinfo gcc-multilib build-essential \
  socat cpio unzip python3 python3-pip python3-git python3-jinja2 xz-utils \
  debianutils iputils-ping libegl1-mesa libsdl1.2-dev zstd file \
  bsdmainutils curl wget ca-certificates openssh-client libicu-dev locales libacl1 \
  e2fsprogs device-tree-compiler python3-pexpect python3-subunit
sudo locale-gen en_US.UTF-8 2>/dev/null || true
```

安装/检查 `repo` 工具（apt 源里没有该包或下载失败时用 GitHub 镜像的官方启动器）：

```bash
if ! command -v repo >/dev/null 2>&1; then
  sudo apt-get install -y repo || {
    mkdir -p "$HOME/.local/bin"
    curl -fsSL https://raw.githubusercontent.com/GerritCodeReview/git-repo/main/repo \
      -o "$HOME/.local/bin/repo"
    chmod +x "$HOME/.local/bin/repo"
    export PATH="$HOME/.local/bin:$PATH"
  }
fi
# 默认 gerrit.googlesource.com 在国内/部分网络会超时；统一先用 GitHub 镜像（可正常工作）：
export REPO_URL=https://github.com/GerritCodeReview/git-repo
# 若你的网络访问 github.com 需代理，请先设置 HTTPS_PROXY/ALL_PROXY；可用下面命令自检：
# curl -fsSLI --max-time 10 https://github.com >/dev/null && echo GITHUB_OK
```

检查环境并记录（保留输出用于最终报告）：

```bash
uname -a
df -h .
free -h
command -v repo git python3 curl ssh
locale | grep LANG
```

如果 `df -h .` 不足 60GB，先清理/换目录，不要开始构建；如果 `locale` 不是 `en_US.UTF-8`，先执行 `sudo locale-gen en_US.UTF-8` 并在当前 shell 设置 `export LANG=en_US.UTF-8 LC_ALL=en_US.UTF-8`。

### 3.3 .NET 10 SDK

不需要用户手工安装：阶段 A 的 `./bootstrap-dotnet.sh` 会把 .NET 10 SDK 安装到 `$HOME/.dotnet`；`build.sh` 也会在发现没有 .NET 10 时自动调用它（若系统已有 `/usr/bin/dotnet` 且为 10.x，会自动复用）。
如果构建机不能访问 `https://dot.net`：让用户提供已安装的 .NET 10 SDK 路径，设置 `export DOTNET_ROOT=<SDK所在目录>`（该目录下应有可执行的 `dotnet`），或设置 `export LVGLSHARP_DOTNET=<dotnet可执行文件>` 后再 `build.sh`。

### 3.4 板子地址（上板阶段才需要）

脚本不预设任何固定板子 IP；所有部署/验证/抓屏命令都必须显式传 `BOARD_HOST`：
```bash
export BOARD_HOST=root@<V10-IP>    # 把 <V10-IP> 换成你的 V10 实际 IP（实验室旧环境曾用 10.10.2.230，仅作示例）
```
如果本机不在板子网络上，先跳过阶段 B，只完成构建并报告结果。

## 4. 阶段 A：在 Linux 构建机上从零 clone + 构建（核心）

> 下面的命令在**安装了上述依赖的 Linux 构建机**上执行：可以直接在你的新电脑上跑，也可以在通过 SSH 进入的共享构建机/容器里跑。环境变量 `WS` 是本次全新工作区路径，可自行选择；不要复用任何已有 build 目录或 sstate。

```bash
set -e
unset BBPATH BUILDDIR SSTATE_DIR SSTATE_MIRRORS 2>/dev/null || true

# 全新空目录（相对 $HOME/work 或任意空目录）
export WS="${WS:-$HOME/work/lvgl-demo-$(date +%Y%m%d-%H%M%S)}"
mkdir -p "$WS" && cd "$WS"
echo "WS=$WS"

# 如果 AI 每条命令都在新 shell 执行，后续命令里请重新 export WS 和 BOARD_HOST。
# 可选：只复用已有 downloads；全新电脑没有就跳过，让 bitbake 自行下载
# export YOCTO_DL_DIR=<已有 downloads 目录>
# 注意：不要设置 YOCTO_SSTATE_DIR / SSTATE_DIR！新构建自己从头编译

# 1) 同步 manifest + 标准 Yocto 层（使用 HTTPS，无需预先配置 GitHub SSH key）
export REPO_URL="${REPO_URL:-https://github.com/GerritCodeReview/git-repo}"
repo init --no-clone-bundle -u https://github.com/stm32mp9527/oe-manifest.git -b release -m default.xml   # 固定各子仓库 SHA；日常开发可用 -b develop
repo sync -j4 --no-clone-bundle
# 校验标准层都同步下来（允许 repo 输出若干 warning，但目录必须存在）
test -d layers/openembedded-core/meta
test -d layers/meta-openembedded/meta-oe
test -d layers/meta-st/meta-st-stm32mp

# 2) 安装 skills（把 agents/skills_* 注册给 AI；只写用户 home，不依赖某台机器）
sh .repo/manifests/agents/setup.sh

# 3) 安装自建层 + LVGLSharp 层 + 生成 V10 build-container
cd "$WS/.repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts"
./install-layer.sh
# 期望输出包含：
#   [ok] board layer copied from repo snapshot to .../layers/meta-mp135
#   [ok] created mp13xsip-v10 build dir .../build-container ...
#   [info] ... MACHINE=mp13xsip-v10-adc EXPECTED_MACHINE=mp13xsip-v10-adc

# 校验板级配置已生成
test -f "$WS/layers/meta-mp135/conf/machine/mp13xsip-v10-adc.conf"
grep -q '^MACHINE = "mp13xsip-v10-adc"' "$WS/build-container/conf/local.conf"
grep -q 'meta-mp135' "$WS/build-container/conf/bblayers.conf"
grep -q 'meta-lvglsharp' "$WS/build-container/conf/bblayers.conf"

# 4) .NET SDK + 构建应用包
./bootstrap-dotnet.sh   # 首次会下载 .NET 10 SDK 到 $HOME/.dotnet；已有 10.x 会跳过
./build.sh              # bitbake lvglsharp-demo（首次会从源码编译依赖；可能耗时较久，耐心等待）
```

> 第一次构建可能需要数小时（取决于 CPU/网络/是否提供 downloads），首次要从源码编译工具链和依赖，且没有 downloads 缓存时还需要先联网下载源码包；只要 `build.sh` 没有报错退出就继续等待/查看日志。全新电脑没有 `YOCTO_DL_DIR` 也可以直接这样构建。
> 应用包 `bitbake lvglsharp-demo` 只需要较小编译量；若要从空盘生成完整系统镜像，执行 `./build.sh --image`（等价于 `bitbake shuhe-test-image-core`，首次全量编译耗时很长，且需要更大磁盘）。完整镜像的启动链路检查见 4.1。

### 阶段 A 验收（必须看到这些结果）

```bash
cd "$WS"
DEB=$(ls -t "$WS"/build-container/tmp-glibc/deploy/deb/*/lvglsharp-demo_*.deb | grep -vE -- '-(dbg|dev)' | head -n 1)
echo "DEB=$DEB"
ls -lh "$DEB"
# 期望存在，大约 26MB
source layers/openembedded-core/oe-init-build-env build-container >/dev/null 2>&1
bitbake -e shuhe-test-image-core 2>/dev/null | grep -E '^(MACHINE|IMAGE_INSTALL)=' | head -n 3
# 期望 MACHINE="mp13xsip-v10-adc" 且 IMAGE_INSTALL 里包含 lvglsharp-demo、v10-demo-assets、lcd-fix
```

如果 `build.sh` 报 `dotnet not found`/`MSB1009`：确认 `./bootstrap-dotnet.sh` 成功，且 `$HOME/.dotnet/dotnet --list-sdks` 有 `10.x`（或已设置 `DOTNET_ROOT` 指向已有 .NET 10 SDK）。
把 `WS` 记下来，下一步会用到。

### 4.1 完整镜像（`./build.sh --image`）必须检查的 V10 启动配置

`./build.sh --image` 在 `bitbake shuhe-test-image-core` 结束后会自动执行 `package-release.sh` 生成自包含烧录目录（含 `FlashLayout_emmc_v10-lvglsharp-release.tsv`，写 FIP-A/B 双槽）并执行 `check-image.sh` 离线验收；任何菜单依赖/启动配置/服务启用状态/flash TSV 引用缺失都会直接失败，避免把缺文件的镜像当可发布版本。

也可在构建机手工复跑离线核对：

```bash
cd "$WS"
# 1) 确认本次构建确实用了最新模板（不是旧 layers/meta-mp135）
FORCE_BOARD_LAYER=1 FORCE_LAYER=1 \
  .repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts/install-layer.sh
grep -n "MP135_EARLY_INIT" layers/meta-mp135/conf/machine/mp13xsip-v10.conf
grep -n "v10-demo-assets\|lcd-fix" layers/meta-mp135/conf/machine/mp13xsip-v10.conf
test -f layers/meta-mp135/recipes-apps/v10-demo-assets/v10-demo-assets.bb
# 2) 重新构建镜像；若 deploy/images 下仍是旧时间戳，清理镜像任务后重编（不动 downloads/sstate）
source layers/openembedded-core/oe-init-build-env build-container >/dev/null 2>&1
bitbake shuhe-test-image-core
ls -lt tmp-glibc/deploy/images/mp13xsip-v10-adc/shuhe-test-image-core-*rootfs*.ext4 | head -n 2
# 3) IMAGE_INSTALL/启动参数检查
bitbake -e shuhe-test-image-core 2>/dev/null | grep '^IMAGE_INSTALL=' | tr ' ' '\n' | grep -E 'lvglsharp-demo|v10-demo-assets|mp13-dashboard|lcd-fix|mp135-v10-demo|alsa-utils'
bitbake -e stm32mp-extlinux 2>/dev/null | grep -E '^(MP135_EARLY_INIT|UBOOT_EXTLINUX_KERNEL_ARGS)='
# 期望：MP135_EARLY_INIT="/usr/bin/v10-early-init"；UBOOT_EXTLINUX_KERNEL_ARGS 含 init=/usr/bin/v10-early-init
# 4) 手工复跑自动验收（或让 build.sh --image 自动跑）
RELEASE_DIR=$(ls -dt build-container/tmp-glibc/deploy/release/mp13xsip-v10-lvglsharp-release-* | head -n 1)
echo "RELEASE_DIR=$RELEASE_DIR"
.repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts/check-image.sh "$RELEASE_DIR"
```

期望与解释：
- `UBOOT_EXTLINUX_KERNEL_ARGS` 对 V10 必须是 `init=/usr/bin/v10-early-init`（**不能**是 `gk-early-init`，GK 板才会用 `gk-early-init` 且 `gk-fastboot` 只在 GK machine 安装）。
- 镜像 rootfs 必须包含 `v10-demo-assets` 包：`/usr/bin/v10-early-init`、`/usr/bin/v10-dashboard-stop`、`/usr/bin/v10-dashboard-resume`、`/usr/bin/mp13-dashboard`、`/etc/v10-panel-flip`、`/etc/systemd/system/mp13-dashboard.service`、`/usr/bin/v10-bootanim`（来自 `lcd-fix`）。
- 演示功能必须齐全（`check-image.sh` 自动逐项检查）：
  - 01 MUSIC：`/root/pwm_wav_loop.sh`、`/root/pwm_wav_loop_stop.sh`、`/root/pwm_mp3_loop.sh`（兼容旧调用名，实际循环合法 demo WAV）、`/root/pwm_mp3_loop_stop.sh`、`/root/demo_chime.wav`（构建时生成的合法可分发示例 WAV，不再携带旧 `juebieshu.wav`）、`/root/snd-pwm-dac.ko`、`/usr/bin/aplay`；
  - 02 TERMINAL：`/usr/bin/mp13-term`、`/root/mp13-terminal.sh`、`mp13-terminal.service`；
  - 03 VIDEO：`/usr/bin/mp13-video`、`/root/mp13-video-play.sh`、`/root/video.rgb565`、`/root/video.wav`（构建时生成的 3s 800×480 RGB565 几何动画 + WAV，合法可分发）；
  - 04 SCOPE：`/root/mp135_pf12_wave_smp.ko`、`mp135-pf12-adc.service`（读取 DTB `shuhe,scope-channel=<6>`，固定 PF12/ch6；2026-12-22 示波器基线：3 点中值/64 点平滑、AC 去斜率、2px 线宽、30000 点采集与线性触发）；
  - 05 SDR：`/root/adc/mp135_adc_stream_5ms.ko`、`/root/adc/adc_capture`、`/usr/bin/gk-sdr-radio`、`/root/mp13-sdr-once.sh`（PB1/ch5，**短波 5–15 MHz**：5 kHz 栅格、4 个 2.5 MHz Nyquist 区折叠到 0–2.5 MHz 基带、2 阶 CIC R=20 + 64 抽头 FIR ÷5 + 81 抽头信道 FIR、48 kHz 立体声音频、32768 点搜索 FFT 按短波米波段扫描；UI 显示 `V10 SDR / SW 5-15 MHz`，已移除 `2000OK` 字样；`gk-sdr-radio` 以 `-DNO_ADC_ENTER -fno-tree-vectorize` 构建，模块切换由 service 脚本独占）；`snd-pwm-dac` 同时支持 16k/48k Hz，`adc_capture` 直接写 FIFO 并支持 SIGTERM 优雅退出；
  - 06 LVGLSharp：`/opt/lvglsharp-demo/lvglsharp-demo`、`/opt/lvglsharp-demo/assets/fonts/NotoSansSC-Regular.otf`、`/usr/lib/systemd/system/lvglsharp-demo.service`；应用为 **Starry Night Pilot** 3D 像素·星月夜飞机游戏（Auto Pilot 自动巡航、鼠标控机头/左键长按加速/右键机炮、静置 3 秒自动恢复、48 kHz 程序化 PWM DAC 音频、退出回仪表盘），画面/音乐/音效全部由代码实时生成。
- 驱动模块由 `mp135-v10-demo.bb` 针对本次构建内核编译（vermagic 必须与 rootfs `/lib/modules/<ver>` 匹配）。
- 启动镜像/FIP 回归：V10 的 OP-TEE 必须保持默认日志/配置（GK 的 `CFG_TEE_CORE_LOG_LEVEL=0 CFG_STM32MP_PROVISIONING=n` 不能套到 V10，否则 BL32 会在 `Booting BL32` 后死住并触发 0x74 复位循环）；`check-image.sh` 会检查 FIP 中保留默认 OP-TEE 配置字符串。
- 烧录包自动生成在 `build-container/tmp-glibc/deploy/release/mp13xsip-v10-lvglsharp-release-*/`，使用其中的 `FlashLayout_emmc_v10-lvglsharp-release.tsv`：0x01/0x03 使用本次生成的 USB programmer TF-A/FIP，0x04/0x05 TF-A、0x08/0x09 FIP-A/B 都来自本次构建（FIP-B 冗余写入同一 FIP），`u-boot-env` 保持 `none`；`check-image.sh` 会逐行校验 TSV 引用的文件存在且非空。
- 服务默认状态：`lvglsharp-demo.service` 为 `disabled`；`mp13-dashboard.service` 不进入 `basic.target.wants`（避免和 early-init supervisor 的 dashboard 双开）；`time-sync.timer` 可 enabled；仪表盘由 `/usr/bin/v10-early-init` fork 的 supervisor 拉起。
- 背光：V10 内核 DTS（`mp13xsip-v10-adc/kernel.dts`）`default-brightness-level = <0>` 是故意的，`v10-early-init` 等 fb0 就绪后写 `/sys/class/backlight/panel-backlight/brightness=2`；如果 rootfs 缺 `v10-demo-assets`/init 不是 `v10-early-init`，屏幕会黑。
- 屏幕方向（当前板子是 **5 寸小屏**）：模板 `kernel.dts` 的 `/chosen` 默认已是 5" profile：`v10,ltdc-rotation = <0x01>`、`v10,panel-invert-y = <0>`（LTDC 硬件 `ROTATE_0`，无上下/左右翻转）；`check-image.sh` 会检查 bootfs 默认 DTB 为 `0x01`。若换 7" 大屏：板上执行 `lcd-sync 7` 后 `reboot`（或 `LCD_SIZE=7`）；切回 5" 用 `lcd-sync 5` 后 `reboot`。`lcd-sync` 会从 `/extlinux/extlinux.conf` 的 `FDT` 自动定位当前 bootfs DTB（支持 `stm32mp135f-mp13xsip-v10-adc.dtb` 与旧 `-dmaprio.dtb`）；屏幕上下颠倒/镜像时先确认 `/sys/firmware/devicetree/base/chosen/v10,ltdc-rotation` 是否为对应屏幕的 `0x01`（5"）或 `0x21`（7"）。
- SDR/SCOPE 基线（本次已恢复）：`check-image.sh` 检查 bootfs DTB 同时存在 `shuhe,channels = <0x05>` 与 `shuhe,scope-channel = <0x06>`，检查 rootfs 的 `panel-5.dtb`/`panel-7.dtb` 哈希分别匹配 `1d93a8c7…`/`a820df60…`，并检查 SDR 二进制含 `SW 5-15 MHz` 且不含旧中波 UI/`2000OK`；旧标准板 DTB（`channels=<6>`、无 `scope-channel`）或旧中波 SDR/模块会被判 FAIL。
- 板上核对 SDR/SCOPE（串口 root shell 或 SSH；`od -x` 输出 `0500`/`0600` 表示 little-endian 的 5/6）：
```bash
# bootfs DTB 属性（应分别为 0500、0600）
cat /sys/firmware/devicetree/base/soc/bus@5c007000/adc-stream@48003000/shuhe,channels | od -x
cat /sys/firmware/devicetree/base/soc/bus@5c007000/adc-stream@48003000/shuhe,scope-channel | od -x
# 启动 SDR（service 为 Type=simple，用 --no-block 避免阻塞）
systemctl start --no-block mp13-sdr-once.service; sleep 12
tail -n 25 /root/sdr-trace.log   # 短波版：adc ~5.0 MS/s、audio ~48000 fps、drops 0
dmesg | grep -E 'mp135-adc-stream|mp135_pf12_wave|PWM DAC'
# 退出：点 SDR 的 EXIT/ESC，或等价地终止 gk-sdr-radio；应恢复 PF12/ch6 与仪表盘
kill -TERM "$(pidof gk-sdr-radio)"; sleep 6
dmesg | tail -n 8               # 期望 mp135_pf12_wave ... ch6 diff=0x0, 20000 samples
ps w | grep -E 'mp13-dashboard|gk-sdr|adc_capture' | grep -v grep
# 示波器：点 04 SCOPE（或 printf 'scope\n' > /tmp/mp13-ui.cmd）；dmesg 应出现
# mp135_pf12_wave ... ch6 diff=0x0, 30000 samples，/sys/bus/.../driver 指向 mp135_pf12_wave
```
- 注意：当前 V10 是 ADC5 单端改造板，`&ethernet1`（end0）在 DTB 中被禁用是正常且必要的；网络用 end1（`10.0.1.102/24`）或串口 root shell。

**完整烧录验证（有板条件时必须做一次）**：用生成的 release 目录（`RELEASE_DIR`）下的 `FlashLayout_emmc_v10-lvglsharp-release.tsv` 和配套文件，经 STM32CubeProgrammer 烧到**空白 eMMC**；从 0x01/0x03 到 0x04..0x13 必须一次完成、不出现 0x01/0x03 循环。烧完断电、恢复正常启动，连续做多次断电冷启动和热复位，串口不得出现 `Reset reason (0x74)` 循环，应进入 Linux 仪表盘。上板后检查：
```bash
ssh "$BOARD_HOST" 'cat /proc/cmdline; echo; cat /sys/class/backlight/panel-backlight/brightness; echo; pidof mp13-dashboard; systemctl is-enabled lvglsharp-demo.service 2>&1; ls /usr/bin/v10-early-init /root/mp135_pf12_wave_smp.ko /root/adc/mp135_adc_stream_5ms.ko /root/adc/adc_capture /root/demo_chime.wav /root/video.rgb565 /root/mp13-video-play.sh'
# 期望：cmdline 含 init=/usr/bin/v10-early-init；brightness > 0；仅一个 mp13-dashboard；lvglsharp-demo 为 disabled；演示文件齐全
```
屏幕上应先看到数核智能启动画面/仪表盘（带右上角 `06 LVGLSharp`）；逐项点击 01 MUSIC、02 TERMINAL、03 VIDEO、04 SCOPE、05 SDR、06 LVGLSharp，确认都能进入并正常返回主界面（06 进入 Starry Night Pilot：无鼠标操作时为 AUTO PILOT 自动巡航；移动鼠标切 MANUAL FLIGHT 并由光标控制机头，左键长按加速、右键机炮，停止操作 3 秒回 AUTO PILOT；板载音频口有引擎/音乐/机炮声；点右上角“退出”回仪表盘）。若板子不在本机网络，不要伪造上板结果；在报告中写明“已构建新镜像但未烧录”，并列出新镜像/release 目录路径、SHA256 和时间戳。

### 4.2 发布分支与版本固定

- `develop`：日常开发/修复；验证通过后再合入 `release`。
- `release`：正式演示/交付；其 `default.xml` 与 `release.xml` 把全部子仓库（`meta-st-openstlinux`、`meta-st-stm32mp`、`openembedded-core`、`meta-openembedded`、`bitbake`、`meta-st-*`）固定到具体 commit（不再跟随分支浮动），`oe-manifest` 自身由 release commit/tag 固定。
- `shuhe-dev` 保留与 `develop` 同步，兼容旧文档/旧命令。
- 当前正式版本记录见仓库根 `RELEASE_V10.md`：`v10-demo-release-20261231`（当前正式包 `20261231-183302`：离线完整构建/检查通过；此前同基线包已在 V10 5 寸小屏实板验证启动、仪表盘、01–03、SCOPE 与 06 LVGLSharp 鼠标交互/退出返回；2026-12-31 已恢复 ADC5 DTB/SCOPE、把 SDR 切回短波 5–15 MHz 版并加入完整字体/第三方许可文件；最终 `183302` 的短波 SDR 上板/退出复测因发布时板子被并行会话占用而待补做，详见 `RELEASE_V10.md`；旧 `20261230-rc1`、`20261231-163943`、`20261231-174803` 已由新包取代）。归档包含 `mp13xsip-v10-lvglsharp-release-20261231-183302.tar.gz`、包内 `SHA256SUMS`、构建/检查日志与 `ARTIFACTS-183302.sha256`。
- 每个通过验收的正式 release 在 GitHub 打独立版本标签（如 `v10-demo-release-YYYYMMDD`），并保留锁定清单、完整烧录包、SHA256、构建日志、串口/上板测试日志和已知限制；保留上一稳定版便于回退。

### 4.3 字体、素材和第三方许可合规（领导要求“不能有任何侵权”）

已对模板和最终 rootfs 做审计，许可文本随镜像安装到
`/opt/lvglsharp-demo/licenses/`，总说明见 `/opt/lvglsharp-demo/THIRD-PARTY-NOTICES.md`
和仓库根 `THIRD-PARTY-NOTICES.md`：

- **Noto Sans SC Regular**（UI 字体，含 `fonts-src` 原字体与子集 OTF）：© 2014-2020 Adobe；
  **SIL OFL 1.1**，已安装完整 `NotoSansSC-OFL.txt`（含版权、Noto 商标说明、完整 OFL 正文）；
  Noto 是 Google 商标，仅用于标识字体本身。
- **SixLabors.Fonts / ImageSharp / ImageSharp.Drawing**（LVGLSharp 的传递依赖，app 无直接
  PackageReference）：© Six Labors；**Six Labors Split License 1.0** 第 2 节对 Transitive
  Package Dependency 授予 **Apache License 2.0** 选项；已同时安装 `SixLabors-LICENSE.txt`
  和 `Apache-2.0.txt`。**若以后在 csproj 直接引用 SixLabors 包，必须先按该许可重新评估/购买商业许可**。
- **LVGLSharp 9.5.1**（© IoTSharp contributors，**MIT**；`LVGLSharp-MIT.txt`）与 **LVGL**
  （© LVGL Kft，**MIT**；`LVGL-MIT.txt`）。
- **.NET 10 runtime/host/aspnetcore**（© Microsoft，**MIT**）：安装 `dotnet-LICENSE.txt` 与
  Microsoft 原始 `dotnet-THIRD-PARTY-NOTICES.txt`。
- **font8x8_basic.h**：Daniel Hepper / Marcel Sondaar / IBM VGA，**Public Domain**（源码头保留；
  `font8x8-PUBLIC-DOMAIN.txt`）。
- **演示音频/视频**：`demo_chime.wav`、`video.wav`、`video.rgb565` 均由
  `gen_demo_media.py` 在构建时合成；最终 rootfs **没有** `juebieshu.wav`、`duanfa.mp3`、
  旧外部视频或 `2000OK` 等第三方品牌字样（`check-image.sh` 自动检查）。
- 仪表盘/SDR/SCOPE/终端/视频播放器及“数核智能”启动 logo 为项目自有 C 源码/位图
  （`logo_bits.h` 生成）；带 `SPDX-License-Identifier: GPL-2.0` 的项目 C 源码/内核模块
  （含 `gk_sdr_radio.c`）按 **GPL-2.0** 发布，已安装完整 `GPL-2.0.txt`，对应源码位于
  本 manifest 仓库 `agents/skills_app/shuhe-ostl-lvglsharp/templates/`。
- 发布时请保留 `/opt/lvglsharp-demo/licenses/`（共 9 个许可文本：Noto OFL、SixLabors 许可、
  Apache-2.0、LVGLSharp MIT、LVGL MIT、.NET MIT/第三方声明、font8x8 公有领域、GPL-2.0）、
  `/opt/lvglsharp-demo/THIRD-PARTY-NOTICES.md` 和仓库根 `THIRD-PARTY-NOTICES.md`，不要删除或改名。

## 5. 阶段 B：部署到 V10 板（仅在本机能 ssh 到板子时执行）

**如果阶段 A 在本机完成且本机能 ssh 板子**，直接进入下面「1) 检查板子」；**如果阶段 A 在远端构建机/容器里完成**，先把脚本和 deb 取回本机相对目录（不要假设远端主机别名或容器名）：

```bash
# 在能 ssh 板子的本机执行；准备相对目录
DEPLOY_DIR=./lvglsharp-deploy
mkdir -p "$DEPLOY_DIR/scripts"

# 远端构建机：把 <REMOTE_BUILD_HOST> 换成你的 SSH 别名/IP，<REMOTE_WS> 换成阶段 A 的 WS 路径。
# 若 WS 位于远端容器内，先用你的 Docker/SSH 方式把它映射或拷贝到构建机宿主可见路径。
# scp -r <REMOTE_BUILD_HOST>:<REMOTE_WS>/.repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts/. "$DEPLOY_DIR/scripts/"
# scp <REMOTE_BUILD_HOST>:<REMOTE_WS>/build-container/tmp-glibc/deploy/deb/cortexa7t2hf-neon-vfpv4/lvglsharp-demo_1.0-r0.0_armhf.deb "$DEPLOY_DIR/lvglsharp-demo.deb"
# 然后使用：
# export SCRIPTS="$PWD/$DEPLOY_DIR/scripts"
# export DEB="$PWD/$DEPLOY_DIR/lvglsharp-demo.deb"
```

如果阶段 A 就在本机，则不需要拷贝：

```bash
export SCRIPTS="$WS/.repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts"
export DEB=$(ls -t "$WS"/build-container/tmp-glibc/deploy/deb/*/lvglsharp-demo_*.deb | grep -vE -- '-(dbg|dev)' | head -n 1)
ls -lh "$DEB"
```

### 1) 检查板子是否可达

```bash
export BOARD_HOST=root@<V10-IP>   # 替换为你的 V10 实际 IP（新 shell 里也需重新设置）
ssh -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=5 "$BOARD_HOST" \
  'echo BOARD_OK; cat /proc/device-tree/model; echo; cat /sys/class/graphics/fb0/virtual_size'
```

- 期望看到 `BOARD_OK`、`MP13xSIP V10 ...`、`800,480`。
- **若不可达**：不要修改网络、不要改服务器配置，也不要假装完成；把阶段 A 产物 `$DEB` 和构建结果报告出来即可（说明板子不在本机网络/没有板子）。

### 2) 部署并验证（可达时）

```bash
BOARD_HOST="$BOARD_HOST" "$SCRIPTS/deploy.sh" "$DEB"
BOARD_HOST="$BOARD_HOST" "$SCRIPTS/verify.sh" --reboot
BOARD_HOST="$BOARD_HOST" "$SCRIPTS/capture.sh" ./fb.png
```

- `deploy.sh` 安装 .deb 后默认保持“仪表盘 + 06 LVGLSharp 入口”模式：会把 `lvglsharp-demo.service` 设为 disabled 并调用 `v10-dashboard-resume` 回到仪表盘（不再默认开机自启；如确需开机自启，可手动 `systemctl enable lvglsharp-demo.service`，但不建议和仪表盘入口同时作为默认演示链路）。
- `verify.sh --reboot` 会重启板子并等待回来，检查 `init=/usr/bin/v10-early-init`、背光亮度 > 0、默认仪表盘进程存在、`lvglsharp-demo.service` disabled；随后执行与手柄点 06 等价的 `systemctl start lvglsharp-demo.service` 拉起应用，再检查 active、进程、字体、journal 和 `/dev/fb0`。
- 注意：如果目标板上的旧 rootfs 还是旧镜像（旧 `/usr/bin/mp13-dashboard` 没有 `06 LVGLSharp` 按钮、没有 `/usr/bin/v10-early-init`），单装 .deb 只能测试应用本身，不能复现“仪表盘 06 入口 + 背光/启动链路”；这种情况必须烧写 4.1 新构建的完整镜像。
- `capture.sh` 只会用本机 `python3` 标准库把板子 `/dev/fb0` 导出成 PNG，输出类似
  `captured 800x480 16bpp -> ./fb.png (300 colors)`；verify 后板子停在 LVGLSharp 界面，抓到的就是应用界面。
- 如果 deb 文件名版本不是 `1.0-r0.0`，用阶段 A 实际产出的文件名替换 `$DEB`。

### 最终验收清单

- [ ] `WS` 是新建干净工作区；没有复用别的 sstate/tmp/编译产物/layer 拷贝；
- [ ] `layers/meta-mp135/conf/machine/mp13xsip-v10-adc.conf` 存在；
- [ ] `build-container/conf/local.conf` 中 `MACHINE = "mp13xsip-v10-adc"`；
- [ ] `bitbake lvglsharp-demo` 成功，产出 `lvglsharp-demo_1.0-r0.*_armhf.deb`（约 26MB）；
- [ ] 若构建完整镜像：`bitbake shuhe-test-image-core` 成功且产物时间戳为本次构建；`UBOOT_EXTLINUX_KERNEL_ARGS` 对 V10 含 `init=/usr/bin/v10-early-init`；rootfs 含 `v10-demo-assets`/`lcd-fix`/`lvglsharp-demo`；
- [ ] 若板子可达（烧新完整镜像后）：`/proc/cmdline` 含 `init=/usr/bin/v10-early-init`；`/sys/class/backlight/panel-backlight/brightness` > 0；默认进入带 `06 LVGLSharp` 的仪表盘；点击 06 后应用 active、进程存在、`/dev/fb0` 非空（Starry Night Pilot 启动画面后在 AUTO PILOT 自动巡航）；移动鼠标切 MANUAL FLIGHT、左键长按加速、右键机炮、静置 3 秒自动恢复；`aplay` 占用 `hw:PWMDAC,0` 且 `pcm0p/sub0/status` 为 `RUNNING`；点“退出”回仪表盘；
- [ ] 若板子可达且为 ADC5 单端改造 V10：DTB `shuhe,channels=<5>`、`shuhe,scope-channel=<6>`；SDR 为短波版（UI `V10 SDR / SW 5-15 MHz`，`sdr-trace.log` 显示 adc ≈5.0 MS/s、audio ≈48000 fps、drops 0）；退出后恢复 PF12/ch6 与仪表盘；SCOPE 显示 PF12/ch6 实时波形（dmesg `30000 samples`）；
- [ ] 若只部署 .deb 到已有 rootfs：`dpkg -l lvglsharp-demo` 为 `ii`，默认 `is-enabled` = disabled，`verify.sh --reboot` 通过（通过 06 入口逻辑启动应用，进程存在，`/dev/fb0` 非空）；
- [ ] `capture.sh` 生成的 PNG 是 800×480 的 LVGLSharp 界面图（不是白屏/旧看板/黑屏）。

## 6. 排障速查

| 现象 | 处理 |
|---|---|
| `repo: command not found` | 按 §3.2 安装 `repo`（apt 或下载官方 repo 启动器），确保它在 `PATH` |
| `repo init` 报 `RemoteDisconnected` / 下载 `clone.bundle` 失败 | GitHub 不支持/会断开 clone.bundle；`repo init` 必须加 `--no-clone-bundle`（文档命令已加），并先 `export REPO_URL=https://github.com/GerritCodeReview/git-repo` 避免默认 gerrit 超时 |
| `repo init`/`repo sync` 网络失败 | 检查能否访问 `https://github.com`（`curl -fsSLI --max-time 10 https://github.com`）；配置代理/镜像或重试；不要用 `git clone oe-manifest` 代替（那不会拉取 Yocto 层） |
| 缺少 `gcc`/`chrpath`/`lz4`/`python3-jinja2` 等报错 | 重新执行 §3.2 的完整 apt 依赖安装 |
| `dotnet not found` / `.NET SDK` 下载失败 | 检查到 `https://dot.net` 的网络；或让用户提供已装 .NET 10 SDK 并设置 `DOTNET_ROOT=<SDK目录>`；然后重跑 `./bootstrap-dotnet.sh` |
| `locale` 报错 | `sudo locale-gen en_US.UTF-8`，`export LANG=en_US.UTF-8 LC_ALL=en_US.UTF-8` |
| 磁盘不足 / 构建中 OOM | 确认 `$WS` 所在分区 ≥60GB（完整镜像更多）；不要复用 sstate/tmp；清理无关大文件后重试 |
| clone 后 `layers/meta-st` 只有 `stm32mp13-disco-dk/-test/-disco/stm32mp1/stm32mp1-efi`，看不到 V10/GK | 正常；那是标准 ST 层。运行 `install-layer.sh` 后 `layers/meta-mp135/conf/machine/` 才会出现 `mp13xsip-v10*`、`gk-mp135-v01*` |
| `install-layer.sh` 报 `MACHINE != expected` | 你误用了旧工作区或 GK build 目录；回到新建的 `$WS`，不要覆盖旧目录 |
| 构建缺少下载包/网络超时 | 没有 downloads 缓存时 bitbake 会自动联网下载；若网络不稳可重试/配置代理，或有旧缓存时设置 `YOCTO_DL_DIR=<目录>` 后删除新建的 `$WS/build-container` 重新 `install-layer.sh`；不要复用 sstate |
| `dpkg -i` 报缺 `libc6/libgcc1/libstdc++6` | 板上的 dpkg 数据库不完整但运行库存在；`deploy.sh` 已用 `dpkg -i --force-depends`，服务 active 即正常 |
| 完整镜像启动报 `init=/usr/bin/gk-early-init` 找不到 / kernel panic | 用了旧模板的 `stm32mp-extlinux.bbappend`（全局追加 gk-early-init）或旧 `layers/meta-mp135`。执行 `FORCE_BOARD_LAYER=1 ./install-layer.sh` 刷新模板后重编镜像；V10 必须是 `init=/usr/bin/v10-early-init`，`gk-early-init` 只给 GK |
| V10 完整镜像黑屏但系统在运行（背光 0） | V10 DTS 故意 `default-brightness-level=0`，必须安装 `v10-demo-assets` 并让 kernel `init=/usr/bin/v10-early-init` 点亮背光（写 brightness=2）。检查 `/usr/bin/v10-early-init` 是否存在、`/proc/cmdline` init 是否正确、`v10-demo-assets` 是否在 IMAGE_INSTALL |
| 开机同时出现两个 mp13-dashboard / 与 lvglsharp 抢 fb0 | `mp13-dashboard.service` 不应 enabled（由 v10-early-init supervisor 启动唯一 dashboard）；`lvglsharp-demo.service` 默认 disabled，仅由仪表盘 06 或手动 `systemctl start` 拉起。检查 `/etc/systemd/system/basic.target.wants/` 和 `multi-user.target.wants/` |
| 仪表盘没有 `06 LVGLSharp` 按钮 / 点了没反应 | 板上还是旧 rootfs 的旧 `mp13-dashboard`；重新构建并烧写完整镜像（`meta-mp135` 模板已含 06 入口），并确认 `/usr/bin/v10-dashboard-stop`、`/usr/bin/v10-dashboard-resume` 来自 `v10-demo-assets` |
| 板上还是旧看板/登录提示 | 默认应回到仪表盘；点仪表盘右上角 `06 LVGLSharp`（或 `systemctl start lvglsharp-demo.service`）。确认 `/opt/lvglsharp-demo/lvglsharp-demo` 存在、`systemctl status lvglsharp-demo` 无错误、`journalctl -u lvglsharp-demo -n 50` |
| 板子不可达 | 板子只接在局域网/串口上；不要改网卡/路由；跳过部署并报告阶段 A 的 deb 路径 |
| 抓屏黑/花屏 | 确认 `/dev/fb0` 是 800×480 16bpp RGB565；查看 `dmesg | tail` 和服务日志；不要把 Weston/DRM-only 板当 fbdev |
| 屏幕上下颠倒/左右镜像（5" 小屏） | 默认 DTB 必须为 5" profile：`v10,ltdc-rotation = <0x01>`、`v10,panel-invert-y = <0>`。旧 DTB/7" profile 是 `0x21`/invert-y=1；运行 `lcd-sync 5` 后 `reboot`，并确认 `dmesg | grep "panel hardware rotation"` 显示 `0x1`；不要在模板外手改 DTB |
| 音乐/视频无声、ADC 模块加载报 `module has no symbols (stripped?)` | 模块必须由 `mp135-v10-demo.bb` 安装且 `INHIBIT_PACKAGE_STRIP=1`（模块在 `/root` 不在 `/lib/modules`，被 strip 会丢 `.symtab`）；重编完整镜像并用 `check-image.sh` 确认模块有 `.symtab` |
| 01 MUSIC/03 VIDEO 没声音或没画面 | 确认 `alsa-utils`、`v10-demo-assets`（生成的 `/root/demo_chime.wav`、`/root/video.rgb565`、`/root/video.wav`、脚本）在 rootfs；`mp13-video-play.sh` 调用 `/usr/bin/mp13-video`；运行 `check-image.sh` 看缺哪项 |
| 04 SCOPE/05 SDR 打不开或与烧录前不一致 | 确认 `mp135-v10-demo` 包在镜像里且有 `/root/mp135_pf12_wave_smp.ko`、`/root/adc/mp135_adc_stream_5ms.ko`、`/root/adc/adc_capture`；模块必须与本次内核同一次构建以匹配 vermagic。再核对 DTB：`shuhe,channels=<5>`、`shuhe,scope-channel=<6>`、PB1/PF12 ANALOG，rootfs `panel-5/7.dtb` 哈希 `1d93a8c7…`/`a820df60…`（`check-image.sh` 会自动检查）。`gk-sdr-radio` 必须是短波 5–15 MHz 版（字符串含 `V10 SDR / SW 5-15 MHz`、不含 `2000OK` 和 `SPECTRUM  0.1 - 1.7 MHz`），以 `-DNO_ADC_ENTER -fno-tree-vectorize` 构建；`snd-pwm-dac` 必须支持 16000/48000 Hz。若是旧工作区，先 `FORCE_BOARD_LAYER=1 ./install-layer.sh` 后重编镜像 |
| SDR 界面还是 0.1–1.7 MHz 中波 / 搜台像旧版 | 模板 `gk_sdr_radio.c` 被旧包覆盖了；重新 `FORCE_BOARD_LAYER=1 FORCE_LAYER=1 ./install-layer.sh` 后重编，新镜像应为 `V10 SDR / SW 5-15 MHz`（短波 5–15 MHz，5 kHz 栅格）；`check-image.sh` 会对旧中波 SDR 报 FAIL |
| SDR 音频无声/变调 | 检查 `/root/snd-pwm-dac.ko` 是否为支持 16000+48000 Hz 的源码构建（模板含 `SNDRV_PCM_RATE_16000 | 48000`）；`/root/adc/adc_capture` 是否为直接写 FIFO+信号处理版本；短波 SDR 音频为 48 kHz，trace 应显示 `audio ~48000 fps`。不要手工在板上替换旧模块 |
| 字体/素材侵权或缺少许可声明 | 确认 rootfs 含 `/opt/lvglsharp-demo/THIRD-PARTY-NOTICES.md` 与 `/opt/lvglsharp-demo/licenses/` 下 9 个许可文件（`check-image.sh` 会逐项检查）；Noto 字体必须保留 OFL 1.1 与版权声明；SixLabors 为传递依赖时必须保留 Split License + Apache-2.0；项目 GPL-2.0 源码/模块保留 `GPL-2.0.txt`；不要重新加入 `juebieshu.wav`/`duanfa.mp3`/第三方影视或 `2000OK` 品牌字样 |
| SCOPE 通道不对/不刷新 | 确认 bootfs DTB 的 `shuhe,scope-channel = <6>` 且 `adc1_in0_pins_a` 同时包含 PF12/PB1 ANALOG；`dmesg` 应显示 `mp135_pf12_wave ... ch6 diff=0x0`；若 bootfs DTB 还是标准板 `channels=<6>` 版本，执行 `lcd-sync 5` 或烧入新镜像后 `reboot` |
| CubeProgrammer 在 0x01/0x03 之间循环 | 确认 release 目录/TSV 来自本次新镜像，0x01 TF-A 与 0x03 FIP 是 `*-optee-programmer-usb.*`；OP-TEE 不能带 GK 的 `CFG_TEE_CORE_LOG_LEVEL=0 CFG_STM32MP_PROVISIONING=n`（会让 BL32 在编程模式也卡住）。刷新模板重编并用 `check-image.sh` 确认 FIP 保留默认 OP-TEE 配置 |
| 正常启动反复 `Reset reason (0x74)` / 停在 `BL2: Booting BL32` | V10 OP-TEE pager 被误编成 GK 的无日志/无 provisioning 版本；恢复默认配置（`optee-os-stm32mp_%.bbappend` 已按 `GK_MP135_FASTBOOT` 隔离），并把 FIP-A/B 都写入本次构建的新 FIP |
| 需要长期稳定演示版本 | 使用仓库的 `release` 分支（`default.xml` 固定各子仓库 SHA）并按 §4.1 全量构建/烧录验收；日常开发用 `develop` 分支，验收通过的提交打 `v10-demo-release-*` 标签 |

## 7. 让 AI 最后输出什么

请 AI 按以下格式汇报：

```text
复现结果：成功/部分成功/失败
构建机：<本机 Linux 主机/容器/或 SSH 别名>（操作系统/架构）
工作区 WS：<路径>
Manifest commit：git -C "$WS/.repo/manifests" rev-parse HEAD
目标机器：MACHINE=mp13xsip-v10-adc
板级层：$WS/layers/meta-mp135（来自 skill 模板）
构建产物：$WS/build-container/tmp-glibc/deploy/deb/.../lvglsharp-demo_1.0-r0.*_armhf.deb（大小、md5）
镜像集成：bitbake -e shuhe-test-image-core 中 IMAGE_INSTALL 是否含 lvglsharp-demo/v10-demo-assets/lcd-fix；完整镜像产物路径与时间戳；UBOOT_EXTLINUX_KERNEL_ARGS 的 init= 值
板子：<BOARD_HOST>，dpkg 版本；/proc/cmdline init；背光亮度；默认仪表盘/06 入口；退出回仪表盘结果；抓屏 PNG 路径与颜色数
异常与修复：<如有，贴关键日志；不要省略失败步骤>
```
