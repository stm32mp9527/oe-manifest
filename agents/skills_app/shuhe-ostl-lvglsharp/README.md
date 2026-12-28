# shuhe-ostl-lvglsharp

STM32MP13（OpenSTLinux scarthgap）添加 **.NET 10 + LVGLSharp 图形程序 + systemd 开机自启** 的 AI skill。

- 入口手册：[`SKILL.md`](SKILL.md)
- 模板：`templates/meta-lvglsharp/`（可直接复制的 Yocto layer，含 C# 源码、离线 NuGet、字体、systemd unit、image bbappend）
- 脚本：`templates/scripts/`（bootstrap-dotnet / install-layer / build / deploy / verify / run-all）

演示方式（克隆/同步仓库后）：

```bash
# 在 .repo/manifests/agents 里运行（或直接按 SKILL.md 让 AI 执行）
sh .repo/manifests/agents/setup.sh          # 注册 skills 到 ~/.config/opencode/skills
# 然后对 AI 说：
# “给 stm32mp13 板子添加一个 .NET 图形程序并开机自启动，用 LVGLSharp”
# AI 会读取本 skill，执行 templates/scripts/run-all.sh 并按需改 MainForm.cs。
```

默认板子：`BOARD_HOST=root@10.10.2.95`（GK MP135 opteemin，`/dev/fb0` 1280×720）；
可用环境变量 `BOARD_HOST`、`YOCTO_ROOT`、`BUILD_DIR`、`DOTNET_ROOT` 覆盖。

技术要点：
- .NET 10（10.0.405 SDK）发布 `linux-arm` 自包含 + ReadyToRun，安装到 `/opt/lvglsharp-demo`；
- 离线 NuGet 源修复了 LVGLSharp.Core 9.5.1 的字形 Y 原点 bug（补丁随层附带）；
- 随包携带 NotoSansSC 字体（NuGet 包未内嵌字体，板端无系统字体也能显示中文/英文）；
- `lvglsharp-demo.service`：`LVGLSHARP_LINUX_HOST=fb`、`TMPDIR=/var/tmp`、`Restart=always`、`WantedBy=multi-user.target`；
- 构建不修改全局 `HOSTTOOLS`，只用 `LVGLSHARP_DOTNET` 指向 host .NET SDK，不触发内核/U-Boot 重编。
