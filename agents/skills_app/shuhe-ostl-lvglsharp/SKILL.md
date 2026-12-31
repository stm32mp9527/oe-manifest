---
name: shuhe-ostl-lvglsharp
description: |
  STM32MP1 OpenSTLinux（STM32MP13 系列）添加 .NET 10 图形程序 + 仪表盘 06 入口（可选开机自启）的 AI 工作手册：
  使用 LVGLSharp（https://gitee.com/IoTSharp/LVGLSharp）直写 /dev/fb0（FrameBuffer），
  以标准 Yocto layer / recipe / systemd service / image bbappend 方式集成；
  模板自带离线 NuGet 源、字体子集、补丁、部署/抓屏脚本，克隆/同步本仓库后可直接复现。
  触发词：LVGLSharp、lvglsharp、.NET 图形程序、.NET 10、dotnet 图形界面、framebuffer GUI、
  /dev/fb0 应用、开机自启动、systemd 自启、Yocto 添加 app、meta-lvglsharp、stm32mp13 界面程序、
  STM32MP135F 显示 demo、AI 给板子加 .NET 程序。
---

# shuhe-ostl-lvglsharp — STM32MP13 + LVGLSharp .NET 图形程序 + 仪表盘 06 入口

> 所有模板都在本目录 `templates/` 内，**不依赖外部 layer 文档或 layer 里的副本**。
> 适用：STM32MP13 系列 OpenSTLinux 板（有 `/dev/fb0` 的 16bpp RGB565 framebuffer；
> 已实测 MP13xSIP V10 800×480；GK_MP135 V01 1280×720 按同一套比例/stride 逻辑适配，但尚未上板验证）。

## 0. 目标与铁律

目标：用 **符合 Yocto 开发模式** 的方式，把一个 **.NET 10 + LVGLSharp** 的全屏图形程序装进板子，并可从 V10 仪表盘的 **`06 LVGLSharp`** 入口启动（默认不开机自启；如项目明确要求，可手动 enable service 作为可选开机自启）：

1. 必须落成 **独立 layer `meta-lvglsharp`**（`conf/layer.conf` + recipe + systemd unit + image bbappend），
   不要在 rootfs 上手改文件冒充交付；部署可以用 `dpkg -i --force-depends` 把 bitbake 产出的 `.deb` 装上板做验证。
2. 应用是 **自包含 .NET 10（linux-arm，ReadyToRun）** 发布产物，安装到 `/opt/lvglsharp-demo`，
   由 `lvglsharp-demo.service` 启动（`Restart=on-failure`；默认 `SYSTEMD_AUTO_ENABLE=disable`，开机进仪表盘，右上角 `06 LVGLSharp` 按钮启动 service；应用内“退出 EXIT”调用 `v10-dashboard-resume` 回到仪表盘）。
3. 直接写 `/dev/fb0`（RGB565，按 `stride` 逐行拷贝），不依赖 X11 / Wayland / Qt / SDL / 桌面环境。
4. 构建使用 **离线 NuGet 源**（`templates/.../files/nuget/`），不依赖在线下载；
   构建 host 需要 .NET 10 SDK（`scripts/bootstrap-dotnet.sh` 可自动装到 `~/.dotnet`）。
5. **使用重建的 `liblvgl.so`（`LV_MEM_SIZE=512 KiB` + `LV_USE_TINY_TTF=1`）+ 标准 `FrameBufferView`**：
   上游 `LVGLSharp.Native 9.5.1` 的 `liblvgl.so` 以 `LV_MEM_SIZE = 64 KiB` 编译，而
   `LVGLSharp.Runtime.Linux.FrameBufferView` 走 `lv_linux_fbdev_set_file`，fbdev 驱动需要
   `lv_malloc` 60 行绘制缓冲（800×480 RGB565 = 96 KiB，1280×720 = 154 KiB），分配失败会触发
   `LV_ASSERT_HANDLER` 死循环。模板自带从 LVGLSharp `v9.5.1.0`（`fd0a904`）原源码重编的
   `files/lvgl-native/liblvgl.so`，配置改动为 `LV_MEM_SIZE` 64 KiB → 512 KiB 且 `LV_USE_TINY_TTF=1`，recipe 安装时覆盖
   NuGet 自带的 `liblvgl.so`；应用直接用 `Application.UseRuntime(_ => new FrameBufferView())`。
   UI 字体走 LVGL 内置 tiny_ttf（stb_truetype），service 设 `LVGLSHARP_DISABLE_CUSTOM_FONT=1` 跳过低效的 SixLabors 托管字体路径。
   升级 LVGLSharp 时需要按同版本源码重编并保留该改动（见 `files/lvgl-native/README.md`）。
6. 字体：模板的 `assets/fonts/NotoSansSC-Regular.otf` 是按 C# 源码用到的字符生成的 **~46KB 子集**，
   启动时用 `lv_tiny_ttf_create_data_ex()` 固定成 5 个字号桶（8/10/17/21/36px），首帧约 1–2s；
   全量字体留在 `files/fonts-src/NotoSansSC-Regular.otf`，改完中文文案后跑 `scripts/subset-font.sh` 重新生成。
