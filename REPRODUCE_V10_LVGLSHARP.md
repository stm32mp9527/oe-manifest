# 给 AI 智能体的任务：从零复现 STM32MP13 V10 的 LVGLSharp .NET 图形程序 + 开机自启

> **把这整份文件交给你的电脑上的 AI 智能体，让它直接执行到底。**
> 你不需要懂 Yocto；这份文件是给智能体的操作手册和验收单。智能体不要只给建议，要实际运行命令、检查结果、遇到失败按「排障」继续处理。
> 本文不假设你使用某台实验室服务器或某个用户名：所有路径用 `$WS`/`$HOME`/相对路径，板子地址用 `BOARD_HOST` 显式传入。

## 0. 一句话目标

从 GitHub 上的 `oe-manifest`（`shuhe-dev` 分支）**全新 repo init/sync** 一份工作区，不改动任何已有旧工作区；**不要求新电脑预先有 downloads 缓存**——没有时由 bitbake 自动联网下载到新 build 的 `downloads/`；如果已有下载缓存，只允许复用 `downloads`（不能复用别人的 sstate-cache / tmp-glibc / 编译产物 / layer 拷贝），用标准 Yocto 流程完成：

1. 安装自建板级层 `meta-mp135`（V10/GK machine 在这里，**不在**标准 `meta-st` 里）和 LVGLSharp 应用层 `meta-lvglsharp`；
2. 在 V10 的构建目录 `build-container` 里 `bitbake lvglsharp-demo`，生成 `/opt/lvglsharp-demo` 的 .deb；
3. 若本机能访问 V10 板（用 `BOARD_HOST=root@<V10-IP>` 指定），把 .deb 装到板上，启用 `lvglsharp-demo.service`，重启验证开机自启和 `/dev/fb0` 画面；
4. 输出可核对的证据（路径、`MACHINE`、deb、服务状态、抓屏 PNG）。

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

## 2. 硬性规则（必须遵守）

1. **干净工作区**：在当前 Linux 构建机上新建空目录（例如 `$HOME/work/lvgl-demo-YYYYmmdd-HHMMSS`，或任意空目录）；**不要动已有工作区/构建目录，也不要覆盖别人的 `layers/meta-mp135`**。
2. **downloads 规则（新电脑不需要预先准备 downloads）**：
   - 如果你从同事/实验室拿到已有的 `downloads` 目录，可以 `export YOCTO_DL_DIR=<已有 downloads 目录>`；**全新电脑没有这个目录就跳过**，bitbake 会自动联网下载到新 build 自己的 `$BUILD_DIR/downloads`；
   - **绝对不要设置 `SSTATE_DIR`/`SSTATE_MIRRORS` 指向旧构建，不要拷贝旧 `sstate-cache`、`tmp-glibc`、`build-*` 或已编译产物**。新 build 必须在自己的 `build-container/sstate-cache` 里从源码编译；
   - 不要从别人的工作区拷贝 `meta-mp135`/其它层，必须用本仓库 skill 模板自带的层（这样才是 clone 可复现）。
3. 不改 kernel / U-Boot / TF-A / OP-TEE / DTS / 分区，不刷机；只构建/安装用户态应用包并启用 systemd 服务。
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
  bsdmainutils curl wget ca-certificates openssh-client libicu-dev locales libacl1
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
# 若 repo init 默认从 gerrit.googlesource.com 拉 repo 工具失败，可改用 GitHub 镜像：
# export REPO_URL=https://github.com/GerritCodeReview/git-repo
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
repo init -u https://github.com/stm32mp9527/oe-manifest.git -b shuhe-dev -m default.xml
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
> 演示流程只需要构建应用包并部署到已有 base rootfs 的板子；若要从空盘生成完整系统镜像，可在同一环境执行 `./build.sh --image`（首次全量编译耗时很长，且需要更大磁盘）。

### 阶段 A 验收（必须看到这些结果）

```bash
cd "$WS"
DEB=$(ls -t "$WS"/build-container/tmp-glibc/deploy/deb/*/lvglsharp-demo_*.deb | grep -vE -- '-(dbg|dev)' | head -n 1)
echo "DEB=$DEB"
ls -lh "$DEB"
# 期望存在，大约 26MB
source layers/openembedded-core/oe-init-build-env build-container >/dev/null 2>&1
bitbake -e shuhe-test-image-core 2>/dev/null | grep -E '^(MACHINE|IMAGE_INSTALL)=' | head -n 3
# 期望 MACHINE="mp13xsip-v10-adc" 且 IMAGE_INSTALL 里包含 lvglsharp-demo
```

如果 `build.sh` 报 `dotnet not found`/`MSB1009`：确认 `./bootstrap-dotnet.sh` 成功，且 `$HOME/.dotnet/dotnet --list-sdks` 有 `10.x`（或已设置 `DOTNET_ROOT` 指向已有 .NET 10 SDK）。
把 `WS` 记下来，下一步会用到。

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

