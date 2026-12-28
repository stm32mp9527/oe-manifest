---
name: shuhe-ostl-lvglsharp
description: |
  STM32MP1 OpenSTLinux（STM32MP13 系列）添加 .NET 10 图形程序 + 开机自动启动的 AI 工作手册：
  使用 LVGLSharp（https://gitee.com/IoTSharp/LVGLSharp）直写 /dev/fb0（FrameBuffer），
  以标准 Yocto layer / recipe / systemd service / image bbappend 方式集成；
  模板自带离线 NuGet 源、字体、补丁和部署脚本，克隆/同步本仓库后可直接复现。
  触发词：LVGLSharp、lvglsharp、.NET 图形程序、.NET 10、dotnet 图形界面、framebuffer GUI、
  /dev/fb0 应用、开机自启动、systemd 自启、Yocto 添加 app、meta-lvglsharp、stm32mp13 界面程序、
  STM32MP135F 显示 demo、AI 给板子加 .NET 程序。
---

# shuhe-ostl-lvglsharp — STM32MP13 + LVGLSharp .NET 图形程序 + 开机自启

> 本 skill 的所有模板都在本目录 `templates/` 内，**不依赖外部 layer 文档**。
> 适用对象：STM32MP13 板（GK_MP135 V01 opteemin、STM32MP135F V10 等有 `/dev/fb0` 的 OpenSTLinux 镜像）。

## 0. 目标与铁律

目标：用 **符合 Yocto 开发模式** 的方式，把一个 **.NET 10 + LVGLSharp** 的全屏图形程序装进板子并 **开机自动启动**：

1. 必须落成 **独立 layer `meta-lvglsharp`**（`conf/layer.conf` + recipe + systemd unit + image bbappend），
   不要在 rootfs 上手改文件冒充交付；部署可以用 `dpkg -i` 把 bitbake 产出的 `.deb` 装上板做验证。
2. 应用必须是 **自包含 .NET 10（linux-arm）** 发布产物，放进 `/opt/lvglsharp-demo`，
   由 `lvglsharp-demo.service` 启动（`WantedBy=multi-user.target`，`Restart=always`）。
3. 运行路径：`LVGLSHARP_LINUX_HOST=fb` 直写 `/dev/fb0`；不依赖 X11 / Wayland / Qt / SDL / 桌面环境。
4. 构建使用 **离线 NuGet 源**（`templates/meta-lvglsharp/.../files/nuget`），不要依赖临时在线下载；
   构建 host 需要 .NET 10 SDK（`scripts/bootstrap-dotnet.sh` 可自动安装到 `~/.dotnet`）。
5. 字体必须随应用打包（`assets/fonts/NotoSansSC-Regular.otf`），因为目标 rootfs 可能没有任何系统字体；
   **NuGet 版 LVGLSharp.Core 9.5.1 的托管字形绘制有 Y 原点 bug（会画成空白/小点）**，
   模板 `files/nuget/lvglsharp.core.9.5.1.nupkg` 已用 `files/patches/lvglsharp-core-font-origin.patch` 修复并重打包，
   不要用 nuget.org 原包覆盖它。
6. 不要为了本功能改 kernel / U-Boot / TF-A / OP-TEE / DTS / pinctrl / 分区；
   如果板子没有 `/dev/fb0`（例如只有 DRM/Weston），先停下来说明需要 framebuffer 或改用 Wayland/SDL 方案，不要强跑。
7. 必须上板验证：`systemctl is-active` + 进程 + `/dev/fb0` 非空 + **重启后仍自启**。

## 1. 环境与路径（先发现，不要硬编码）