7. **NuGet 版 `LVGLSharp.Core 9.5.1` 的托管字形绘制有 Y 原点 bug（文字空白/小点）**：
   离线 feed 里的 `lvglsharp.core.9.5.1.nupkg` 已在 **9.5.1 原始源码（tag v9.5.1.0 / commit
   `fd0a90469352fe789be5e3d5a9aedb027ee2599b`）** 上打 `files/patches/lvglsharp-core-font-origin.patch`
   并重编/重打包，不要用 nuget.org 原包覆盖。
   **重编 Core 时必须用该 9.5.1 源码及同版本 Interop**；用 master 源码重编的 Core 混进 9.5.1
   运行时会因 Interop 结构体/ABI 不一致导致运行期间歇 SIGILL/SEGV（在 libclrjit/libcoreclr 里，
   开机 10–60s 内随机崩溃）——这是踩过的坑，不要用 master 重编的 Core。
8. 不要为了本功能改 kernel / U-Boot / TF-A / OP-TEE / DTS / pinctrl / 分区；
   如果板子没有 `/dev/fb0`（只有 DRM/Weston，如 STM32MP135F-DK），先停下来说明需要 framebuffer 或 Wayland/SDL 方案，不要强跑。
9. MP13xSIP V10 完整镜像由模板 `meta-mp135` 提供：kernel `init=/usr/bin/v10-early-init`，`v10-demo-assets` 安装 early-init/dashboard supervisor/stop/resume 等，early-init 点亮背光（DTS 默认 0）并拉起唯一 `mp13-dashboard`；`mp13-dashboard.service` 和 `lvglsharp-demo.service` 默认都不 enabled。
   仪表盘右上角 `06 LVGLSharp` 调用 `systemctl --no-block start lvglsharp-demo.service`；service 的 `ExecStartPre=-/usr/bin/v10-dashboard-stop` 暂停 dashboard supervisor；应用退出时调用 `v10-dashboard-resume` 恢复仪表盘。
10. 必须上板验证：默认启动进入带 `06 LVGLSharp` 的仪表盘 + 背光正常 + 点击 06 后 `systemctl is-active`/进程/`/dev/fb0` 抓屏正常 + 退出回仪表盘；完整镜像需从空白 eMMC 烧录验证。
11. **鼠标/触摸输入与退出机制**：
    - `Program.cs` 读取 `/proc/bus/input/devices`，选择带 REL/ABS 能力的 pointer event 传给
      `FrameBufferView("/dev/fb0", pointer, 72f)`（V10 上 `event0` 是 gpio-keys，`event1` 才是
      Logitech USB mouse；可用 `LVGLSHARP_POINTER_DEVICE` 覆盖调试）。
    - `MainForm` 不再使用 LVGL sys layer 光标：游戏画布内绘制像素准星；`NativePointer.cs` 读取全部相对鼠标设备（真实 USB 鼠标 + 可选 uinput 测试鼠标）并合并注入 `lv_indev_set_read_cb()`（解决仅 X 卡最左列的问题）；绝对设备走原 evdev 路径。
    - 06 运行 **Starry Night Pilot** 3D 像素·星月夜飞机游戏：400×240 RGB565 渲染 ×2 放大到 800×480 LVGL canvas；自动巡航（静置 3 秒）/鼠标光标控机头/左键长按加速/右键机炮/夜间地形与村庄/无限程序化地图；`GameAudio.cs` 以 16 kHz 合成、3× 上采样 48 kHz 立体声经 `aplay -D hw:PWMDAC,0` 输出实时音频（引擎/风声/和弦/钟音/机炮/爆炸）。全部画面、音乐、音效由代码实时生成，无第三方素材；右上角“退出”调用 `/usr/bin/v10-dashboard-resume`（不存在时清屏回退）后正常退出，回到仪表盘。
12. **不要保留旧 .NET 8 demo**：模板已删除 `v10-dotnet-demo`/`dotnet-demo-play.sh` 及旧 dashboard
    的 `.NET DEMO` 按钮；`meta-lvglsharp` 的 image bbappend 在 rootfs 后处理里清理
    `/root/dotnet-demo*`，`deploy.sh` 也会在部署时清理旧 rootfs 中的同名残留。
13. **完整演示镜像依赖必须随 recipe 构建**：`mp135-v10-demo` 针对本次内核编译
    `/root/mp135_pf12_wave_smp.ko`、`/root/adc/mp135_adc_stream_5ms.ko`、`/root/snd-pwm-dac.ko`
    和 `/root/adc/adc_capture`；`v10-demo-assets` 安装全部菜单脚本，并由 `gen_demo_media.py`
    在构建时生成可合法分发的 `/root/demo_chime.wav`、`/root/video.wav`、`/root/video.rgb565`；
    `alsa-utils` 提供 `/usr/bin/aplay`。不要在 rootfs 里保留第三方 `juebieshu.wav`/`duanfa.mp3` 或大视频。