- `verify.sh --reboot` 会重启板子并等待回来，检查 service active/enabled、进程、字体、日志和 `/dev/fb0`。
- `capture.sh` 只会用本机 `python3` 标准库把板子 `/dev/fb0` 导出成 PNG，输出类似
  `captured 800x480 16bpp -> ./fb.png (300 colors)`。
- 如果 deb 文件名版本不是 `1.0-r0.0`，用阶段 A 实际产出的文件名替换 `$DEB`。

### 最终验收清单

- [ ] `WS` 是新建干净工作区；没有复用别的 sstate/tmp/编译产物/layer 拷贝；
- [ ] `layers/meta-mp135/conf/machine/mp13xsip-v10-adc.conf` 存在；
- [ ] `build-container/conf/local.conf` 中 `MACHINE = "mp13xsip-v10-adc"`；
- [ ] `bitbake lvglsharp-demo` 成功，产出 `lvglsharp-demo_1.0-r0.*_armhf.deb`（约 26MB）；
- [ ] 若板子可达：`dpkg -l lvglsharp-demo` 为 `ii`，`systemctl is-active` = active，`is-enabled` = enabled；
- [ ] `verify.sh --reboot` 通过（重启后自动启动，进程存在，`/dev/fb0` 非空）；
- [ ] `capture.sh` 生成的 PNG 是 800×480 的界面图（不是白屏/旧看板）。

## 6. 排障速查

| 现象 | 处理 |
|---|---|
| `repo: command not found` | 按 §3.2 安装 `repo`（apt 或下载官方 repo 启动器），确保它在 `PATH` |
| `repo init`/`repo sync` 网络失败 | 检查能否访问 `https://github.com`；配置代理/镜像或重试；不要用 `git clone oe-manifest` 代替（那不会拉取 Yocto 层） |
| 缺少 `gcc`/`chrpath`/`lz4`/`python3-jinja2` 等报错 | 重新执行 §3.2 的完整 apt 依赖安装 |
| `dotnet not found` / `.NET SDK` 下载失败 | 检查到 `https://dot.net` 的网络；或让用户提供已装 .NET 10 SDK 并设置 `DOTNET_ROOT=<SDK目录>`；然后重跑 `./bootstrap-dotnet.sh` |
| `locale` 报错 | `sudo locale-gen en_US.UTF-8`，`export LANG=en_US.UTF-8 LC_ALL=en_US.UTF-8` |
| 磁盘不足 / 构建中 OOM | 确认 `$WS` 所在分区 ≥60GB（完整镜像更多）；不要复用 sstate/tmp；清理无关大文件后重试 |
| clone 后 `layers/meta-st` 只有 `stm32mp13-disco-dk/-test/-disco/stm32mp1/stm32mp1-efi`，看不到 V10/GK | 正常；那是标准 ST 层。运行 `install-layer.sh` 后 `layers/meta-mp135/conf/machine/` 才会出现 `mp13xsip-v10*`、`gk-mp135-v01*` |
| `install-layer.sh` 报 `MACHINE != expected` | 你误用了旧工作区或 GK build 目录；回到新建的 `$WS`，不要覆盖旧目录 |
| 构建缺少下载包/网络超时 | 没有 downloads 缓存时 bitbake 会自动联网下载；若网络不稳可重试/配置代理，或有旧缓存时设置 `YOCTO_DL_DIR=<目录>` 后删除新建的 `$WS/build-container` 重新 `install-layer.sh`；不要复用 sstate |
| `dpkg -i` 报缺 `libc6/libgcc1/libstdc++6` | 板上的 dpkg 数据库不完整但运行库存在；`deploy.sh` 已用 `dpkg -i --force-depends`，服务 active 即正常 |
| 板上还是旧看板/登录提示 | V10 service 会自动 `ExecStartPre=-/usr/bin/v10-dashboard-stop`；确认 `/opt/lvglsharp-demo/lvglsharp-demo` 存在、`systemctl status lvglsharp-demo` 无错误、`journalctl -u lvglsharp-demo -n 50` |
| 板子不可达 | 板子只接在局域网/串口上；不要改网卡/路由；跳过部署并报告阶段 A 的 deb 路径 |
| 抓屏黑/花屏 | 确认 `/dev/fb0` 是 800×480 16bpp RGB565；查看 `dmesg | tail` 和服务日志；不要把 Weston/DRM-only 板当 fbdev |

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
镜像集成：bitbake -e shuhe-test-image-core 中 IMAGE_INSTALL 是否含 lvglsharp-demo
板子：<BOARD_HOST>，dpkg 版本，service active/enabled，重启自启结果，抓屏 PNG 路径与颜色数
异常与修复：<如有，贴关键日志；不要省略失败步骤>
```
