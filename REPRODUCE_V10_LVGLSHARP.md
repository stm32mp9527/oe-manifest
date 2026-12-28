# 给 AI 智能体的任务：从零复现 STM32MP13 V10 的 LVGLSharp .NET 图形程序 + 开机自启

> **把这整份文件交给你的电脑上的 AI 智能体，让它直接执行到底。**
> 你不需要懂 Yocto；这份文件是给智能体的操作手册和验收单。智能体不要只给建议，要实际运行命令、检查结果、遇到失败按「排障」继续处理。

## 0. 一句话目标

从 GitHub 上的 `oe-manifest`（`shuhe-dev` 分支）**全新 clone/sync** 一份工作区，不改动任何已有旧工作区；只允许复用已有的 `downloads` 下载缓存（不能复用别人的 sstate-cache / tmp-glibc / 编译产物 / layer 拷贝），用标准 Yocto 流程完成：

1. 安装自建板级层 `meta-mp135`（V10/GK machine 在这里，**不在**标准 `meta-st` 里）和 LVGLSharp 应用层 `meta-lvglsharp`；
2. 在 V10 的构建目录 `build-container` 里 `bitbake lvglsharp-demo`，生成 `/opt/lvglsharp-demo` 的 .deb；
3. 若本机能访问 V10 板（默认 `root@10.10.2.230`），把 .deb 装到板上，启用 `lvglsharp-demo.service`，重启验证开机自启和 `/dev/fb0` 画面；
4. 输出可核对的证据（路径、`MACHINE`、deb、服务状态、抓屏 PNG）。

## 1. 先认清板型，不要选错

标准 `oe-manifest` clone 里 `layers/meta-st` 只有 5 个标准 ST machine：
`stm32mp13-disco-dk`、`stm32mp13-disco-test`、`stm32mp13-disco`、`stm32mp1`、`stm32mp1-efi`。
**这 5 个都不是我们的板子**（`-dk`/`-test` 是保留的历史/标准配置，不要给 V10/GK 用）。

我们的板子：

| 板子 | machine | DTS 目录 | 正式构建目录 |
|---|---|---|---|
| MP13xSIP V10（当前唯一上板验证的板） | **`mp13xsip-v10-adc`**（基础 `mp13xsip-v10`） | `meta-mp135/recipes-bsp/board-dts/mp13xsip-v10*` | `build-container` |
| GK MP135 V01（当前没有板，先不复现上板） | `gk-mp135-v01-opteemin`（基础 `gk-mp135-v01`） | `meta-mp135/recipes-bsp/board-dts/gk-mp135-v01` | `build-openstlinuxweston-stm32mp13-disco-test` |

`meta-mp135` 不在 `default.xml` 里；**本仓库的 LVGLSharp skill 模板已带它的快照**：
`.repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/meta-mp135/`
运行 skill 里的 `install-layer.sh` 会自动复制到 `<工作区>/layers/meta-mp135`，并生成 `build-container`。
所以 clone 后还没运行 `install-layer.sh` 之前看不到 V10/GK machine 是正常的；不要在 `layers/meta-st` 里找它们。

## 2. 硬性规则（必须遵守）

1. **干净工作区**：在服务器容器里新建一个时间戳目录（例如 `/home/ubuntu/work/lvgl-demo-YYYYmmdd-HHMMSS`）；**不要动 `/home/ubuntu/work/shuhe`、`build-container`、`build-openstlinuxweston-stm32mp13-disco-test` 或其中任何已有文件**。
2. **只允许复用 downloads**：
   - 可以设置 `YOCTO_DL_DIR=/home/ubuntu/work/shuhe/build-openstlinuxweston-stm32mp13-disco-test/downloads`（只在它存在且可读时）；
   - **绝对不要设置 `SSTATE_DIR`/`SSTATE_MIRRORS` 指向旧构建，不要拷贝旧 `sstate-cache`、`tmp-glibc`、`build-*` 或已编译产物**。新 build 必须在自己的 `build-container/sstate-cache` 里从源码编译；
   - 不要从 `/home/ubuntu/work/shuhe/layers` 拷贝 `meta-mp135`/其它层，必须用本仓库 skill 模板自带的层（这样才是 clone 可复现）。