14. **启动固件回归（V10）**：V10 的 OP-TEE 必须保持默认配置（`CFG_TEE_CORE_LOG_LEVEL=2`）；
    GK 的 `CFG_TEE_CORE_LOG_LEVEL=0 CFG_STM32MP_PROVISIONING=n` 只能在 `GK_MP135_FASTBOOT=1`
    时生效。V10 误用 GK 配置会导致程序员模式（CubeProgrammer 0x01/0x03 循环）和正常启动
    （`Booting BL32` 后 `Reset reason (0x74)`）都反复复位；`check-image.sh` 会校验 FIP 的 OP-TEE 配置。
15. **V10 实板启动与 5" 小屏默认（2026-12-31 实板验证）**：U-Boot/FIP 的 HW_CONFIG 使用 ST `stm32mp135f-test` DTB（recipe 已处理；不要用 kernel 派生的 V10 `u-boot.dts` 编 FIP，否则 BL33 后 `0x74` 复位循环导致烧录 0x01/0x03 循环）；`mp135-v10-demo.bb` 必须 `INHIBIT_PACKAGE_STRIP=1` 保留 `/root/*.ko` 符号表；V10 当前小屏为 5"，`kernel.dts` 默认 `v10,ltdc-rotation=<0x01>`、`invert-y=0`，换 7" 用 `lcd-sync 7 && reboot`，切回 5" 用 `lcd-sync 5 && reboot`。
16. **发布流程**：`develop` 用于日常开发，`release` 分支的 `default.xml` 固定所有子仓库 SHA
    （另见 `release.xml`）；`build.sh --image` 会自动 `package-release.sh` 生成自包含烧录目录并运行
    `check-image.sh` 离线验收。实板空白 eMMC 烧录验收通过后再打独立 `v10-demo-release-*` 标签。

## 1. 环境与路径（先发现，不要硬编码）

- 工作区：`<ROOT>` = 含 `.repo/` 与 `layers/` 的目录。
- 构建机：任意 Linux 主机/容器（Ubuntu 22.04/24.04，建议 ≥60GB 可用磁盘；需要 `repo`、Yocto 依赖、`python3`、`.NET 10 SDK`）。**本机就是 Linux 构建机时直接在本机执行**；共享构建机/容器只是可选方式，按你自己的 SSH/容器方式进入，不要假设固定主机名、容器名或用户名。全新电脑的依赖安装见 `REPRODUCE_V10_LVGLSHARP.md` §3。
- **板子/自建层/构建目录映射（重要，先确认再动手）**：
  - 当前工作区的自建板级层是 **`<ROOT>/layers/meta-mp135` 一个多板层**（不是两块板各一个独立 layer 目录）：
    一板一个 `conf/machine/<machine>.conf` + `recipes-bsp/board-dts/<machine>/`。
  - `oe-manifest` 的 `default.xml` 只有标准 ST 层（其 machine 只有 `stm32mp13-disco-dk`、
    `stm32mp13-disco-test`、`stm32mp13-disco`、`stm32mp1`、`stm32mp1-efi`），**这 5 个都不是**
    MP13xSIP V10 / GK_MP135 V01；我们的机器是 `mp13xsip-v10`/`mp13xsip-v10-adc` 和
    `gk-mp135-v01`/`gk-mp135-v01-opteemin`。
  - 为了 clone 后可复现：本 skill 的 **`templates/meta-mp135/` 自带该自建层快照**（V10/GK 的
    machine conf、board-dts、板级 recipes），`templates/v10/`、`templates/gk/` 自带对应 build 的
    `local.conf`/`bblayers.conf` 模板；`install-layer.sh` 在缺失时会自动把 board layer 复制到
    `<ROOT>/layers/meta-mp135` 并创建/补齐 build 目录配置。已有工作区里已存在的
    `layers/meta-mp135` 保持不覆盖（除非 `FORCE_BOARD_LAYER=1`）。
  - `mp13xsip-v10`（MP13xSIP V10，800×480）：`MACHINE=mp13xsip-v10-adc`，
    权威构建目录 **`<ROOT>/build-container`**（另有一个 Dec18 临时实验目录 `build-mp135-eth-20261218`，不要当正式目录）。
  - `gk-mp135`（GK_MP135 V01，HDMI 1280×720）：`MACHINE=gk-mp135-v01-opteemin`，
    当前共用构建目录 **`<ROOT>/build-openstlinuxweston-stm32mp13-disco-test`**（为省硬盘曾与 V10 的
    `-test` 构建共用；`build-gk-mp135-v01` 只是早期不完整目录）。**不要用 `build-container` 做 GK**。
  - 脚本通过 `BOARD_KIND` 选默认构建目录：`mp13xsip-v10`（默认）→ `build-container`；
    `gk-mp135` → `build-openstlinuxweston-stm32mp13-disco-test`；并校验 `conf/local.conf` 的
    `MACHINE`（不匹配直接报错，避免再次混用）。也可显式 `BUILD_DIR=... EXPECTED_MACHINE=...`。
  - 干净 clone 上首次 `install-layer.sh` 会自动创建 `build-container`（`MACHINE=mp13xsip-v10-adc`）；
    **新电脑不需要预先有 downloads**：不设 `YOCTO_DL_DIR` 时 bitbake 自动联网下载到新 build 的
    `<build>/downloads`；若通过 `YOCTO_DL_DIR` 复用缓存，只允许复用 downloads。
    **不允许复用其他 build 的 `sstate-cache` / `tmp-glibc` / layer 拷贝**，新 build 必须自己在
    `<build>/sstate-cache` 里从源码编译（学习/复现要求；无 downloads 时首次需联网下载数 GB~数十 GB 源码）。
  - **本 skill 当前上板实测只做了 V10**；GK 尚未上板验证（GK 是 `gk-early-init`/HDMI/fastboot 流程，
    不是 V10 的 `v10-early-init`/`v10-dashboard-stop`；上 GK 前要单独处理/验证显示接管）。
