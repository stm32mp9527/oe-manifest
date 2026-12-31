# shuhe-ostl-lvglsharp

STM32MP13（OpenSTLinux scarthgap）添加 **.NET 10 + LVGLSharp 图形程序 + V10 仪表盘 `06 LVGLSharp` 入口**（可选 systemd 开机自启）的 AI skill。

- 入口手册：[`SKILL.md`](SKILL.md)
- 模板：`templates/meta-lvglsharp/`（可直接复制的 Yocto layer，含 C# 源码、离线 NuGet、字符子集字体、
  全量源字体、systemd unit、image bbappend、补丁）
- 脚本：`templates/scripts/`
  - `bootstrap-dotnet.sh` 安装/检查 .NET 10 SDK
  - `install-layer.sh` 复制 layer 到工作区并加入 `bblayers.conf`
  - `build.sh [--image]` `bitbake lvglsharp-demo`（`--image` 构建完整镜像后自动 `package-release.sh` + `check-image.sh` 离线验收）
  - `package-release.sh` 从本次 deploy 产物生成自包含 V10 烧录目录（TSV 含 0x01/0x03 programmer 与 0x04..0x13 全量镜像 + SHA256SUMS）
  - `check-image.sh [release_dir]` 离线检查 rootfs 演示依赖/模块 vermagic/服务默认状态/init/OP-TEE 配置/TSV 引用/dashboard 路径
  - `deploy.sh [deb]` md5 校验上传 `.deb` 到板 `/root`，`dpkg -i --force-depends`，设 service disabled 并回仪表盘
  - `verify.sh [--reboot]` 检查 cmdline/背光/仪表盘/服务默认 disabled，按 06 入口启动应用并检查 service/进程/字体/日志/fb
  - `capture.sh [png]` 通过 ssh 读取 `/dev/fb0`（按真实 stride/RGB565）转 PNG
  - `subset-font.sh` 从 `fonts-src/NotoSansSC-Regular.otf` 按源码字符生成 46KB 子集字体
  - `run-all.sh [build|all]` 默认只做 bootstrap → install → build；`all` 再加上 deploy → verify --reboot

从 git clone 复现（干净工作区；稳定交付使用 `-b release` 固定子仓库版本，日常开发用 `-b develop` 或 `-b shuhe-dev`）：
```bash
repo init -u https://github.com/stm32mp9527/oe-manifest.git -b shuhe-dev -m default.xml
repo sync -j8
sh .repo/manifests/agents/setup.sh
cd .repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts
# 唯一允许复用 downloads：export YOCTO_DL_DIR=<已有 downloads 目录>
./bootstrap-dotnet.sh # 首次安装/检查 .NET 10 SDK（$HOME/.dotnet）
./install-layer.sh   # 自动复制 templates/meta-mp135 和 meta-lvglsharp，创建/补齐 build-container
./build.sh           # bitbake lvglsharp-demo（V10: MACHINE=mp13xsip-v10-adc；缺 SDK 时也会自动 bootstrap）
# 在能 ssh 板子的机器上（BOARD_HOST 必填，换成你的 V10 IP）：
export BOARD_HOST=root@<V10-IP>
./deploy.sh          # 把 build-container 的 deb 传到 board；默认保持 service disabled + 仪表盘 06 入口
./verify.sh --reboot
./capture.sh ./fb0.png
```
说明：干净 `oe-manifest` clone 默认只有 5 个标准 ST machine（`stm32mp13-disco-dk` / `stm32mp13-disco-test` /
`stm32mp13-disco` / `stm32mp1` / `stm32mp1-efi`），都不对应我们的 V10/GK；本 skill 的
`templates/meta-mp135/` 随仓库分发自建层快照，`install-layer.sh` 会把它装回 `layers/meta-mp135`，
之后才能选 `mp13xsip-v10-adc`（V10）或 `gk-mp135-v01-opteemin`（GK）。

全新电脑（缺 `repo`、Yocto 依赖或 `.NET`）先看 `REPRODUCE_V10_LVGLSHARP.md` §3 的依赖安装与检查。

屏幕方向：当前 V10 板子接的是 **5 寸小屏**，模板 `kernel.dts` 默认已是 5" profile（LTDC 硬件 `0x01`、invert-y=0）；换 7" 屏执行 `lcd-sync 7 && reboot`，切回 5" 用 `lcd-sync 5 && reboot`。`lcd-sync` 会从 `/extlinux/extlinux.conf` 自动找当前 bootfs DTB 文件名。

