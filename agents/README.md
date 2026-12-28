# Agent Skills — 全部技能集中目录

本目录是 `oe-manifest` 仓库（分支 `shuhe-dev`）的 **唯一技能中心**：
所有 skill 的手册、模板、脚本都以真实文件存放在 `agents/` 下，不再在仓库根目录保留
`skill/`、`skill-app/`、`skill-mp2/` 目录或软链接。`repo init` / `repo sync` 后直接可用。

| 分类 | Skill | 入口 |
|---|---|---|
| Core OpenSTLinux / MP13 部署/构建/板卡适配 | shuhe-ostl-deploy | `skills_core/shuhe-ostl-deploy/` |
| 全新工作区全量编译 (`-test`) | shuhe-ostl-build | `skills_core/shuhe-ostl-build/` |
| GK MP135 fastboot/Logo/板测 | shuhe-gk-mp135-fastboot | `skills_core/shuhe-gk-mp135-fastboot/` |
| 上层应用（任意领域） | shuhe-ostl-app | `skills_app/shuhe-ostl-app/` |
| **LVGLSharp .NET 图形程序 + 开机自启** | **shuhe-ostl-lvglsharp** | `skills_app/shuhe-ostl-lvglsharp/` |
| STM32MP2 | shuhe-ostl-mp2 | `skills_mp2/shuhe-ostl-mp2/` |

结构约定：
- 每个 skill 目录包含 `SKILL.md`（AI 必读入口）与 `README.md`（人类说明）；
- 需要模板/示例的 skill 将 `templates/` 一并放在自己的目录内（如
  `skills_app/shuhe-ostl-lvglsharp/templates/meta-lvglsharp/`），随仓库分发，不依赖外部层文档；
- 新增 skill：在 `skills_core|skills_app|skills_mp2/` 下建目录并放 `SKILL.md`，
  再运行 `sh .repo/manifests/agents/setup.sh` 即自动注册到 OpenCode 全局 skills。

首次/同步后安装（幂等）：

```sh
sh .repo/manifests/agents/setup.sh
```

`setup.sh` 会扫描 `agents/skills_*/*/` 并为每个 skill 在 `~/.config/opencode/skills/<name>`
建立软链接（旧的非软链接目录自动备份到 `~/.config/opencode/skill-backups/`）。