- 工作区：`<ROOT>` = 含 `.repo/` 与 `layers/` 的目录，容器内通常是 `/home/ubuntu/work/shuhe`。
- 构建目录：`<BUILD>` = `<ROOT>/build-openstlinuxweston-stm32mp13-disco-test`（或含 `conf/local.conf` 的构建目录）。
- 容器：`ssh shuhe` → `docker exec -it ubuntu2404 bash -c 'su - ubuntu'`；所有构建在容器内 `ubuntu` 用户完成。
- 板子：默认 `BOARD_HOST=root@10.10.2.95`（GK MP135 opteemin，`/dev/fb0` 1280×720 RGB565，dropbear/root 登录）；
  可用 `BOARD_HOST=root@<ip>` 覆盖（V10 800×480 同样适配）。
- 脚本位置：本 skill 的 `templates/scripts/`，它们会自动推导 `YOCTO_ROOT`/`BUILD_DIR`，也支持显式 `export`。
- 构建 host 的 .NET 10 SDK：默认 `DOTNET_ROOT=$HOME/.dotnet`，由 `bootstrap-dotnet.sh` 安装；
  recipe 通过 `LVGLSHARP_DOTNET`（默认 `$DOTNET_ROOT/dotnet`）调用，不修改全局 `HOSTTOOLS`。

## 2. 一键流程（AI 直接执行）

```bash
cd <ROOT>/.repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts
./run-all.sh
# 或分步：
./bootstrap-dotnet.sh      # 安装/检查 .NET 10 SDK 到 ~/.dotnet
./install-layer.sh         # 复制 templates/meta-lvglsharp -> <ROOT>/layers/meta-lvglsharp 并加入 bblayers.conf
./build.sh                 # bitbake lvglsharp-demo（加深 image：./build.sh --image）
./deploy.sh                # 把 bitbake 产出的 .deb 流式传到板子并启用/启动 systemd service
./verify.sh --reboot       # 重启板子，验证开机自启 + 进程 + /dev/fb0 内容
```

前提补充：
- `bootstrap-dotnet.sh` 需要构建机可访问 `https://dot.net`（已有 `~/.dotnet/dotnet` 且版本 10 时会跳过）。
- `deploy.sh` 用 `scp` 不可用时走 `ssh 'cat > /root/lvglsharp-demo.deb'`（板子 dropbear 没有 sftp-server）；
  板子 `/tmp` 很小，必须放 `/root`。
- `verify.sh --reboot` 通过 `ssh` 等板子重新起来（约 3–15 s），无需手动串口。

## 3. 模板结构（改哪里）

```text
templates/
├── meta-lvglsharp/
│   ├── conf/layer.conf
│   ├── recipes-apps/lvglsharp-demo/
│   │   ├── lvglsharp-demo_1.0.bb
│   │   └── files/
│   │       ├── app/                  # C# 源码（改 UI 改这里）
│   │       │   ├── LvglSharpDemo.csproj
│   │       │   ├── Program.cs
│   │       │   ├── MainForm.cs       # 主界面 + 动态数据 + 按钮事件
│   │       │   └── assets/fonts/NotoSansSC-Regular.otf
│   │       ├── nuget/                # 离线 NuGet 源（含已修复字体的 LVGLSharp.Core 9.5.1）
│   │       ├── patches/lvglsharp-core-font-origin.patch
│   │       ├── publish-dotnet.sh     # 离线 restore + publish linux-arm 自包含（ReadyToRun）
│   │       └── lvglsharp-demo.service
│   └── recipes-core/images/          # shuhe-test-image-core.bbappend / shuhe-image-core.bbappend
└── scripts/                          # bootstrap/install/build/deploy/verify/run-all
```

### 关键 Yocto 配方点

