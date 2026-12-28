# shuhe-ostl-lvglsharp

STM32MP13（OpenSTLinux scarthgap）添加 **.NET 10 + LVGLSharp 图形程序 + systemd 开机自启** 的 AI skill。

- 入口手册：[`SKILL.md`](SKILL.md)
- 模板：`templates/meta-lvglsharp/`（可直接复制的 Yocto layer，含 C# 源码、离线 NuGet、字符子集字体、
  全量源字体、systemd unit、image bbappend、补丁）
- 脚本：`templates/scripts/`
  - `bootstrap-dotnet.sh` 安装/检查 .NET 10 SDK
  - `install-layer.sh` 复制 layer 到工作区并加入 `bblayers.conf`
  - `build.sh [--image]` `bitbake lvglsharp-demo`（可选同时构建 `shuhe-test-image-core`）
  - `deploy.sh [deb]` md5 校验上传 `.deb` 到板 `/root`，`dpkg -i --force-depends`，enable + restart
  - `verify.sh [--reboot]` 检查 service/进程/字体/日志/fb；`--reboot` 验证重启自启
  - `capture.sh [png]` 通过 ssh 读取 `/dev/fb0`（按真实 stride/RGB565）转 PNG
  - `subset-font.sh` 从 `fonts-src/NotoSansSC-Regular.otf` 按源码字符生成 46KB 子集字体
  - `run-all.sh` bootstrap → install → build → deploy → verify --reboot

当前实测板卡：**MP13xSIP V10**（800×480 RGB565，`/dev/fb0`=`stmdrmfb`，`stride=1664`，
root dropbear key 登录，串口 `/dev/ttyUSB0` 115200 `root@mp13xsip-v10`）。
脚本默认 `BOARD_HOST=root@10.10.2.230`；该 IP 已写入板端
`/etc/systemd/network/81-wired-end1.network`（保留原 `10.0.1.102/24`），重启后仍可直连。
换板请设置 `BOARD_HOST`、`YOCTO_ROOT`、`BUILD_DIR`、`DOTNET_ROOT`。

演示方式（克隆/同步仓库后）：

```bash
sh .repo/manifests/agents/setup.sh   # 把 agents/skills_*/* 注册到 ~/.config/opencode/skills
# 然后对 AI 说：“给 stm32mp13 板子添加一个 .NET 图形程序并开机自启动，用 LVGLSharp”
# AI 读 SKILL.md，按 templates/scripts/ 完成 layer -> bitbake -> deb -> 部署 -> 重启自启 -> 抓屏验证。
```

关键实测结论：
- **不要用 `LVGLSharp.Runtime.Linux.FrameBufferView`**：`liblvgl.so` 内置 64KB 堆，
  fbdev 驱动分配 60 行缓冲（800 宽 = 96KB）失败后 LV_ASSERT 死循环。模板 `FbDevView.cs`
  用 `NativeMemory` 缓冲 + `LV_DISPLAY_RENDER_MODE_PARTIAL` 直写 `/dev/fb0` 绕过。
- 板子只有 256MB RAM：8.1MB 全量字体会被 11 个字号各拷贝一份导致 OOM/thrash；必须用 46KB 子集字体。
- 离线 NuGet feed 中 `lvglsharp.core.9.5.1.nupkg` 已打字体 Y 原点补丁；不要覆盖为原版。
- V10 旧 `mp13-dashboard` 由 unit 的 `ExecStartPre=-/usr/bin/v10-dashboard-stop` 关闭。
- 离线 feed 中的 `lvglsharp.core.9.5.1.nupkg` 是在 **9.5.1 原源码 commit fd0a904（tag v9.5.1.0）**
  上打字体补丁后重编的（与 9.5.1 Interop ABI 一致）。用 master 源码重编 Core 曾导致运行 10–60s
  随机 `status=4/ILL`/`11/SEGV`（native 内存被写坏），已定位并修复；重编 Core 必须用 9.5.1 源码。
- `lvglsharp-demo.service` 设 `DOTNET_TieredCompilation=0`（ReadyToRun 应用，减少启动期后台 JIT 负担）。
- 实测：`bitbake lvglsharp-demo` 成功；板端 `dpkg -l` 为 `ii 1.0-r0.8`；重启后 service active/enabled，
  抓屏 800×480 正常（时钟/中英文/按钮），连续重启无崩溃，稳态 CPU 约 10–15%。
