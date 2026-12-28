# shuhe-ostl-deploy — 完整手册(唯一真相源)

本目录是 shuhe OpenSTLinux(STM32MP135F 多板型 / meta-mp135)项目的 AI 工作手册**完整版**,
随 `oe-manifest` 仓库的 `repo sync` 分发，集中在 `.repo/manifests/agents/` 下。

> 新板优先走 `layers/meta-mp135`（干净 clone 里由
> `agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts/install-layer.sh`
> 从 skill 模板落地）；烧录前必须按 `MULTIBOARD_MAP.md` §4.2 验包
> （TSV 引用的文件必须存在且非空）。

## 文件清单

| 文件 | 内容 |
|------|------|
| `SKILL.md` | 手册正文:铁律 / 部署流程 / 本地改源码 / 板卡适配 / 新板 / SRCREV 指向表 / 排错 |
| `MULTIBOARD_MAP.md` | **meta-mp135 新板建层 / 微调 / 烧录包完整性** |
| `HARDWARE_MAP.md` | 硬件参数 → 修改点映射(板卡适配问答库) |
| `ROLLBACK.md` | 改动原状与回滚方式(铁律 #5) |
| `CUSTOMER_PROMPT.md` | 客户/同事入口提示词，按 app / BSP / MP1 / MP2 / LVGLSharp 自动分流 |

## 使用方式

- 安装注册：在工作区根目录执行 `sh .repo/manifests/agents/setup.sh`
  （软链接到 `~/.config/opencode/skills/`、`~/.claude/skills/`、`~/.openclaw/skills/`）。
- AI/人进入本项目：先读 `SKILL.md`，并遵守其第 0 节铁律。
- 文档路径一律相对工作区根目录 `<ROOT>`，不写死个人绝对路径。

## 维护纪律

- 手册内容改动**只改本目录**（唯一真相源），改完在 `ROLLBACK.md` 记录原状与回滚方式。
- 版本历史见 `oe-manifest` 的 git 提交。

## 相关 skill（相对 `.repo/manifests/agents/`）

- 上层应用（C/SDL2/Wayland）：`skills_app/shuhe-ostl-app/SKILL.md`
- .NET + LVGLSharp 图形程序 + `/dev/fb0` 开机自启：`skills_app/shuhe-ostl-lvglsharp/SKILL.md`
- STM32MP2 / 257F-DK：`skills_mp2/shuhe-ostl-mp2/SKILL.md`（不要混用 MP1 的引脚/节点）

## 板卡映射

- MP13xSIP V10：`MACHINE=mp13xsip-v10-adc`，正式构建目录 `build-container`（唯一上板验证板）。
- GK_MP135 V01：`MACHINE=gk-mp135-v01-opteemin`，构建目录 `build-openstlinuxweston-stm32mp13-disco-test`（机器配置保留，暂未上板验证）。
- 标准 `meta-st` 的 `stm32mp13-disco-dk/-test/-disco`、`stm32mp1`、`stm32mp1-efi` 保留给官方流程，不用于自研板。