- `lvglsharp-demo_1.0.bb`：
  - `SRC_URI = "file://app file://nuget file://publish-dotnet.sh file://lvglsharp-demo.service"`；
  - `inherit systemd`，`SYSTEMD_SERVICE:${PN} = "lvglsharp-demo.service"`，`SYSTEMD_AUTO_ENABLE = "enable"`；
  - `do_compile` 调 `publish-dotnet.sh`（dotnet 10 restore/publish `linux-arm`，ReadyToRun，自包含）；
  - `do_install` 安装到 `/opt/lvglsharp-demo` 和 `${systemd_system_unitdir}`；删除非 `linux-arm` 的 RID 库和
    `libcoreclrtraceptprovider.so`（避免 QA `file-rdeps` 要求 lttng-ust）；`chown root:root`；
  - `INHIBIT_PACKAGE_STRIP/DEBUG_SPLIT = "1"`（.NET DLL/R2R 不要被 OE objcopy 处理）；
  - 不加 `HOSTTOOLS += dotnet`（会触发全量任务签名变化/大重建），只用 `LVGLSHARP_DOTNET`。
- `shuhe-test-image-core.bbappend`：`IMAGE_INSTALL:append = " lvglsharp-demo"`（出镜像时自动带上）。
- 单独验证包：`bitbake lvglsharp-demo`；验证镜像：`bitbake shuhe-test-image-core`（增量，不重编 kernel/uboot）。

### 应用实现要点（LVGLSharp 9.5.1 实测坑）

- `LVGLSharp.Forms` 不自带 `Control.Font` → LVGL 字体映射；模板在 `Form.Load` / 循环首帧里用
  `LvglFontHelper.ApplyManagedFont(root, fontPath, size, 72f, null, out font, out _)` 为不同字号创建
  `SixLaborsFontManager` 并 `lv_obj_set_style_text_font` 到各 Label/Button（用反射取 `Control._lvglObjectHandle`，
  因子控件 `Handle` 属性为 0）；`_fontManagers` 必须保持引用防 GC。
- NuGet 原版 `LVGLSharp.Core 9.5.1` 的 `SixLaborsFontManager.GetGlyphBitmap` 用
  `Origin = (-bbox.Left, -bbox.Top)`，ImageSharp `VerticalAlignment.Top` 下实际把字形推到画布外 → 文字空白/小点；
  补丁改为用 `TextMeasurer.MeasureBounds` 计算 `Origin = (-inkBounds.X, -inkBounds.Y)`。补丁见
  `files/patches/lvglsharp-core-font-origin.patch`，离线 feed 中的 Core 包已替换为修复后的 DLL。
- 目标 rootfs 无字体且 NuGet Core 未内嵌字体 → 必须随 app 带 `NotoSansSC-Regular.otf` 并在运行时从
  `AppContext.BaseDirectory/assets/fonts/` 加载。
- 动态刷新必须在主循环 `OnMessageLoopIteration()` 更新，不要后台线程直推 LVGL；更新时间文字后
  `lv_obj_invalidate(root)`；FrameBufferView 自带 `lv_tick_set_cb(Environment.TickCount)`，时钟/温度/内存会每秒刷新。
- `Panel` 设 `EnableLvglInputEvents = false` 走被动属性应用，背景色才稳定；`BackColor` 色值在 16bpp 屏上会有 RGB565 量化。
- `TMPDIR=/var/tmp` 写进 service（板子 `/tmp` tmpfs 很小；字体提取/临时文件需要空间）。
- 屏幕尺寸由 `/sys/class/graphics/fb0/virtual_size` 读取，按 1280×720 基准等比缩放，兼容 800×480 V10。

## 4. 修改/扩展应用

用户要求改界面或数据时：
1. 编辑 `<ROOT>/layers/meta-lvglsharp/recipes-apps/lvglsharp-demo/files/app/MainForm.cs`（或 `Program.cs`）；
   保持 `assets/fonts/NotoSansSC-Regular.otf` 的 CopyToPublishDirectory；新增 NuGet 包要同时放进 `files/nuget/`。
2. 重新 `bitbake lvglsharp-demo`（`build.sh`）并 `deploy.sh`；如需回读镜像/给客户完整包，`build.sh --image`。
3. 如果改了 recipe 的 `SRC_URI`/版本，确保 `bitbake -c clean lvglsharp-demo` 后再构建。
4. 本地无板预览：可用 `LVGLSharp.Runtime.Headless` 的 `OffscreenView` 渲染 PNG（参考 `MainForm` 的布局），
   但最终必须上板验证真正 `/dev/fb0` + 重启自启。