板卡/构建目录映射：
- **MP13xSIP V10**（本 skill 唯一上板实测的板）：`MACHINE=mp13xsip-v10-adc`，
  构建目录 `build-container`；`BOARD_KIND=mp13xsip-v10`；部署时通过 `BOARD_HOST=root@<V10-IP>` 指定板子地址
  （实验室旧示例 `10.10.2.230`，脚本不预设默认 IP）。
- **GK MP135 V01**：`MACHINE=gk-mp135-v01-opteemin`，共用构建目录
  `build-openstlinuxweston-stm32mp13-disco-test`（为省硬盘与 V10 的 test 构建共用）；
  `BOARD_KIND=gk-mp135`。**GK 未上板验证**，不应当当作已完成；GK 是 gk-early-init/HDMI/fastboot 流程。
- 自建板级层是 `layers/meta-mp135` 一个多板层（里面按 machine 分 V10/GK），不是两个独立 layer 目录；
  它不在 `oe-manifest` 的 `default.xml` 里，干净 clone 只有标准 meta-st 层，构建自研板镜像需已有该层。
- 换板请用 `BOARD_KIND`/`BUILD_DIR`/`EXPECTED_MACHINE`/`BOARD_HOST` 显式指定；脚本会校验 `MACHINE`，
  不匹配直接失败，避免把 GK 构建目录的结果装到 V10（之前踩过的错）。
- 实验室 V10 地址 `10.10.2.230` 曾手工写入板端 `/etc/systemd/network/81-wired-end1.network`
  （保留原 `10.0.1.102/24`），不是 layer 自动生成的；新电脑按实际可达 IP 设置 `BOARD_HOST`。

演示方式（克隆/同步仓库后）：

```bash
sh .repo/manifests/agents/setup.sh   # 把 agents/skills_*/* 注册到 ~/.config/opencode/skills
# 然后对 AI 说：“给 stm32mp13 板子添加一个 .NET 图形程序并从仪表盘进入，用 LVGLSharp”
# AI 读 SKILL.md，按 templates/scripts/ 完成 layer -> bitbake -> 完整镜像/部署 -> 仪表盘 06 -> 退出回仪表盘 -> 抓屏验证。
```

关键实测结论：
- **使用重建的 `liblvgl.so`（`LV_MEM_SIZE` 64KB → 512KB）+ LVGLSharp 标准 `FrameBufferView`**：
  LVGLSharp.Native 9.5.1 原包的 64KB 内置堆装不下 fbdev 驱动 60 行绘制缓冲（800 宽 = 96KB），
  会触发 LV_ASSERT 死循环；模板的 `files/lvgl-native/liblvgl.so` 按 9.5.1 原源码只改
  `LV_MEM_SIZE=512KB` 重编，recipe 安装时覆盖 NuGet 原包，App 代码不再自定义 framebuffer backend。