3. 不改 kernel / U-Boot / TF-A / OP-TEE / DTS / 分区，不刷机；只构建/安装用户态应用包并启用 systemd 服务。
4. 每一步失败都要停下来查原因并修复，不要伪造成功；最终报告必须包含实际命令输出摘要。

## 3. 先检查环境（在 AI 所在的本机终端）

```bash
uname -a
command -v ssh
ssh -o BatchMode=yes -o ConnectTimeout=8 shuhe 'echo SSH_SHUHE_OK; hostname' || true
```

- 期望：`SSH_SHUHE_OK`。`ssh shuhe` 是实验室构建机（`111.39.44.59:65522`，用户 `lanyang`）；容器 `ubuntu2404` 里的 `ubuntu` 用户有 Yocto 工具和 .NET SDK。
- 如果本机没有 `ssh shuhe` 访问权：若本机本身就是 Linux 构建机并有 ≥ 60GB 磁盘、`repo`、Yocto 依赖、网络，可把下面「在构建机上」的命令直接在本机执行（`WS` 换成任意空目录）；否则请如实报告无法访问构建机，不要猜密码。
- 板子 V10 默认 SSH：`root@10.10.2.230`（只在实验室局域网可达；能否部署见第 5 步）。

## 4. 阶段 A：在构建机上从零 clone + 构建（核心）

以下命令全部在容器内 `ubuntu` 用户执行（如果 AI 每条命令都开新会话，请在后续命令里重新 `export WS=<上面的路径>` 和 `export YOCTO_DL_DIR=...`）：

```bash
ssh shuhe
docker exec -it ubuntu2404 bash -c 'su - ubuntu'
```

进去之后（或 AI 用 `ssh shuhe "docker exec -i ubuntu2404 su - ubuntu -c '...'"` 非交互执行）：

```bash
set -e
unset BBPATH BUILDDIR SSTATE_DIR SSTATE_MIRRORS
# 全新空目录，不要用已有 shuhe 目录
WS=/home/ubuntu/work/lvgl-demo-$(date +%Y%m%d-%H%M%S)
mkdir -p "$WS" && cd "$WS"
echo "WS=$WS"

# 可选：只复用 downloads 下载缓存（不存在就跳过，让 bitbake 自行下载）
if [ -d /home/ubuntu/work/shuhe/build-openstlinuxweston-stm32mp13-disco-test/downloads ]; then
  export YOCTO_DL_DIR=/home/ubuntu/work/shuhe/build-openstlinuxweston-stm32mp13-disco-test/downloads
fi
# 注意：不要设置 YOCTO_SSTATE_DIR / SSTATE_DIR！新构建自己从头编译

# 1) clone manifest + 标准层（repo 工具优先用现有 repo 可执行文件，避免下载 gerrit 失败）
REV=$(git -C /home/ubuntu/work/shuhe/.repo/repo rev-parse HEAD 2>/dev/null || true)
if [ -n "$REV" ]; then
  repo init -u https://github.com/stm32mp9527/oe-manifest.git -b shuhe-dev -m default.xml \
    --repo-url=/home/ubuntu/work/shuhe/.repo/repo --repo-rev="$REV" --no-clone-bundle
else
  repo init -u https://github.com/stm32mp9527/oe-manifest.git -b shuhe-dev -m default.xml
fi
repo sync -j4 --no-clone-bundle
# 校验标准层都同步下来（允许 repo 输出若干 warning，但目录必须存在）
test -d layers/openembedded-core/meta
test -d layers/meta-openembedded/meta-oe
test -d layers/meta-st/meta-st-stm32mp

# 2) 安装 skills（把 agents/skills_* 注册给 AI）
sh .repo/manifests/agents/setup.sh

# 3) 安装自建层 + LVGLSharp 层 + 生成 V10 build-container
cd "$WS/.repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts"
./install-layer.sh
# 期望输出包含：
#   [ok] board layer copied from repo snapshot to .../layers/meta-mp135
#   [ok] created mp13xsip-v10 build dir .../build-container ...
#   [info] ... MACHINE=mp13xsip-v10-adc EXPECTED_MACHINE=mp13xsip-v10-adc

# 校验板级配置已生成
test -f "$WS/layers/meta-mp135/conf/machine/mp13xsip-v10-adc.conf"
grep -q '^MACHINE = "mp13xsip-v10-adc"' "$WS/build-container/conf/local.conf"
grep -q 'meta-mp135' "$WS/build-container/conf/bblayers.conf"
grep -q 'meta-lvglsharp' "$WS/build-container/conf/bblayers.conf"

# 4) bitbake 构建 LVGLSharp 应用包（首次会从源码编译依赖；可能耗时较久，耐心等待）
./build.sh
```

