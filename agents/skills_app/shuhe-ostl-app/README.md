# shuhe-ostl-app — STM32MP1 上层应用开发手册

本目录是 `shuhe-ostl-deploy`（MP1 BSP/部署手册）的 **companion skill**：
只做上层 app，不改 kernel/uboot/dts；客户不需要知道交叉编译器。
适用于任意领域：电池/电机/传感器/数据采集/工业协议/网络/显示等；
电池只是模板里的一个示例。

## 文件清单

| 文件 | 内容 |
|------|------|
| `SKILL.md` | 主手册：环境识别、需求 intake、app layer、网络/显示模板、部署、排错 |
| `APP_MAP.md` | app 类型/镜像能力/依赖/验证矩阵 |
| `CUSTOMER_PROMPT.md` | 客户/同事入口提示词 |
| `README.md` | 本文件：使用方式、维护纪律 |
| `templates/README.md` | 模板选择/泛化/无匹配领域时生成新骨架 |
| `templates/layer.conf` | `meta-customer-app` 的 layer.conf |
| `templates/network-app/` | TCP server C + recipe + systemd service |
| `templates/battery-monitor/` | 电池/传感器 C + sysfs + recipe + systemd service |
| `templates/display-app/` | SDL2 全屏 C + Wayland wrapper + recipe + systemd service |

## 与现有 skill 的关系

- `shuhe-ostl-deploy`：部署、镜像、烧录、kernel/uboot/dts、引脚、显示驱动、网络驱动。
- `shuhe-ostl-app`（本目录）：只写 C/SDL2 等上层 app、生成 recipe、打包、部署、开机自启。
- `shuhe-ostl-lvglsharp`：**STM32MP13 的 .NET 10 + LVGLSharp 图形程序（直写 `/dev/fb0`）+ systemd 自启**；
  遇到 `.NET`/`LVGLSharp`/framebuffer GUI 需求直接走该 skill，不要套本目录的 C 模板。
- `shuhe-ostl-mp2`：STM32MP257F-DK/MP2；本 skill 面向 MP1。

客户需求里只要出现“改 dts/驱动/分辨率/网口 PHY/分区”，就转 `shuhe-ostl-deploy`。

## AI 使用方式

> **现有构建目录门禁**：不要默认改已有构建目录（V10=`build-container`、GK=`build-openstlinuxweston-stm32mp13-disco-test`）
> 的 `local.conf`/`bblayers.conf`；优先新建独立 app build，或先取得明确批准。
> 标准 `-test` 不是我们的板子。

1. 找到 `<ROOT>`/`<BUILD>`/`<DEPLOY>`，确认镜像能力（core / weston）和 `MACHINE`。
2. 问清 app 需求（网络协议/显示内容/自启/板子 IP）。
3. 复制 `templates/` 到 `<ROOT>/meta-customer-app/`，按需求改。
4. `bitbake-layers add-layer`，`IMAGE_INSTALL:append`，`bitbake <app>`/`bitbake <image>`。
5. 部署/重启/验证；告诉客户源码路径和重建命令。

## 安装注册（相对工作区根目录）

在 `<ROOT>` 下执行：

```bash
sh .repo/manifests/agents/setup.sh
```

该脚本会扫描 `.repo/manifests/agents/skills_*/*/` 并软链接到用户 agent skills 目录
（`~/.config/opencode/skills/`、`~/.claude/skills/`、`~/.openclaw/skills/`）；
无需复制任何 `skill-*` 目录。

## 维护纪律

- 主手册只改本目录（唯一真相源），路径相对工作区根目录 `<ROOT>`，不写死个人绝对路径。
- 模板改动必须在 Yocto 环境实际 build 过（至少 C 编译 + recipe parse）。
- 不把 app 模板塞进 BSP skill；BSP 与 app 分开，避免客户误改底层。

## 客户入口

`CUSTOMER_PROMPT.md`（同目录）；如需从 BSP 入口进入，统一入口为
`.repo/manifests/agents/skills_core/shuhe-ostl-deploy/CUSTOMER_PROMPT.md`。
