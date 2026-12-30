# Agent Skills — 全部技能集中目录

> 需要从干净 clone 完整复现 V10 LVGLSharp 演示时，直接把
> [`../REPRODUCE_V10_LVGLSHARP.md`](../REPRODUCE_V10_LVGLSHARP.md) 交给 AI 智能体执行。

本目录是 `oe-manifest` 仓库（日常开发 `develop`、稳定交付 `release`、`shuhe-dev` 保留兼容）的 **唯一技能中心**：
所有 skill 的手册、模板、脚本都以真实文件存放在 `agents/` 下，随 `repo init` / `repo sync`
分发，所有路径均相对于工作区根目录，不依赖任何个人目录。

| 分类 | Skill | 入口（相对仓库根目录） |
|---|---|---|
| Core OpenSTLinux / MP13 部署/板卡适配 | shuhe-ostl-deploy | `.repo/manifests/agents/skills_core/shuhe-ostl-deploy/` |
| GK MP135 fastboot/Logo/板测（实验室记录） | shuhe-gk-mp135-fastboot | `.repo/manifests/agents/skills_core/shuhe-gk-mp135-fastboot/` |
| 上层应用（任意领域） | shuhe-ostl-app | `.repo/manifests/agents/skills_app/shuhe-ostl-app/` |
| **LVGLSharp .NET 图形程序 + 仪表盘 06 入口** | **shuhe-ostl-lvglsharp** | `.repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/` |
| STM32MP2 | shuhe-ostl-mp2 | `.repo/manifests/agents/skills_mp2/shuhe-ostl-mp2/` |

结构约定：
- 每个 skill 目录包含 `SKILL.md`（AI 必读入口）与 `README.md`（人类说明）；
- 需要模板/示例的 skill 将 `templates/` 一并放在自己的目录内（如
  `skills_app/shuhe-ostl-lvglsharp/templates/meta-lvglsharp/`），随仓库分发，不依赖外部层文档；
- 新增 skill：在 `skills_core|skills_app|skills_mp2/` 下建目录并放 `SKILL.md`，
  再运行 `sh .repo/manifests/agents/setup.sh` 即自动注册。

首次/同步后安装（幂等）：

```sh
sh .repo/manifests/agents/setup.sh
```

`setup.sh` 会扫描 `agents/skills_*/*/`，并在 `~/.config/opencode/skills/`、
`~/.claude/skills/`、`~/.openclaw/skills/` 下为每个 skill 建立软链接
（已存在的非软链接目录自动备份到同级 `skill-backups/`）。
可用 `SKILL_TARGET_DIRS="<dir1> <dir2>"` 自定义注册目录。

## 板型配置在哪里？（重要，别找错）

干净 `repo sync` 后 `layers/meta-st` 里只有 5 个标准 ST machine：
`stm32mp13-disco-dk`、`stm32mp13-disco-test`、`stm32mp13-disco`、`stm32mp1`、`stm32mp1-efi`。
**它们都不是我们的 MP13xSIP V10 / GK_MP135 V01**（`-dk` / `-test` 是标准配置，保留但不再用于自研板）。
我们的机器在自建层 `meta-mp135` 里，随本仓库的 LVGLSharp skill 模板分发：

- `.repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/meta-mp135/conf/machine/`
  - V10：`mp13xsip-v10.conf` / `mp13xsip-v10-adc.conf`（实际构建用 `mp13xsip-v10-adc`）
  - GK：`gk-mp135-v01.conf` / `gk-mp135-v01-opteemin.conf`（实际构建用 `gk-mp135-v01-opteemin`）
- 在干净 clone 里运行一次 skill 安装脚本，即可把自建层落到 `layers/meta-mp135` 并生成 build 配置：

```bash
sh .repo/manifests/agents/setup.sh
cd .repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts
./bootstrap-dotnet.sh       # 全新电脑首次安装 .NET 10 SDK 到 $HOME/.dotnet（build.sh 也会自动检查）
./install-layer.sh          # 默认 V10：layers/meta-mp135 + layers/meta-lvglsharp + build-container
# GK（暂未上板验证）：BOARD_KIND=gk-mp135 ./install-layer.sh
./build.sh                  # bitbake lvglsharp-demo -> build-container/tmp-glibc/deploy/deb/.../*.deb
# 新电脑无需 downloads，自动联网下载；若复用旧缓存仅允许 downloads（YOCTO_DL_DIR=...），sstate/tmp 不能复用
```

全新电脑需要先安装 `repo` 和 Yocto 构建依赖（见 `../REPRODUCE_V10_LVGLSHARP.md` §3），
`.NET 10 SDK` 由 `bootstrap-dotnet.sh`/`build.sh` 自动处理；上板部署时必须显式设置 `BOARD_HOST=root@<板子IP>`。

之后 `layers/meta-mp135/conf/machine/` 里就能看到 `mp13xsip-v10-adc` / `gk-mp135-v01-opteemin`；
`build-container/conf/local.conf` 的 `MACHINE = "mp13xsip-v10-adc"`。
（`meta-mp135` 不在 `default.xml` 里，所以不做 `install-layer.sh` 直接看 `layers/` 会看不到我们的 machine，
只能看到标准 5 个；这是之前同事复现不出来的原因。）