> 演示流程只需要构建应用包并部署到已有 base rootfs 的板子；若要从空盘生成完整系统镜像，可在同一环境执行
> `./build.sh --image`（首次全量编译耗时很长，且需要更大磁盘）。

### 阶段 A 验收（必须看到这些结果）

```bash
cd "$WS"
DEB=$(ls -t "$WS"/build-container/tmp-glibc/deploy/deb/*/lvglsharp-demo_*.deb | grep -vE -- '-(dbg|dev)' | head -n 1)
echo "DEB=$DEB"
ls -lh "$DEB"
# 期望存在，大约 26MB
source layers/openembedded-core/oe-init-build-env build-container >/dev/null 2>&1
bitbake -e shuhe-test-image-core 2>/dev/null | grep -E '^(MACHINE|IMAGE_INSTALL)=' | head -n 3
# 期望 MACHINE="mp13xsip-v10-adc" 且 IMAGE_INSTALL 里包含 lvglsharp-demo
```

如果 `build.sh` 报 `dotnet not found`：在容器里执行
`cd "$WS/.repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts" && ./bootstrap-dotnet.sh`
（容器一般已有 `/home/ubuntu/.dotnet/dotnet`，脚本会跳过）。
把 `WS` 记下来，下一步会用到。

## 5. 阶段 B：部署到 V10 板（在本机能访问板子时执行）

**这一段在 AI 所在的本机（能 ssh 到板子的机器）执行，不在容器里执行。**
如果本机就是阶段 A 的构建机，直接 `cd "$WS"` 并执行后面 `./deploy.sh`/`./verify.sh`/`./capture.sh` 即可；否则先在服务器把脚本和 deb 拿到本机（不需要本机提前 clone 仓库）：

```bash
# 把 <WS> 替换成阶段 A 的完整路径，例如 /home/ubuntu/work/lvgl-demo-20261228-143000
WS=/home/ubuntu/work/lvgl-demo-CHANGE_ME
rm -rf /tmp/lvglsharp-scripts && mkdir -p /tmp/lvglsharp-scripts
ssh shuhe "docker exec ubuntu2404 su - ubuntu -c 'tar -C $WS/.repo/manifests/agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts -czf - .'" | tar xzf - -C /tmp/lvglsharp-scripts
ssh shuhe "docker exec ubuntu2404 su - ubuntu -c 'cat $WS/build-container/tmp-glibc/deploy/deb/cortexa7t2hf-neon-vfpv4/lvglsharp-demo_1.0-r0.0_armhf.deb'" > /tmp/lvglsharp-demo.deb
ls -lh /tmp/lvglsharp-demo.deb
```

如果 deb 文件名版本不是 `1.0-r0.0`，用 `$WS/build-container/tmp-glibc/deploy/deb/cortexa7t2hf-neon-vfpv4/` 下实际名字替换。

然后检查板子是否可达并部署：

```bash
ssh -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=5 root@10.10.2.230 'echo BOARD_OK; cat /proc/device-tree/model; echo; cat /sys/class/graphics/fb0/virtual_size'
```

- 期望看到 `BOARD_OK`、`MP13xSIP V10 ...`、`800,480`。
- 若不可达：不要修改网络、不要改服务器配置，也不要假装完成；把 `/tmp/lvglsharp-demo.deb` 和阶段 A 结果报告出来即可（说明板子不在本机网络）。

可达则：

```bash
cd /tmp/lvglsharp-scripts
BOARD_HOST=root@10.10.2.230 ./deploy.sh /tmp/lvglsharp-demo.deb
BOARD_HOST=root@10.10.2.230 ./verify.sh --reboot
BOARD_HOST=root@10.10.2.230 ./capture.sh /tmp/lvglsharp-fb.png
```

`verify.sh --reboot` 会重启板子并等待回来；`capture.sh` 会把 `/dev/fb0` 导出并转 PNG，输出类似
`captured 800x480 16bpp -> /tmp/lvglsharp-fb.png (300 colors)`。