- 板子只有 256MB RAM：8.1MB 全量字体会被 11 个字号各拷贝一份导致 OOM/thrash；必须用 46KB 子集字体。
- 离线 NuGet feed 中 `lvglsharp.core.9.5.1.nupkg` 已打字体 Y 原点补丁；不要覆盖为原版。
- **完整演示镜像启动与依赖（2026-12-31 实板修复）**：FIP 的 U-Boot HW_CONFIG 必须使用 ST test DTB（V10 kernel 派生的 `u-boot.dts` 会让 U-Boot 在 BL33 处循环 `Reset reason 0x74`，造成 CubeProgrammer 0x01/0x03 循环）；已改为 recipe 安装 `stm32mp135f-test.dts`/`stm32mp135f-test-u-boot.dtsi` 为 V10 U-Boot DTB。`mp135-v10-demo.bb` 加 `INHIBIT_PACKAGE_STRIP=1` 防止 `/root/*.ko` 被 strip 后内核报 `module has no symbols (stripped?)`。5" 小屏默认方向已调正（rotation 0x01）；`lcd-sync` 已适配新 bootfs DTB 名。实板空白 eMMC 全量烧录 0x01..0x13 成功，进入 Linux 仪表盘。
- **完整演示镜像依赖（2026-12-30 修复）**：完整镜像通过 `mp135-v10-demo` 构建/安装 PF12、5MS ADC、PWM DAC 驱动与 `adc_capture`；`v10-demo-assets` 安装音乐/视频/终端/SDR 脚本，并由 `gen_demo_media.py` 构建时生成可合法分发的 `demo_chime.wav`/`video.rgb565`/`video.wav`；`alsa-utils` 提供 `aplay`；构建后自动检查菜单引用齐全。旧第三方 `juebieshu.wav`/`duanfa.mp3` 不再打包。
- **CubeProgrammer 0x01/0x03 循环 / 启动 0x74 BL32 复位循环（2026-12-30 修复）**：根因是 GK 的 `CFG_TEE_CORE_LOG_LEVEL=0 CFG_STM32MP_PROVISIONING=n` 无条件套到 V10 的 OP-TEE；该 bbappend 已限定仅 `GK_MP135_FASTBOOT=1` 生效。重建后 V10 OP-TEE pager 与旧已知可用 FIP 完全一致（sha256 `ab3ba773...`，586840 字节），`check-image.sh` 会验证新 FIP 保留默认 OP-TEE 配置。实板空白 eMMC 烧录验收仍需在板卡可达时完成并如实记录。
- **完整镜像启动链路（2026-12-29 修复）**：V10 `init=/usr/bin/v10-early-init`（GK 才用 `gk-early-init`，由 `MP135_EARLY_INIT` 按 machine 生成）；`v10-demo-assets` 编译安装 early-init/dashboard-stop/resume/run、面板脚本与 `/etc/v10-panel-flip`；V10 DTS 默认背光 0，由 early-init 在 fb0 就绪后写 brightness=2；默认只由 early-init supervisor 拉起唯一 dashboard，`mp13-dashboard.service` 和 `lvglsharp-demo.service` 都不 enabled。完整镜像必须烧空白 eMMC 验证。
- **默认交互**：开机进仪表盘，右上角 `06 LVGLSharp` 启动 `lvglsharp-demo.service`；service 的 `ExecStartPre=-/usr/bin/v10-dashboard-stop` 暂停旧 dashboard；应用退出调用 `/usr/bin/v10-dashboard-resume` 回到仪表盘；旧 .NET 8 入口/残留已清理。
- **字体/性能**：重建 `liblvgl.so` 开 `LV_USE_TINY_TTF=1` + 512KB heap，应用用 5 个字号桶 tiny_ttf，首帧约 1–2s；service 设 `LVGLSHARP_DISABLE_CUSTOM_FONT=1`。
- **输入**：`NativePointer.cs` 直接读相对鼠标设备（V10 `/dev/input/event1`）注入 LVGL `lv_indev_set_read_cb()`，全屏 X/Y 移动和点击可用；界面有 `SEND EVENT`（计数+HELLO SHUHE 切换）和 `退出 EXIT`。
- 离线 feed 中的 `lvglsharp.core.9.5.1.nupkg` 是在 **9.5.1 原源码 commit fd0a904（tag v9.5.1.0）**
  上打字体补丁后重编的（与 9.5.1 Interop ABI 一致）。用 master 源码重编 Core 曾导致运行 10–60s
  随机 `status=4/ILL`/`11/SEGV`（native 内存被写坏），已定位并修复；重编 Core 必须用 9.5.1 源码。
- `lvglsharp-demo.service` 设 `DOTNET_TieredCompilation=0`（ReadyToRun 应用，减少启动期后台 JIT 负担）。
- 实测（2026-12-29，512KB heap + 标准 `FrameBufferView`，V10）：`bitbake lvglsharp-demo` 产出
  `lvglsharp-demo_1.0-r0.2_armhf.deb`；部署到 V10 后 `/opt/lvglsharp-demo/liblvgl.so` 确认为
  `sha256=...` 重建库；当前默认 UX 已改为仪表盘开机 + 06 入口（service disabled），完整镜像需空白 eMMC 烧录验证，抓屏 800×480
  296 colors，journal 内存峰值约 27.3MB。
- 此前版本（自定义 `FbDevView`）也已在 V10 验证：部署后抓屏 800×480 正常、无崩溃通过，稳态 CPU 约 10–15%；GK 未上板验证。