- 板子：**脚本不预设固定板子 IP**，`deploy.sh`/`verify.sh`/`capture.sh` 前必须显式设置
  `BOARD_HOST=root@<板子IP>`（未设置会直接报错退出）。
  - 实验室 V10 示例：`BOARD_HOST=root@10.10.2.230`（root dropbear，800×480 16bpp，`/dev/fb0` = stmdrmfb，`stride=1664`）。
  - 该 V10 板原生地址是 `10.0.1.102/24`；实验室网 10.10.2.0/24 上曾在板端
    `/etc/systemd/network/81-wired-end1.network` 增加 `Address=10.10.2.230/24`。新电脑/新环境请按实际 IP 设置 `BOARD_HOST`，
    不要假设 `.95`（该 IP 可能已有别的机器）。
- 脚本：`templates/scripts/`，自动推导 `YOCTO_ROOT`/`BUILD_DIR`，也支持显式 `export`。
- 构建 host 的 .NET 10 SDK：默认 `DOTNET_ROOT=$HOME/.dotnet`，`bootstrap-dotnet.sh` 检查/安装（系统已有 10.x 时 `build.sh` 会自动复用）；
  `build.sh` 缺少 SDK 时会自动调用 `bootstrap-dotnet.sh`；recipe 通过 `DOTNET_ROOT`/`LVGLSHARP_DOTNET` 调用，**不修改全局 HOSTTOOLS**（避免触发内核/U-Boot 全量重建）。
- 构建脚本（bootstrap/install-layer/build）在 Linux 构建机执行；`deploy.sh`/`verify.sh`/`capture.sh` 在能 ssh 到板子的机器执行
  （可以是同一台构建机，也可以是本地 PC；复制到任何目录后传 `BOARD_HOST` 和 deb 路径即可）。

## 2. 一键流程（AI 直接执行）

克隆/同步后（在 `<ROOT>` 目录）：
```bash
repo init -u https://github.com/stm32mp9527/oe-manifest.git -b shuhe-dev -m default.xml
repo sync -j8
sh .repo/manifests/agents/setup.sh
cd .repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts
# 新电脑可完全不设置 YOCTO_DL_DIR（bitbake 自动下载到新 build 的 downloads）
# 若复用旧下载缓存，只允许复用 downloads；sstate-cache/编译产物必须新 build 自己生成
# export YOCTO_DL_DIR=<已有 downloads 目录>
```

```bash
cd <ROOT>/.repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts

# 构建机（容器）内（默认 BOARD_KIND=mp13xsip-v10 → build-container）：
./bootstrap-dotnet.sh      # 安装/检查 .NET 10 SDK 到 ~/.dotnet（build.sh 也会自动检查）
./install-layer.sh         # 复制 templates/meta-mp135 + meta-lvglsharp，生成/补齐 build 配置（build.sh 缺配置时也会自动执行）
./build.sh                 # bitbake lvglsharp-demo；无 downloads 时自动联网下载（加 --image 同时 bitbake shuhe-test-image-core）

# 能访问板子的机器（BOARD_HOST 必填；换成实际 V10 IP）：
export BOARD_HOST=root@<V10-IP>
./deploy.sh [deb路径]      # 选最新 .deb；md5 校验上传到 /root；dpkg -i --force-depends；保持 disabled 并回到仪表盘 06 入口
./verify.sh [--reboot]     # 检查 service/进程/字体/journal/fb；--reboot 自动重启并等板子回来验证自启
./capture.sh ./fb0.png    # 从板子 dd /dev/fb0（按真实 stride/16bpp RGB565）转 PNG 目视验证

# 将来 GK 板（未上板验证，需另行确认 gk-early-init/HDMI 接管）：
# BOARD_KIND=gk-mp135 BOARD_HOST=root@<gk-ip> ./install-layer.sh && ./build.sh
```

