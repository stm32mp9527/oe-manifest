# LVGLSharp MP135 模板

- `meta-lvglsharp/`：完整 Yocto layer
  - `recipes-apps/lvglsharp-demo/lvglsharp-demo_1.0.bb`
  - `recipes-apps/lvglsharp-demo/files/app/`（C# .NET 10 + LVGLSharp.Forms + Runtime.Linux）
  - `recipes-apps/lvglsharp-demo/files/nuget/`（离线 NuGet 源，含修复版 LVGLSharp.Core 9.5.1）
  - `recipes-apps/lvglsharp-demo/files/lvglsharp-demo.service`
  - `recipes-core/images/shuhe-test-image-core.bbappend`、`shuhe-image-core.bbappend`
- `scripts/`：一键构建部署脚本
  - `bootstrap-dotnet.sh`：安装 .NET 10 SDK 到 `~/.dotnet`（已存在则跳过）
  - `install-layer.sh`：复制 layer 到 `<ROOT>/layers/meta-lvglsharp` 并 `bitbake-layers add-layer`
  - `build.sh [--image]`：`bitbake lvglsharp-demo`，可选 `bitbake shuhe-test-image-core`
  - `deploy.sh`：把 `.deb` 经 ssh stdin 传到 `/root/lvglsharp-demo.deb` 并安装/启动服务
  - `verify.sh [--reboot]`：验证服务、进程、fb0；`--reboot` 验证重启自启
  - `run-all.sh`：全流程（bootstrap → install → build → deploy → verify --reboot）

运行脚本的环境变量：
```sh
export YOCTO_ROOT=/home/ubuntu/work/shuhe        # 可选，默认自动发现
export BUILD_DIR=...                             # 可选，默认 build-openstlinuxweston-stm32mp13-disco-test
export DOTNET_ROOT=$HOME/.dotnet                 # 可选
export BOARD_HOST=root@10.10.2.95                # 可选
```