### 最终验收清单

- [ ] `WS` 是新建干净工作区；没有修改 `/home/ubuntu/work/shuhe`，没有复用别的 sstate/tmp/编译产物；
- [ ] `layers/meta-mp135/conf/machine/mp13xsip-v10-adc.conf` 存在；
- [ ] `build-container/conf/local.conf` 中 `MACHINE = "mp13xsip-v10-adc"`；
- [ ] `bitbake lvglsharp-demo` 成功，产出 `lvglsharp-demo_1.0-r0.*_armhf.deb`（约 26MB）；
- [ ] 若板子可达：`dpkg -l lvglsharp-demo` 为 `ii`，`systemctl is-active` = active，`is-enabled` = enabled；
- [ ] `verify.sh --reboot` 通过（重启后自动启动，进程存在，`/dev/fb0` 非空）；
- [ ] `capture.sh` 生成的 PNG 是 800×480 的界面图（不是白屏/旧看板）。

## 6. 排障速查

| 现象 | 处理 |
|---|---|
| clone 后 `layers/meta-st` 只有 `stm32mp13-disco-dk/-test/-disco/stm32mp1/stm32mp1-efi`，看不到 V10/GK | 正常；那是标准 ST 层。运行 `install-layer.sh` 后 `layers/meta-mp135/conf/machine/` 才会出现 `mp13xsip-v10*`、`gk-mp135-v01*` |
| `repo sync` 报 `Permission denied (publickey)` 但目录已有 | 检查 `test -d layers/openembedded-core/meta && test -d layers/meta-st/meta-st-stm32mp`；缺项目则重试 `repo sync`；必要时用上面的 `--repo-url=/home/ubuntu/work/shuhe/.repo/repo` 方式重新 init |
| `install-layer.sh` 报 `MACHINE != expected` | 你误用了旧工作区或 GK build 目录；回到新建的 `$WS`，不要覆盖旧目录 |
| `build.sh` 报 `dotnet not found`/`MSB1009` | 执行 `./bootstrap-dotnet.sh`，确认 `/home/ubuntu/.dotnet/dotnet --list-sdks` 有 10.x |
| 构建缺少下载包/网络超时 | 若服务器有 `/home/ubuntu/work/shuhe/build-openstlinuxweston-stm32mp13-disco-test/downloads`，设置 `YOCTO_DL_DIR` 后删除新建的 `$WS/build-container` 重新 `install-layer.sh`；不要复用 sstate |
| `dpkg -i` 报缺 `libc6/libgcc1/libstdc++6` | 板上的 dpkg 数据库不完整但运行库存在；`deploy.sh` 已用 `dpkg -i --force-depends`，服务 active 即正常 |
| 板上还是旧看板/登录提示 | V10 service 会自动 `ExecStartPre=-/usr/bin/v10-dashboard-stop`；确认 `/opt/lvglsharp-demo/lvglsharp-demo` 存在、`systemctl status lvglsharp-demo` 无错误、`journalctl -u lvglsharp-demo -n 50` |
| 板子 10.10.2.230 不可达 | 板子只接在实验室局域网/串口上；不要改网卡/路由；跳过部署并报告构建产物路径 |
| 抓屏是黑/花屏 | 确认 `/dev/fb0` 是 800×480 16bpp RGB565；查看 `dmesg | tail` 和服务日志；不要把 Weston/DRM-only 板当 fbdev |

## 7. 让 AI 最后输出什么

请 AI 按以下格式汇报：

```text
复现结果：成功/部分成功/失败
构建机：shuhe / 容器 ubuntu2404（或本机）
工作区 WS：<绝对路径>
Manifest commit：git -C $WS/.repo/manifests rev-parse HEAD
目标机器：MACHINE=mp13xsip-v10-adc
板级层：$WS/layers/meta-mp135（来自 skill 模板）
构建产物：$WS/build-container/tmp-glibc/deploy/deb/.../lvglsharp-demo_1.0-r0.*_armhf.deb（大小、md5）
镜像集成：bitbake -e shuhe-test-image-core 中 IMAGE_INSTALL 是否含 lvglsharp-demo
板子：<IP>，dpkg 版本，service active/enabled，重启自启结果，抓屏 PNG 路径与颜色数
异常与修复：<如有，贴关键日志；不要省略失败步骤>
```
