# oe-manifest
This project is the repo manifest of OpenSTLinux release.
# STM32MPU-Ecosystem-v6.1.1 release TAG: openstlinux-6.6-yocto-scarthgap-mpu-v25.08.27

See the wiki user guide for more information: https://wiki.st.com/stm32mpu/wiki/STM32MPU_Distribution_Package

## Agent skills
> 给完全新手同事/AI 智能体的一键复现说明（可直接把这份 .md 交给智能体执行）：[`REPRODUCE_V10_LVGLSHARP.md`](REPRODUCE_V10_LVGLSHARP.md)


All AI skills are centralized under [`agents/`](agents/README.md) (install with
`sh .repo/manifests/agents/setup.sh`). See [`Howto_cn.md`](Howto_cn.md) for the
LVGLSharp .NET 10 graphics app + systemd autostart example on STM32MP13.

## 从 clone 复现 V10 LVGLSharp demo

```bash
REPO_URL=${REPO_URL:-https://github.com/GerritCodeReview/git-repo} repo init --no-clone-bundle -u https://github.com/stm32mp9527/oe-manifest.git -b release -m default.xml   # 日常开发用 -b develop；shuhe-dev 保留兼容
repo sync -j8
sh .repo/manifests/agents/setup.sh
cd .repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts
./bootstrap-dotnet.sh # 全新电脑首次安装 .NET 10 SDK 到 $HOME/.dotnet（build.sh 也会自动检查）
./install-layer.sh    # 自动从 skill 模板安装 layers/meta-mp135 + meta-lvglsharp，创建 build-container（默认 5" 小屏 profile）
./build.sh            # 新电脑无需 downloads：自动联网下载；若复用旧缓存只允许 downloads（export YOCTO_DL_DIR=...）
./build.sh --image    # 完整 V10 演示镜像；结束后自动生成自包含 release 烧录目录并跑 check-image.sh 离线验收
# 在能 ssh 到板子的机器上（BOARD_HOST 必填）：
# BOARD_HOST=root@<V10-IP> ./deploy.sh <deb路径> && BOARD_HOST=root@<V10-IP> ./verify.sh --reboot && BOARD_HOST=root@<V10-IP> ./capture.sh ./fb0.png
```

标准 `meta-st` 只有 `stm32mp13-disco-dk`/`stm32mp13-disco-test`/`stm32mp13-disco`/`stm32mp1`/`stm32mp1-efi`，
全新电脑（缺 `repo`/Yocto 依赖/.NET SDK）先看 `REPRODUCE_V10_LVGLSHARP.md` §3 的依赖安装与检查。
我们的板子（V10=`mp13xsip-v10-adc`，GK=`gk-mp135-v01-opteemin`）在 skill 模板的 `meta-mp135/` 里，
`install-layer.sh` 会把它安装到 `layers/meta-mp135`。详见 `agents/README.md` 与
`agents/skills_app/shuhe-ostl-lvglsharp/SKILL.md`。
