# LVGLSharp MP13 模板

- `meta-lvglsharp/`：完整 Yocto layer
  - `recipes-apps/lvglsharp-demo/lvglsharp-demo_1.0.bb`
  - `recipes-apps/lvglsharp-demo/files/app/`：C# .NET 10 + LVGLSharp.Forms + Runtime.Linux
    - `Program.cs`：自动选择鼠标/触摸 event 设备，使用 LVGLSharp 标准 `LVGLSharp.Runtime.Linux.FrameBufferView`（fbdev 后端）
    - `MainForm.cs`：1280×720 设计坐标随屏缩放、按需局部 invalidate、每 5 秒刷新慢变量；sys layer 鼠标光标、`SEND EVENT`/`退出 EXIT` 按钮
    - `assets/fonts/NotoSansSC-Regular.otf`：~46KB 字符子集（避免 256MB 板 OOM/thrash）
  - `recipes-apps/lvglsharp-demo/files/lvgl-native/`：重建的 `liblvgl.so`（仅把 `LV_MEM_SIZE` 改为 512KB，修复 fbdev 缓冲分配失败）+ 构建说明/补丁
  - `recipes-apps/lvglsharp-demo/files/fonts-src/NotoSansSC-Regular.otf`：8.1MB 全量源字体
  - `recipes-apps/lvglsharp-demo/files/nuget/`：离线 NuGet 源（含修复版 LVGLSharp.Core 9.5.1）
  - `recipes-apps/lvglsharp-demo/files/lvglsharp-demo.service`：systemd unit（含 V10 dashboard stop）
  - `recipes-core/images/shuhe-test-image-core.bbappend`、`shuhe-image-core.bbappend`
- `meta-mp135/`：lab 自建板级层快照（V10/GK machine conf + board-dts + 板级 recipes；
  干净 `oe-manifest` clone 里没有它，`install-layer.sh` 在缺失时自动复制到 `layers/meta-mp135`）。
- `v10/`、`gk/`：两个 build 目录的 `local.conf` / `bblayers.conf` / `templateconf.cfg` 模板
  （`@YOCTO_DL_DIR@` 由脚本替换；干净 clone 首次自动生成 build-container 或
  build-openstlinuxweston-stm32mp13-disco-test；不设 `YOCTO_DL_DIR` 时 DL_DIR 指向新 build 自己的 downloads 并自动联网下载；SSTATE_DIR 固定用新 build 目录自己的 sstate-cache，不复用其他构建）。
- `scripts/`：一键构建部署脚本
  - `bootstrap-dotnet.sh` / `install-layer.sh` / `build.sh [--image]` / `deploy.sh` / `verify.sh [--reboot]` /
    `capture.sh [png]` / `subset-font.sh` / `run-all.sh [build|all]`

全新电脑先按 `REPRODUCE_V10_LVGLSHARP.md` §3 安装 `repo`/Yocto 依赖/`python3`；`.NET 10 SDK` 可用 `bootstrap-dotnet.sh` 自动安装。

环境变量：
```sh
export YOCTO_ROOT=<ROOT>   # 可选，默认自动发现
export BOARD_KIND=mp13xsip-v10              # 默认 V10 -> build-container；gk-mp135 -> build-openstlinux...
export BUILD_DIR=...                        # 可选，显式覆盖；脚本会校验 MACHINE
export EXPECTED_MACHINE=mp13xsip-v10-adc    # 可选，默认随 BOARD_KIND；不匹配会报错
export DOTNET_ROOT=$HOME/.dotnet            # 可选
export BOARD_HOST=root@<V10-IP>             # 必填（deploy/verify/capture 不预设 IP；实验室旧示例 10.10.2.230）
```