说明：
- `deploy.sh` 用 `ssh 'cat > /root/lvglsharp-demo.deb'`（dropbear 无 sftp-server；板 `/tmp` 小，放 `/root`），
  上传后两端比对 md5，最多重试 3 次。
- `verify.sh --reboot` 依赖重启后 `BOARD_HOST` 仍是同一 IP（若板端没有持久化该 IP，请用实际持久化 IP 或通过串口重新配置）；它会核对 `init=/usr/bin/v10-early-init`、背光亮度、默认仪表盘/服务 disabled 状态，然后按 06 入口等价方式启动 service 验证应用。
- 应用首帧约 1–2s（tiny_ttf 5 个字号，splash 约 700ms），稳态 CPU 约 10–20%。
- 如果改了源码/字体后重新出包：先在本地/容器 `subset-font.sh`（如改了中文文案），再 `build.sh`、
  `deploy.sh`、`verify.sh --reboot`、`capture.sh`。

## 3. 模板结构（改哪里）

```text
templates/
├── meta-lvglsharp/
│   ├── conf/layer.conf
│   ├── recipes-apps/lvglsharp-demo/
│   │   ├── lvglsharp-demo_1.0.bb
│   │   └── files/
│   │       ├── app/                      # C# 源码（改 UI 改这里）
│   │       │   ├── LvglSharpDemo.csproj
│   │       │   ├── Program.cs            # Initialize + UseRuntime(_ => new FrameBufferView())
│   │       │   ├── MainForm.cs           # 主界面 + 动态数据 + 按钮事件
│   │       │   └── assets/fonts/NotoSansSC-Regular.otf   # ~46KB 字符子集
│   │       ├── fonts-src/NotoSansSC-Regular.otf          # 8.1MB 全量源字体（重新生成子集用）
│   │       ├── lvgl-native/              # 重建的 liblvgl.so（LV_MEM_SIZE=512KB，linux-arm）+ 说明/补丁
│   │       ├── nuget/                    # 离线 NuGet 源（含修复版 LVGLSharp.Core 9.5.1）
│   │       ├── patches/lvglsharp-core-font-origin.patch
│   │       ├── publish-dotnet.sh         # 离线 restore + publish linux-arm 自包含（ReadyToRun）
│   │       └── lvglsharp-demo.service    # systemd unit（含 ExecStartPre v10-dashboard-stop）
│   └── recipes-core/images/              # shuhe-test-image-core.bbappend / shuhe-image-core.bbappend
└── scripts/                              # bootstrap/install/build/deploy/verify/capture/subset-font/run-all
```

### 关键 Yocto 配方点

- `lvglsharp-demo_1.0.bb`：
  - `SRC_URI = "file://app file://nuget file://lvgl-native file://publish-dotnet.sh file://lvglsharp-demo.service"`；
  - `inherit systemd`，`SYSTEMD_SERVICE:${PN} = "lvglsharp-demo.service"`，`SYSTEMD_AUTO_ENABLE:${PN} = "disable"`（默认不开机自启，由仪表盘 `06 LVGLSharp` 按需启动）；
  - `do_compile` 调 `publish-dotnet.sh`（dotnet 10 restore/publish `linux-arm`，ReadyToRun，自包含）；
  - `do_install` 安装到 `/opt/lvglsharp-demo` 和 `${systemd_system_unitdir}`，并用 `files/lvgl-native/liblvgl.so`
    覆盖 NuGet 自带的 64 KiB 堆版本；删除非 `linux-arm` 的 RID 库和 `libcoreclrtraceptprovider.so`
    （避免 QA `file-rdeps` 要求 lttng-ust）；`chown root:root`；
  - `INHIBIT_PACKAGE_STRIP/DEBUG_SPLIT = "1"`（.NET DLL/R2R 不要被 OE objcopy 处理）；
  - 不加 `HOSTTOOLS += dotnet`，只用 `LVGLSHARP_DOTNET`。
- `shuhe-test-image-core.bbappend`：`IMAGE_INSTALL:append = " lvglsharp-demo"`（出镜像自动带上）。
- 单独验证包：`bitbake lvglsharp-demo`；验证镜像：`bitbake shuhe-test-image-core`。
- 本板测试过的 `.deb` 依赖是 OpenSTLinux 自带库，rootfs 的 dpkg 状态库可能不完整，
  `deploy.sh` 用 `dpkg -i --force-depends` 使 `dpkg -l` 进入 `ii` 配置状态；真实 Yocto 镜像无需 dpkg 安装。

### 应用实现要点（实测坑）