## 5. 验收清单

- [ ] `bitbake lvglsharp-demo` 成功，产出 `.../deploy/deb/.../lvglsharp-demo_1.0-r0.1_armhf.deb`；
- [ ] `bitbake shuhe-test-image-core` 后 manifest 包含 `lvglsharp-demo`（可选但推荐验证镜像集成）；
- [ ] 板端 `systemctl is-enabled lvglsharp-demo.service` = enabled，`is-active` = active；
- [ ] `ps w | grep lvglsharp-demo` 有进程；`journalctl -u lvglsharp-demo` 无异常退出循环；
- [ ] `/dev/fb0` 有非零画面（`dd if=/dev/fb0 bs=4096 count=450 | md5sum` 非全零；有条件可读回 RGB565 转 PNG 目视）；
- [ ] 重启后无需人工操作直接出现 LVGLSharp 界面（`verify.sh --reboot` 通过）；
- [ ] 源码/层改动在 `<ROOT>/layers/meta-lvglsharp`，`bblayers.conf` 包含该层；交付记录写清 board/IP、deb 路径、验证输出。

## 6. 常见故障

| 现象 | 原因/处理 |
|---|---|
| `dotnet: not found` / `error MSB1009` | 构建机没有 .NET 10 SDK；跑 `bootstrap-dotnet.sh`，确认 `DOTNET_ROOT` 或 recipe 的 `LVGLSHARP_DOTNET` 指向 SDK 的 `dotnet` |
| `NU1101/找不到包` | 离线 feed 缺包；确认 `files/nuget/` 完整（含 Microsoft.NETCore.App.Runtime.linux-arm、Host.linux-arm、Crossgen2.linux-x64、Microsoft.AspNetCore.App.Runtime.linux-arm、LVGLSharp.*、SixLabors.*） |
| 包 QA 报 `file-rdeps liblttng-ust` | `do_install:append` 删掉 `libcoreclrtraceptprovider.so` |
| 包 QA 报 `host-user-contaminated` | `chown -R root:root`；recipe 已处理 |
| 包 QA 报 objcopy 不认识 ARM64/x64 `.so` | 发布包自带多 RID `runtimes/`；`do_install:append` 只留 `runtimes/linux-arm` |
| 屏幕全黑/退出 | 看 `journalctl -u lvglsharp-demo`；确认 `/dev/fb0` 存在且服务设了 `LVGLSHARP_LINUX_HOST=fb`；`TMPDIR=/var/tmp` 可写；V10 只有当 `/proc/fb` 有设备才用 fbdev，Weston-only 板需改 Wayland/SDL 方案 |
| 文字空白/小点 | 用了 nuget.org 原版 `LVGLSharp.Core`；改用模板离线 feed 的修复版，并确认 `assets/fonts/NotoSansSC-Regular.otf` 被发布到 `/opt/lvglsharp-demo/assets/fonts/` |
| 界面有文字但时钟/数据不刷新 | 检查 `OnMessageLoopIteration()` + `lv_obj_invalidate`；不要用后台线程直接更新 LVGL |
| `ssh`/部署传文件卡住/17KB 断流 | 板子 dropbear 无 sftp-server、`/tmp` 很小；用 `ssh 'cat > /root/...'`，不要 `scp` 到 `/tmp` |
| 部署后开机仍是登录提示 | 服务被 early-init agetty 覆盖：LVGLSharp 持续重绘即可盖住；确认 service 已 enable 且 `Conflicts=getty@tty1.service` 生效 |
| 板子完全离线 | 先检查 `BOARD_HOST` IP / 网线 / 电源；不要改板端网络参数后再切 MTU/offload（可能把 SSH 弄断），需要改时用串口兜底 |
