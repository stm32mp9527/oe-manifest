# 初始化 repo

> 本文命令均使用当前目录或 `<ROOT>` / `<BUILD>` 相对路径，不依赖某台电脑的绝对路径。
> 给 V10/GK 自研板添加 .NET 图形程序 + 仪表盘 06 入口（可选开机自启），优先直接使用
> `REPRODUCE_V10_LVGLSHARP.md` 和 `agents/skills_app/shuhe-ostl-lvglsharp/`。
> 标准 `meta-st` 的 5 个 machine 不是我们的 V10/GK；自研板 machine 在
> `meta-mp135`（由 LVGLSharp skill 模板提供，`install-layer.sh` 负责落地）。

```bash
# 创建一个存放项目的目录并进入
mkdir -p ~/shuhe-test && cd ~/shuhe-test

REPO_URL=${REPO_URL:-https://github.com/GerritCodeReview/git-repo} repo init --no-clone-bundle \
          -u https://github.com/stm32mp9527/oe-manifest.git \
          -b develop -m default.xml     # 稳定交付/复现固定版本用 -b release

repo sync
```

# 创建 build 目录

```bash
cd <ROOT>
source layers/meta-st/scripts/envsetup.sh
```

交互选择 `DISTRO=openstlinux-weston` 及目标 `MACHINE`。
V10/GK 推荐直接使用 `agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts/install-layer.sh`，
它会从 skill 模板安装 `layers/meta-mp135`、`layers/meta-lvglsharp` 并准备对应的 build 目录。

# 配置 local.conf

```bash
vi <BUILD>/conf/local.conf
```

示例（V10 用 `mp13xsip-v10-adc`；其他 machine 请按实际名称替换）：

```bitbake
MACHINE = "mp13xsip-v10-adc"
DISTRO = "openstlinux-weston"
ACCEPT_EULA_mp13xsip-v10-adc = "1"

# 下载缓存：相对 build 目录，或使用已有 downloads（通过 YOCTO_DL_DIR 指定）
DL_DIR = "${TOPDIR}/../downloads"

ERROR_QA:remove = "version-going-backwards"

STM32MP_SOURCE_SELECTION:pn-linux-stm32mp = "github"
STM32MP_SOURCE_SELECTION:pn-optee-os-stm32mp = "github"
STM32MP_SOURCE_SELECTION:pn-tf-a-stm32mp = "github"
STM32MP_SOURCE_SELECTION:pn-u-boot-stm32mp = "github"

IMAGE_INSTALL:append = " dropbear dpkg lrzsz kernel-modules fbset"
```

# 编译

```bash
cd <BUILD>
bitbake shuhe-test-image-core
```

产物位置：`<BUILD>/tmp-glibc/deploy/images/<MACHINE>/`。

# 常用命令

```bash
bitbake -s                                  # 列出所有可编译目标
bitbake linux-stm32mp                       # 只编译内核
bitbake -c cleanall linux-stm32mp           # 清理内核后重新 fetch
bitbake -e linux-stm32mp | grep ^SRCREV     # 查看实际使用的 SRCREV
```

# 复刻到新环境

在新机器上，只需：

```bash
mkdir project && cd project
repo init -u https://github.com/stm32mp9527/oe-manifest.git -b shuhe-dev
repo sync
sh .repo/manifests/agents/setup.sh
# V10/GK：按 skill 的 install-layer.sh 准备 meta-mp135 + meta-lvglsharp + build 目录
# 其他 machine：source layers/meta-st/scripts/envsetup.sh 后按上方说明配置 local.conf
bitbake shuhe-test-image-core
```

所有定制文件已推送至 GitHub，无需手工复制。

---

# Agent Skills（全部集中在 `agents/`）
> 从干净 clone 完整复现 V10 LVGLSharp 演示的 AI 操作单：`REPRODUCE_V10_LVGLSHARP.md`（可直接把该文件交给智能体）。

`repo sync` 后，所有 AI skills 位于 `.repo/manifests/agents/`：

```bash
sh .repo/manifests/agents/setup.sh   # 注册 agents/skills_*/* 到 ~/.config/opencode/skills/ 等
```

| Skill（相对 `.repo/manifests/agents/`） | 用途 |
|---|---|
| `skills_core/shuhe-ostl-deploy` | OpenSTLinux/MP13 部署、板卡适配 |
| `skills_core/shuhe-gk-mp135-fastboot` | GK MP135 fastboot/Logo/板测（实验室记录） |
| `skills_app/shuhe-ostl-app` | 上层 C 应用开发 |
| `skills_app/shuhe-ostl-lvglsharp` | **LVGLSharp .NET 10 图形程序 + 仪表盘 06 入口（含完整 layer/离线 NuGet/脚本）** |
| `skills_mp2/shuhe-ostl-mp2` | STM32MP2 |

## 示例：给 STM32MP13 添加 .NET 图形程序 + 仪表盘 06 入口（LVGLSharp）

```bash
cd .repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts
./bootstrap-dotnet.sh      # 构建机 .NET 10 SDK（已有则跳过；全新电脑需联网 dot.net 或预装 SDK）
./install-layer.sh         # 安装模板 layer 到 <ROOT>/layers 并加入 bblayers.conf
./build.sh                 # bitbake lvglsharp-demo（--image 可同时编 shuhe-test-image-core）
# 在能 ssh 板子的机器执行（BOARD_HOST 必填，换成实际 V10 IP）：
export BOARD_HOST=root@<V10-IP>
./deploy.sh                # 上传 .deb，保持默认仪表盘 06 入口（service disabled）
./verify.sh --reboot       # 重启后检查自启、进程、journal、fb0
./capture.sh ./fb0.png     # 读取 /dev/fb0 转 PNG 目视确认界面
```

全新电脑（缺 `repo`、Yocto 依赖、.NET 10 SDK）请先按 `REPRODUCE_V10_LVGLSHARP.md` §3 安装/检查依赖。
V10 当前板子为 **5 寸小屏**，模板默认 DTB 已是 5" 方向（`v10,ltdc-rotation=<0x01>`）；切 7" 大屏在板上执行 `lcd-sync 7 && reboot`，切回 5" 用 `lcd-sync 5 && reboot`。

当前实测板：MP13xSIP V10（`MACHINE=mp13xsip-v10-adc`，构建目录 `build-container`，
800×480 RGB565；脚本不预设板子 IP，部署/验证/抓屏前必须显式设置 `BOARD_HOST=root@<板子IP>`）。
GK MP135 是另一块板（`MACHINE=gk-mp135-v01-opteemin`，共用 `build-openstlinuxweston-stm32mp13-disco-test`，
未上板验证；用 `BOARD_KIND=gk-mp135` 切换，不要混用 `build-container`）。
自建板级层是 `layers/meta-mp135` 多板层；干净 `oe-manifest` clone 里没有它（只有标准 ST 5 个 machine），
但本 skill 的 `templates/meta-mp135/` 自带快照，`install-layer.sh` 会自动安装到 `layers/meta-mp135` 并创建
`build-container` 配置，因此从 git clone 后可直接复现 V10 构建。详细说明见该 skill 的 `SKILL.md`。