- **使用标准 `LVGLSharp.Runtime.Linux.FrameBufferView`**（`Program.cs` 里
  `Application.UseRuntime(_ => new FrameBufferView())`）：
  - fbdev 显示（`lv_linux_fbdev_create/set_file`）、触摸 evdev、tick 回调都由 LVGLSharp 标准 Runtime 处理；
  - 关键是 recipe 必须把重建的 `liblvgl.so`（`LV_MEM_SIZE=512 KiB`）安装到 `/opt/lvglsharp-demo/liblvgl.so`，
    覆盖 NuGet 原包里的 64 KiB 堆版本；否则 `FrameBufferView` 在 800×480/1280×720 会分配失败死循环；
  - `liblvgl.so` 是从 LVGLSharp v9.5.1.0 原源码仅改 `LV_MEM_SIZE` 重编，导出符号与原包一致（见 `files/lvgl-native/README.md`）；
  - service 设 `DOTNET_TieredCompilation=0`（app 已是 ReadyToRun，禁用后台 tiered 重编译可减少
    启动期 JIT 负担；这是性能调优，不是崩溃修复）；
  - 主界面根屏幕背景由 `MainForm`/Form 的 BackColor 设置，避免主题默认白色。
- **字号/坐标缩放**：MainForm 用 1280×720 设计坐标；`P()` 对 x/y 乘 `_scale` 加居中偏移，
  `S()` 对宽高乘 `_scale`，`TrackFont()` 对字号也乘 `_scale`（否则 800×480 上文字溢出/被裁切）。
- **按需局部刷新**：`OnMessageLoopIteration()` 中每秒只更新时钟（`SetLabelText` 仅在文本变化时
  `lv_obj_invalidate`），日期比较后再刷，uptime/温度/内存每 5 秒刷一次，不做 LIVE 点闪烁；
  每次刷新只重绘小区域，单核 CPU 约 10–20%。不要每秒 `lv_obj_invalidate(root)` 全屏重绘（会把 CPU 打满）。
- **字体**：`LvglFontHelper.ApplyManagedFont(root, fontPath, pt, 72f, null, out font, out _)` 为不同字号建
  `SixLaborsFontManager` 并 `lv_obj_set_style_text_font` 到 Label/Button（反射取 `Control._lvglObjectHandle`），
  `_fontManagers` 必须持有防 GC；字体从 `AppContext.BaseDirectory/assets/fonts/NotoSansSC-Regular.otf` 加载。
- `Panel` 设 `EnableLvglInputEvents = false` 走被动属性应用；`BackColor` 在 16bpp 屏会有 RGB565 量化。
- `TMPDIR=/var/tmp` 写进 service（板 `/tmp` 可能是小 tmpfs）；V10 上 `/var/volatile/tmp` 约 92MB。
- 屏幕尺寸/stride 从 sysfs 读取：`/sys/class/graphics/fb0/virtual_size`、`stride`、`bits_per_pixel`；
  只支持 16bpp RGB565（V10 800×480 stride=1664；GK 1280×720 按同一逻辑适配，未上板验证）。

## 4. 修改/扩展应用

1. 编辑 `templates/meta-lvglsharp/recipes-apps/lvglsharp-demo/files/app/MainForm.cs`（或 `Program.cs`）。
2. 如果新增了中文/非 ASCII 文案：在 `templates/scripts/` 跑 `./subset-font.sh` 重新生成字符子集
   （需要 `pyftsubset`，即 python3-fonttools）；确认 `assets/fonts/NotoSansSC-Regular.otf` 变小且包含新字符。
   新增 NuGet 包要同时放进 `files/nuget/`。
3. 重新 `install-layer.sh`（`FORCE_LAYER=1` 可强制刷新）→ `build.sh` → `deploy.sh` → `verify.sh --reboot` →
   `capture.sh`。改了 recipe 的 `SRC_URI`/版本后先 `bitbake -c clean lvglsharp-demo`。
4. 无板预览可用 `LVGLSharp.Runtime.Headless` 的 `OffscreenView` 渲染 PNG，但最终必须上板验证 fb0 + 仪表盘 06 入口/退出回仪表盘；完整镜像还需空白 eMMC 烧录验证。

## 5. 验收清单（已实测项）

离线/构建机验收（`./build.sh --image` 自动执行 `package-release.sh` + `check-image.sh`）：
- [ ] `bitbake lvglsharp-demo` 成功，产出 `.../deploy/deb/.../lvglsharp-demo_1.0-r0.*_armhf.deb`；
- [ ] `bitbake shuhe-test-image-core` 成功，rootfs 含 `v10-demo-assets`/`lcd-fix`/`mp135-v10-demo`/`lvglsharp-demo`/`alsa-utils`；
- [ ] 演示依赖齐全：`/root` 下全部音乐/视频脚本、`demo_chime.wav`、`video.rgb565`、`video.wav`、三个 `.ko`、`/root/adc/adc_capture`、`/usr/bin/aplay`；无旧 `juebieshu.wav`/`dotnet-demo*`；
- [ ] 模块 vermagic 与本次内核一致；`basic.target.wants` 有 `mp135-pf12-adc.service`、无 `mp13-dashboard.service`；`lvglsharp-demo.service` 不在默认 wants；`time-sync.timer` enabled；
- [ ] bootfs `extlinux.conf` 含 `init=/usr/bin/v10-early-init`；FIP 含默认 OP-TEE 配置（非 GK 无日志版）；
- [ ] 自包含 release 目录生成，`FlashLayout_emmc_v10-lvglsharp-release.tsv` 的 0x01/0x03/0x04/0x05/0x06/0x07/0x08/0x09/0x10..0x13 引用文件全部存在非空；`SHA256SUMS` 已生成。

