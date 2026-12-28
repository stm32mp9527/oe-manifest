
# 初始化 repo

```bash  创建一个存放项目的目录，并进入目录
mkdir -p ~/shuhe-test  && cd shuhe-test

repo init -u https://github.com/stm32mp9527/oe-manifest.git \
          -b shuhe-dev \
          -m default.xml

repo sync
```

# 创建 build 目录

```bash
cd /develop/lwg/shuhe-test
source layers/meta-st/scripts/envsetup.sh
```

交互选择：
- DISTRO → openstlinux-weston
- MACHINE → stm32mp13-disco-test



# 配置 local.conf

```bash
vi build-openstlinuxweston-stm32mp13-disco-test/conf/local.conf
```

在文件末尾添加：

```bitbake
# =========================================================================
# MACHINE / DISTRO
# =========================================================================
MACHINE = "stm32mp13-disco-test"
DISTRO = "openstlinux-weston"

# =========================================================================
# 接受 ST EULA
# =========================================================================
ACCEPT_EULA_stm32mp13-disco-test = "1"

# =========================================================================
# 下载缓存目录 通过配置指定下载缓存目录
# =========================================================================
DL_DIR = "/home/lwg/work/shuhe-package/distribution/downloads"


# =========================================================================
# 跳过版本回退检查
# =========================================================================
ERROR_QA:remove = "version-going-backwards"

# =========================================================================
# 从 GitHub 拉取 BSP 源码
# =========================================================================
STM32MP_SOURCE_SELECTION:pn-linux-stm32mp = "github"
STM32MP_SOURCE_SELECTION:pn-optee-os-stm32mp = "github"
STM32MP_SOURCE_SELECTION:pn-tf-a-stm32mp = "github"
STM32MP_SOURCE_SELECTION:pn-u-boot-stm32mp = "github"

IMAGE_INSTALL:append = " dropbear dpkg lrzsz kernel-modules fbset"

TF_A_CONFIG[optee-emmc] = "\
    ${STM32MP_DT_FILES_EMMC},\
    ${TF_A_CONFIG_OPTS_optee} ${TF_A_CONFIG_OPTS_EXTDT} ${TF_A_CONFIG_OPTS_features} ${TF_A_CONFIG_OPTS_fwupdate} STM32MP_EMMC=1 STM32MP_EMMC_BOOT=1,\
    ${TF_A_CONFIG_BASENAME_BIN},\
    ${TF_A_CONFIG_MAKE_TARGET},\
    ${TF_A_CONFIG_DEPLOY_FTYPE} ${TF_A_CONFIG_DEPLOY_EXTRA},\
    ${EXTDT_SUFFIX_EMMC}"





```

# 编译

```bash
cd /develop/lwg/shuhe-test/build-openstlinuxweston-stm32mp13-disco-test
bitbake shuhe-test-image-core
```

产物位置：

```
build-openstlinuxweston-stm32mp13-disco-test/tmp-glibc/deploy/images/stm32mp13-disco-test/
```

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
source layers/meta-st/scripts/envsetup.sh   # 选 DISTRO + MACHINE
# 按上方说明修正 bblayers.conf 和 local.conf
bitbake shuhe-test-image-core
```

所有定制文件已推送至 GitHub，无需任何手工复制。



# Agent Skills（全部集中在 `agents/`）
> 从干净 clone 完整复现 V10 LVGLSharp 演示的 AI 操作单：`REPRODUCE_V10_LVGLSHARP.md`（可直接把该文件交给智能体）。


`repo sync` 后，所有 AI skills 位于 `.repo/manifests/agents/`（不再有根 `skill/`、`skill-app/`、`skill-mp2/`）：

```bash
sh .repo/manifests/agents/setup.sh   # 注册 agents/skills_*/* 到 ~/.config/opencode/skills/
```

| Skill | 用途 |
|---|---|
| `skills_core/shuhe-ostl-deploy` | OpenSTLinux/MP13 部署、构建、板卡适配 |
| `skills_core/shuhe-ostl-build` | 新工作区全量编译 |
| `skills_core/shuhe-gk-mp135-fastboot` | GK MP135 fastboot/Logo/板测 |
| `skills_app/shuhe-ostl-app` | 上层 C 应用开发 |
| `skills_app/shuhe-ostl-lvglsharp` | **LVGLSharp .NET 10 图形程序 + 开机自启（含完整 layer/离线 NuGet/脚本）** |
| `skills_mp2/shuhe-ostl-mp2` | STM32MP2 |

## 示例：给 STM32MP13 添加 .NET 图形程序 + 开机自启（LVGLSharp）

```bash
cd .repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts
./bootstrap-dotnet.sh      # 构建机 .NET 10 SDK（已有则跳过）
./install-layer.sh         # 安装 templates/meta-lvglsharp 到 <ROOT>/layers 并加入 bblayers.conf
./build.sh                 # bitbake lvglsharp-demo（--image 可同时编 shuhe-test-image-core）
./deploy.sh                # 上传 bitbake 产出的 .deb 到板子并 enable/restart systemd service
./verify.sh --reboot       # 重启后检查自启、进程、journal、fb0
./capture.sh /tmp/fb.png   # 读取 /dev/fb0 转 PNG 目视确认界面
```

当前实测板：MP13xSIP V10（`MACHINE=mp13xsip-v10-adc`，构建目录 `build-container`，
`BOARD_HOST=root@10.10.2.230`，800×480 RGB565，串口 `root@mp13xsip-v10`）。
GK MP135 是另一块板（`MACHINE=gk-mp135-v01-opteemin`，共用 `build-openstlinuxweston-stm32mp13-disco-test`，
未上板验证；用 `BOARD_KIND=gk-mp135` 切换，不要混用 `build-container`）。
自建板级层是 `layers/meta-mp135` 多板层；干净 `oe-manifest` clone 里没有它（只有标准 ST 5 个 machine），
但本 skill 的 `templates/meta-mp135/` 自带快照，`install-layer.sh` 会自动安装到 `layers/meta-mp135` 并创建
`build-container` 配置，因此从 git clone 后可直接复现 V10 构建（V10 machine `mp13xsip-v10-adc`；
GK machine `gk-mp135-v01-opteemin`，未上板验证）。详细坑点/原理见该 skill 的 `SKILL.md`。