上板验收（有板时必做，结果必须如实记录）：
- [ ] 用 release 目录 TSV 烧**空白 eMMC** 一次完成，0x01/0x03 不循环；
- [ ] 断电冷启动/复位多次，串口无 `Reset reason (0x74)` 循环，正常进入系统；
- [ ] `/proc/cmdline` 含 `init=/usr/bin/v10-early-init`；背光 > 0；仅一个 dashboard；`systemctl is-enabled lvglsharp-demo.service` = disabled；
- [ ] 逐项点击 01 MUSIC、02 TERMINAL、03 VIDEO、04 SCOPE、05 SDR、06 LVGLSharp，确认均可进入并返回仪表盘；06 界面 `SEND EVENT`/退出正常，抓屏 800×480 正确；GK 需另行上板验证 1280×720；
- [ ] 层改动在 `<ROOT>/layers/meta-lvglsharp` 与 `meta-mp135`，记录写清 board/IP、release 路径、SHA256、日志与验证输出。

## 6. 常见故障

| 现象 | 原因/处理 |
|---|---|
| 全新电脑缺 `repo`/Yocto 依赖（`gcc`/`chrpath`/`python3-jinja2` 等） | 按 `REPRODUCE_V10_LVGLSHARP.md` §3.2 安装 Ubuntu 依赖并生成 `en_US.UTF-8` locale；不要假设共享构建机存在 |
| `dotnet: not found` / `.NET SDK` 下载失败 | `build.sh` 会自动调用 `bootstrap-dotnet.sh`；若无法访问 `dot.net`，设置 `DOTNET_ROOT` 指向预装 .NET 10 SDK |
| `BOARD_HOST is not set` | 部署/验证/抓屏必须显式设置 `export BOARD_HOST=root@<板子IP>`（脚本不再默认连接任何 IP） |
| 鼠标移动/点击无反应 | 看 journal 的 `pointer=/dev/input/eventN`：V10 应选 `event1`（USB mouse），不要选 `event0`（gpio-keys）；确认 `native pointer reader started` / `pointer cursor created` 日志和 `LVGLSHARP_POINTER_DEVICE` 覆盖 |
| 完整镜像 `init=/usr/bin/gk-early-init` 找不到 / 背光全黑 / 双 dashboard | 用最新模板刷新 `layers/meta-mp135` 重编完整镜像：V10 必须 `init=/usr/bin/v10-early-init`（`v10-demo-assets`），GK 才用 `gk-early-init`；默认只由 early-init supervisor 启动一个 dashboard，`mp13-dashboard.service`/`lvglsharp-demo.service` 都不 enabled |
| 01 MUSIC/03 VIDEO 无声/无画面、04/05 缺模块或 `adc_capture` | 完整镜像必须重新 `install-layer.sh` 后 `./build.sh --image`，确认 rootfs 有 `v10-demo-assets`/`mp135-v10-demo`/`alsa-utils`；`check-image.sh` 会逐项校验脚本、生成媒体、模块 vermagic 与 dashboard 引用 |
| CubeProgrammer 烧录在 0x01/0x03 循环，或正常启动 `Booting BL32` 后 `Reset reason (0x74)` | V10 OP-TEE 误用了 GK 的 `CFG_TEE_CORE_LOG_LEVEL=0 CFG_STM32MP_PROVISIONING=n`；刷新模板（已按 `GK_MP135_FASTBOOT` 隔离）后重建 `optee-os-stm32mp`/`fip-stm32mp`/镜像，确认 FIP 含 `OP-TEE version` 字符串；使用 `build.sh --image` 新生成的 release TSV（0x01/0x03 也用本次构建的 programmer TF-A/FIP） |
| 需要稳定交付版本 | 用 `release` 分支（`default.xml` 固定各子仓库 SHA，或 `-m release.xml`）按 `REPRODUCE_V10_LVGLSHARP.md` 构建并完成实板验收 |
| 点退出直接黑屏 / 不能回仪表盘 | 需要新模板的 `onExitClicked`（调用 `v10-dashboard-resume`）和 `v10-demo-assets` 的 `/usr/bin/v10-dashboard-resume`；旧镜像/旧 deb 会清屏后退出 |
| 进程 100% CPU、fb0 一直不刷新、停在 `lv_linux_fbdev_set_file` | 装了 NuGet 原版 64 KiB 堆的 `liblvgl.so`，装不下 fbdev 60 行缓冲（96/154 KiB）导致 `LV_ASSERT_HANDLER` 死循环；确认 `/opt/lvglsharp-demo/liblvgl.so` 是模板重建的 512 KiB 版本（recipe `do_install` 覆盖） |
| 启动后内存 100+MB、eMMC 狂读、几秒/几十秒卡死 | 每个字号加载 8.1MB 全量 CJK 字体导致 OOM/页缓存 thrash；改用 `subset-font.sh` 生成的 46KB 子集；`fonts-src` 只在重新生成子集时用 |
| 800×480 界面元素错位/文字被裁 | 坐标/字号没按 `_scale` 缩放；MainForm 需用 `P/S/TrackFont` 统一缩放，根屏幕/Form 背景在 MainForm 设深色 |
| 开机仍显示 MP13 V10 旧看板（60.9C/数核智能等） | V10 `v10-early-init` 拉起旧 `mp13-dashboard`；service 的 `ExecStartPre=-/usr/bin/v10-dashboard-stop` 已处理，确认 `/dev/v10-dashboard.stop` 存在且无 `mp13-dashboard` 进程 |
| dpkg 报缺 `libc6/libgcc1/libstdc++6` 依赖 | 板子 dpkg 状态库不完整但运行库存在；用 `dpkg -i --force-depends`（deploy.sh 已做），`dpkg -l` 显示 `ii` |
| `dotnet: not found` / `MSB1009` | 构建机无 .NET 10 SDK；跑 `bootstrap-dotnet.sh`，确认 `DOTNET_ROOT` / recipe 的 `LVGLSHARP_DOTNET` |
| `NU1101/找不到包` | 离线 feed 缺包；确认 `files/nuget/` 含 .NET 10 linux-arm runtime/host/crossgen2、Aspnetcore linux-arm、LVGLSharp.*、SixLabors.* |
| 包 QA 报 `file-rdeps liblttng-ust` | `do_install:append` 删掉 `libcoreclrtraceptprovider.so` |
| 包 QA 报 `host-user-contaminated` / objcopy 不认识 ARM64/x64 `.so` | recipe 已 `chown -R root:root`、只保留 `runtimes/linux-arm`、`INHIBIT_PACKAGE_STRIP/DEBUG_SPLIT=1` |
| 屏幕全黑/退出 | 看 `journalctl -u lvglsharp-demo`；确认 `/dev/fb0` 存在且为 16bpp RGB565、`TMPDIR` 可写；Weston-only 无 fb0 的板需另做 Wayland/SDL 方案 |
| 文字空白/小点 | 用了 nuget.org 原版 `LVGLSharp.Core`；改用离线 feed 的修复版，并确认 46KB 子集字体在 `/opt/lvglsharp-demo/assets/fonts/` |
| 动态数据不刷新 | 在 `OnMessageLoopIteration()` 更新并 `lv_obj_invalidate` 对应控件；不要后台线程直推 LVGL；不要每 5ms sleep 的循环里每秒全屏 invalidate |
| 运行 10–60s 后进程偶发 `status=4/ILL` 或 `11/SEGV`（core 落在 libclrjit/libcoreclr），systemd 重启后暂时正常 | 用了**用 master 源码重编的 LVGLSharp.Core 9.5.1**（与 9.5.1 Interop ABI 不一致，native 内存被写坏）；必须用 9.5.1 原源码 commit `fd0a904` 重编的 Core（离线 feed 里已替换好），不要自行用 master 重编 |
| 时钟/uptime 每次刷新卡顿 | 单次全屏渲染在 A7 上很贵；只 invalidate 变化的 Label，降低非关键字段刷新频率 |
| `ssh`/上传卡住或 md5 不一致 | dropbear 无 sftp-server，板 `/tmp` 小；用 `ssh 'cat > /root/...'` 并校验 md5（deploy.sh 自动重试） |
| 板子时通时断/SSH 偶发连到别的机器 | IP 冲突（如 .95 已被别的设备占用）；用 `ip neigh` 核对 MAC（V10 为 52:30:e8:f2:97:7f），选空闲 IP（当前 .230）或走串口 |
| 板子完全离线/串口无输出 | 先检查供电/网线，必要时重新上电；通过 USB 串口 `/dev/ttyUSB0`（115200）加临时 IP 或排障；不要乱改 MTU/ethtool offload |
| 板子 RAM 只有 185MB、`/tmp` 是 92MB tmpfs：解压/编译大文件卡死或 OOM | 不要在板子 `/tmp` 解压 97MB 发布目录或 deb；`deploy.sh` 把 .deb 放 `/root` 且 dpkg 直接流式解到 `/opt`，验证/抓屏脚本不写大临时文件；清理 `/tmp` 后正常 |
| dpkg 报 lzma error / deploy 后仍是旧版本 | 先确认 `md5sum /root/...deb` 与本地一致、`/tmp`、`/` 有足够空间；新版 `deploy.sh` 在 dpkg 失败时会直接退出（不再 `|| true` 掩盖）；若上传 md5 不一致会自动重试 3 次 |
