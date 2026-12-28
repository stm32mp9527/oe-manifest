---
name: shuhe-gk-mp135-fastboot
description: |
  GK MP135 V01 (opteemin) 快速启动 / 开机 Logo / HDMI / 串口板测 / U-Boot/TF-A/内核/rootfs 改动引导。
  包含实验室构建机/容器登录方式（用 <BUILD_HOST>/<CONTAINER> 占位，按实际环境替换）、
  工作区 <ROOT>、manifest agents skills 目录、优先“直接改板子/直接改本机镜像”
  的快速迭代流程（仅限实验室 bring-up 排障，永久修改仍落 layer）、串口/网络/刷写偏移、
  bitbake 临时 MACHINE=opteemin 构建、FIP 重打包、OP-TEE PLL4 Q=7 与 simpledrm 交接注意点。
  触发词: GK MP135, opteemin, 开机 Logo, HDMI, fastboot, 600ms, U-Boot, TF-A,
  gk-mp135-v01-opteemin, serial.log, meta-mp135。
---

# GK MP135（opteemin）快速启动 / Logo / 板测指引导引

## 0.0 工作原则（强制，2026-12-19 更新）

1. **先最快速度上板验证**：优先直接改板端文件 / 本机 ext4 镜像 / DTB / FIP，用最小改动在真实
   板子上验证修复；不要一开始就跑完整 bitbake 或全量重刷。涉及串口/启动链时，优先做寄存器
   回读、DTB 检查、注入串口噪声/`^C` 等快速压力验证。
2. **验证通过后立刻做完成包**：更新最终交付目录（镜像/FIP/DTB、README、`SHA256SUMS`、
   `tar.xz` 与 `.sha256`、最终报告），并做 `sha256sum -c` / `e2fsck -fn` 校验；不要只留临时文件。
3. **代码同步修改**：所有验证过的源码/层改动必须同步回构建机工作区
   （`<ROOT>/layers/meta-mp135` 以及实际构建用源码树/patch，skills 在
   `.repo/manifests/agents/`）；不允许只改本机临时目录或只留包内二进制。
   直接改板子/镜像只用于快速验证，验证通过后必须落成 layer recipe/patch（符合 Yocto 开发模式）。

## 0. 登录与路径（先看这里，别找错地方）

> 以下均为占位符，按你的电脑/实验室环境替换：`<BUILD_HOST>` 是构建机 SSH 别名或地址，
> `<CONTAINER>` 是构建容器名，`<SERIAL_DEV>` 是 USB 串口设备，`<PC_IFACE>`/`<PC_IP>` 是
> 控制端连接板子的网卡与地址，`<LOCAL_WORK_DIR>` 是控制端任意临时工作目录（相对路径也可）。

- 本机控制端：串口 `<SERIAL_DEV>`（例如 `/dev/ttyUSB0`）115200；picocom 日志
  `<LOCAL_WORK_DIR>/serial.log`；主机以太网 `<PC_IFACE>` 配 `<PC_IP>/24`。
- 构建机 `<BUILD_HOST>` 上先进入 Docker 容器 `<CONTAINER>` 的用户 `ubuntu`：
  - 交互：`ssh <BUILD_HOST> 'docker exec -it <CONTAINER> bash -c "su - ubuntu"'`
  - 非交互：`ssh <BUILD_HOST> 'docker exec -i <CONTAINER> su - ubuntu -c "pwd"'`
- 容器内真实工作区：`<ROOT>`（对应宿主机映射目录，以实际挂载为准）。
- 导引 skills 目录（manifest repo）：
  `<ROOT>/.repo/manifests/agents/`
  （执行 `sh .repo/manifests/agents/setup.sh` 可重建容器内/OpenCode 链接）。
- 代码改动最终只落 `layers/meta-mp135`（GK 自建层）；不要改 V10 的 `build-container`。
  **调试时优先用最快路径**：能直接改板子文件就改板子、能直接改本机 ext4 镜像就改镜像；
  验证成功后再同步 layer patch 和 downloads 包。

## 1. 串口 / 板端 / 网络 / 刷写速查

- picocom 会占用 `<SERIAL_DEV>`。不要 kill 它；用本机 Python 往 `<SERIAL_DEV>` 写命令，
  读 `<LOCAL_WORK_DIR>/serial.log` 增量即可：
  ```python
  fd = os.open('<SERIAL_DEV>', os.O_WRONLY | os.O_NOCTTY)
  os.write(fd, b'cmd\r\n'); os.close(fd)
  ```
- 注意：`systemctl` 不加 `--no-pager` 可能进入 less 分页（串口会卡在 `~` 界面，发 `q`+Ctrl-C 退出）；
  busybox `head` 不支持 `-c`/`-60`，用 `head -n N`；busybox `od` 不支持 `-t`，用 `-x` 等。
  picocom 日志有缓冲，精确时序看 kernel printk/dmesg、BL2 CNTPCT、systemd monotonic。
- 板端配网并下载主机文件：
  ```sh
  ip link set end1 up; sleep 2
  ip addr add <BOARD_IP>/24 dev end1 2>/dev/null
  wget -O /tmp/file http://<PC_IP>:8899/file
  ```
  主机起 HTTP：`python3 -m http.server 8899 --bind <PC_IP> --directory <LOCAL_WORK_DIR>/http`
  （`<BOARD_IP>`/`<PC_IP>` 按实际实验网替换；当前实验室曾用板 `10.10.2.102`、PC `10.10.2.7`）。
- 板端刷写（当前 eMMC = `/dev/mmcblk0`，GPT：fip-a 绝对偏移 `0x180000`，bootfs `/dev/mmcblk0p6` 偏移 `0xA00000`，rootfs `/dev/mmcblk0p8`）：
  - FIP 到 fip-a：`dd if=/tmp/fip.bin of=/dev/mmcblk0 bs=4096 seek=384; sync`
  - FSBL 到两个 boot 分区：
    ```sh
    echo 0 > /sys/block/mmcblk0boot0/force_ro
    echo 0 > /sys/block/mmcblk0boot1/force_ro
    dd if=/tmp/fsbl.stm32 of=/dev/mmcblk0boot0 bs=4096
    dd if=/tmp/fsbl.stm32 of=/dev/mmcblk0boot1 bs=4096
    sync
    echo 1 > /sys/block/mmcblk0boot0/force_ro
    echo 1 > /sys/block/mmcblk0boot1/force_ro
    ```
  - BusyBox `dd` 不支持 `conv=fsync`；写完 `sync`，可用 `dd ... | sha256sum` 读回校验。
  - rootfs 是 rw：early shell 可直接改 `/usr/bin/gk-early-init`、`/etc/systemd/system/*`（改前备份到 `/tmp`）。
  - CubeProgrammer 只更新部分分区时必须用保留完整分区行的 TSV（非目标行 Opt 填 `-`）；
    禁止只写一行分区的 TSV（stm32prog 会重建 GPT，删掉 bootfs/rootfs）。
- 板端直改 ext4 镜像（本机）：`debugfs -R "dump /path out" img.ext4` 读取；
  `debugfs -w -R ...` 修改；改完再 dump 验证。

## 2. 当前最终启动架构与关键根因（2026-12-17 版）

1. **BL2 早开 HDMI + 直接画 Logo**（TF-A patch `0002-gk-bl2-hdmi-early.patch`）
   - `bl2_display.c`：
     - `bl2_display_init()` 在 `bl2_el3_plat_arch_setup()`（clk/console/fconf 后、eMMC io setup 前）启动
       1280x720p60 LTDC + SiI9022 黑屏，复位后约 0.2s 出 HDMI 信号；
     - `bl2_display_logo()` 在 `bl2_platform_setup()`（DDR 动态映射后）从 **fip-a 内偏移 0x180000**
       （eMMC 绝对字节 `0x300000`，LBA `0x1800`）读取 1,843,200 字节 RGB565 raw logo 到
       `0xC7100000`，并配置 LTDC Layer1。
   - `bl2/bl2_main.c` 在 `bl2_load_images()` 后打印 `BL2: load_images done at %llu ms`
     （CNTPCT 毫秒）作为 ≤600ms 指标证据（当前约 380ms）。
   - **PLL4 Q=7 必须保持**（594MHz/8=74.25MHz）；OP-TEE 内嵌 DTB 若为 Q=11（49.5MHz）会破坏 HDMI。
2. **U-Boot 不再 probe video / 不再画 splash**（`layers/meta-mp135/recipes-bsp/u-boot/files/0002-gk-hdmi-sii9022-splash.patch`）
   - `common/board_r.c` 去掉 initr_announce 视频 probe 和 initr_mmc splash_display；
   - `common/stdio.c` 去掉 stdio_add_devices 的 splash_display 调用；
   - `common/fdt_simplefb.c` 在 `video_is_active()==false` 时仍填固定
     `/chosen/framebuffer@c7100000`（base 0xc7100000, 1280x720, stride 2560, r5g6b5）
     并加 no-map `reserved-memory/framebuffer@c7100000`，供 Linux simpledrm 使用。
3. **Kernel simpledrm 交接**（layer `0002-simpledrm-keep-bl2-logo.patch`）
   - 删除 `simpledrm_primary_plane_helper_atomic_disable` 里 `iosys_map_memset(screen_base,0,...)`，
     避免 BL2 Logo 在交接时闪黑；workspace 内核源是 externalsrc
     `.../workspace/sources/linux-stm32mp`，改这里同时把 patch 存入 layer。
4. **Rootfs early agetty**（layer `recipes-core/gk-fastboot`）
   - `gk-early-init` 作为 PID1 在 kernel ~0.9~1.0s 时：
     - 起 ttySTM0 early shell；
     - 后台 respawn loop 起 `/sbin/agetty --noclear -l /usr/bin/gk-login-clear tty1 linux`（PID 文件 `/dev/gk-early-agetty.pid`、
       `/dev/gk-early-agetty-loop.pid`），不再等 systemd `local-fs.target`（原 kernel ~5.2s）；
     - `exec /lib/systemd/systemd`。
   - `gk-hdmi-login.service` 仅作为 fallback（同样 `--noclear -l /usr/bin/gk-login-clear`，
     `ConditionPathExists=!/dev/gk-early-agetty-loop.pid`，`gk-fastboot.bb` 不再 enable wants 链接）；
     注意 `-n` 是 skip-login，noclear 是 `-J/--noclear`；
   - `kill-early-shell.service` 关机杀 early agetty / loop / shell 三个 PID。
   - 最终 bootcmd 用 `loglevel=0 clk_ignore_unused ... driver_async_probe=dwc2 init=/usr/bin/gk-early-init console=ttySTM0,115200`；
     kernel `fbcon` 默认在 `console_loglevel <= 4` 时不画 logo，所以额外加了
     `0003-fbcon-allow-logo-quiet.patch` 去掉该抑制（否则 loglevel=0 会把屏幕清黑）；

## 3. 构建 / 重打包命令

### TF-A（FSBL）
- 手工源树：`<ROOT>/gk-bootlogo-20261127/tfa-release-src`
- 工具链：`.../tmp-glibc/work/gk_mp135_v01_opteemin-ostl-linux-gnueabi/tf-a-stm32mp/v2.10.24-stm32mp-r3.1/recipe-sysroot-native/usr/share/gcc-arm-none-eabi/bin/arm-none-eabi-`
- 命令：
  ```sh
  make -C $T -j$(nproc) PLAT=stm32mp1 ARCH=aarch32 ARM_ARCH_MAJOR=7 \
    CROSS_COMPILE=$TC STM32MP13=1 STM32MP_EMMC=1 AARCH32_SP=optee \
    DTB_FILE_NAME=stm32mp135f-test.dtb BUILD_BASE=<LOCAL_WORK_DIR>/tfa-logo-build all
  ```
  产物 `.../stm32mp1/release/tf-a-stm32mp135f-test.stm32`。
- 层 patch：`layers/meta-mp135/recipes-bsp/trusted-firmware-a/files/0002-gk-bl2-hdmi-early.patch`，
  `tf-a-stm32mp_%.bbappend` 的 `do_configure:prepend` 里按 `GK_MP135_FASTBOOT=1` 幂等 apply；
  `0001-gk-fastboot-mmc-read.patch` 是 eMMC 预取/HS/100us 重试快速启动补丁。

### U-Boot / FIP
- 修改 layer patch（不要只改 work-shared 源树，bitbake 会重新 unpack/apply patch）：
  `layers/meta-mp135/recipes-bsp/u-boot/files/0002-gk-hdmi-sii9022-splash.patch`
- bitbake 需临时把 build 的 `conf/local.conf` 中 `MACHINE = "gk-mp135-v01"` 改为
  `"gk-mp135-v01-opteemin"`，并追加：
  ```
  ST_DEBUG_TRACE = "0"
  OPTEE_CONFIG[opteemin] = "stm32mp135f-test,CFG_STM32MP_PROFILE=system_services"
  OPTEE_CONFIG[opteemin-programmer] = "stm32mp135f-test,CFG_STM32MP_PROFILE=system_services"
  ```
  然后：
  ```sh
  cd <ROOT>
  source layers/openembedded-core/oe-init-build-env build-openstlinuxweston-stm32mp13-disco-test
  bitbake u-boot-stm32mp
  ```
  （结束用 trap/备份恢复 local.conf；临时构建脚本请按本文件命令自行生成，不随仓库分发）
- 产物：`.../deploy/images/gk-mp135-v01-opteemin/u-boot/u-boot-nodtb-stm32mp13-default.bin`
  + `u-boot-stm32mp135f-gk-mp135-v01-default.dtb`。
- FIP 重打包工具：`python3 <LOCAL_WORK_DIR>/repack_fip_full.py <base.bin> <tee-header> <tee-pager> <u-boot-nodtb> <u-boot.dtb> <out.bin>`（脚本为实验室本地工具，不在仓库中，按需自备/重写）
  - emmc 包 FIP 还要在后部携带 logo：`out.bin` 补零到 `0x180000`，追加 1,843,200 bytes
    raw RGB565 logo（由 bootfs `/splash.bmp` 按 U-Boot 公式转换，当前 `<LOCAL_WORK_DIR>/splash.rgb565`），
    总大小 `0x342000`；写入 fip-a 分区起始。
  - programmer-usb FIP 保持纯 FIP，不带 logo 尾巴。
- OP-TEE：`board-dts/gk-mp135-v01/optee.dts` 的 `pll4_cfg1` 必须
  `st,pll_div_pqr = <5 7 12>`；旧 `tee-pager-opteemin-rel.bin` 内嵌 DTB 为 Q=11，可用新 layer
  构建的 pager（deploy opteemin pager，sha `87f0fb10…`）或二进制 patch DTB 的
  `00000005 0000000b 0000000c` → `...00000007...` 后用 `dtc` 验证。

### Kernel
- 源树：`.../workspace/sources/linux-stm32mp`（externalsrc；直接改这里 + layer patch）；
  layer `recipes-kernel/linux/linux-stm32mp_%.bbappend` + `files/0002-simpledrm-keep-bl2-logo.patch`。
- 同样临时 `MACHINE=gk-mp135-v01-opteemin` 后 `bitbake linux-stm32mp`（按本文件命令操作，临时脚本不随仓库分发）。
- 产物：`.../deploy/images/gk-mp135-v01-opteemin/kernel/uImage-grid...`（bootfs 内
  `/uImage -> uImage-6.6.129-ga6d3e9cd96b6-dirty`）。

### 交付包/报告
- 包：`<WORKSPACE>/downloads/gk-mp135-v01-flash-20261216-logo-fastboot/`
  - `fip/fip-...-opteemin-emmc.bin` = 纯 FIP+logo tail（3,416,064 bytes）；
  - `arm-trusted-firmware/tf-a-...-opteemin-emmc.stm32` = 新 FSBL；
  - `FlashLayout_emmc_gk-mp135-v01-logo-fastboot-20261216.tsv` 全量；
  - 只刷 fsbl+fip 用完整布局行、仅 fsbl1/fsbl2/fip-a 为 P 的 `fsbl-fip-only` TSV。
- 报告：`<WORKSPACE>/disco/GK_MP135_*`；索引：`<WORKSPACE>/downloads/README-LATEST.md`；
  更新 `SHA256SUMS` 与 tar.xz。

## 4. 验证清单（实测口径）
- 串口日志：BL2 `early HDMI 720p60 started`、`logo 1280x720 RGB565 drawn`、
  `load_images done at 381 ms`（≤600ms）、`U-Boot 2023...`、`Starting kernel`、early shell；
- kernel：`dmesg | grep -E 'simpledrm|fb0|clk: Not'`（simpledrm 0.15s/fb0 0.20s/clk 0.64s，
  `Run /usr/bin/gk-early-init` 约 0.9s）；
- 显示：`/proc/fb` = `0 simpledrmdrmfb`；`/sys/kernel/debug/clk/clk_summary | grep ltdc_px`
  = `74250000 ... Y`；`/proc/device-tree/chosen/framebuffer@c7100000/{status,format}` = okay/r5g6b5；
  `reserved-memory/framebuffer@c7100000` 存在；
- early HDMI login：`ps | grep agetty`，agetty `/proc/<pid>/stat` 第 22 列 starttime
  约 100 ticks（1.0s kernel）；`systemctl show gk-hdmi-login.service --no-pager ...` 旧路径已跳过；
- 已知无害报错：`ERROR: reserving fdt memory region failed (addr=cd000000...)`、PD7/PD3 pinctrl 冲突、
  ov2640 probe -2、regulatory.db missing。

## 5. 权限/开关（当前 GK）
- 层：`layers/meta-mp135`；机器配置 `conf/machine/gk-mp135-v01.conf` /
  `gk-mp135-v01-opteemin.conf`（`GK_HDMI_SPLASH=1`、`GK_MP135_FASTBOOT=1`、`GK_BOOT_LOGO=1`、
  `ST_EXTLINUX_SPLASH_PACKAGE="gk-bootlogo"`，无 `STM32MP_EMMC_BOOT=1`）。
- 交付包目录名虽含 20261216，但当前最新 FIP/FSBL/rootfs 已按上述 2026-12-17 方案更新；
  以 `SHA256SUMS` 与报告为准。

## 6. 2026-12-17 晚 最终加速版（已上板验证，优先按此执行）

### 6.1 最终结果
- 复位→early shell **2.746s**（精确基线 `gk-accurate-baseline-20261217.log` 3.812s，缩短 **1.066s**）；
  BL2 `load_images done` **381ms** 不变；`ltdc_px=74250000 Hz Y`。
- Logo 验证：未提交登录时 `/dev/fb0` 非零字节 **234,604**（Logo+底部 login prompt，`/dev/vcs1` skip=43 可见 `(none) login:`）；`printf '\033[2J\033[H' > /dev/tty1` 后为 0；
  不能只检查 `/dev/fb0` 前 3KB（顶部是黑边，会误判）。
- 精确串口命令（pyserial 示例在报告/日志中）：reboot -f → reset 0.824s → early shell 3.570s。

### 6.2 代码要点
1. **U-Boot 直连 + 静默**（layer U-Boot `0002-gk-hdmi-sii9022-splash.patch` + `uboot.cfg`）：
   - `board/st/stm32mp1/stm32mp1.c`：`env_get_location()` 对 CONFIG_STM32MP13X 返回 `ENVL_NOWHERE`；
   - `CONFIG_BOOTCOMMAND="env set verify no; env set silent_linux no; env set bootargs '...'; ext4load mmc 1:6 0xc2000000 /uImage; ext4load mmc 1:6 0xc6000000 /stm32mp135f-gk-mp135-v01.dtb; bootm 0xc2000000 - 0xc6000000"`；
   - `common/console.c` 的 `console_update_silent()` 对 STM32MP13 置 `GD_FLG_SILENT`（省 ~130ms 串口）；
   - `common/board_r.c` `initr_net()` 对 STM32MP13 跳过 eth 初始化；uboot.cfg 关掉 `EFI_CAPSULE_ON_DISK_EARLY`；
   - **必须 `env set silent_linux no`**：否则 bootm 的 `fixup_silent_linux()` 会把 cmdline 的
     `console=ttySTM0,115200` 替换成 `console=ttynull`，kernel/boot 串口全无（ttySTM0 默认回到 9600 baud）。
2. **Kernel LZ4**：`kernel.cfg` 改 `CONFIG_KERNEL_LZ4=y` 且取消 GZIP；bbappend 加
   `EXTRA_OEMAKE:append = " LZ4=lz4c"`（HOSTTOOLS 只有 lz4c，Makefile 默认 LZ4=lz4）。
   uImage 9,319,864 bytes；bootfs free ~681KB（紧，但可放下）。
3. **Kernel quiet + fbcon logo**：新增 `0003-fbcon-allow-logo-quiet.patch`，删除 fbcon_init 的
   `if (logo_shown < 0 && console_loglevel <= CONSOLE_LOGLEVEL_QUIET) logo_shown=FBCON_LOGO_DONTSHOW;`；
   注意 kernel externalsrc 的 `do_patch[noexec]=1`（devtool），新增 patch 要：
   手工改 `workspace/sources/linux-stm32mp` 对应源文件 + 把 `git diff` 存到 layer `files/` + 在
   `linux-stm32mp_%.bbappend` 的 SRC_URI 加 patch（保证非 devtool 构建也可重现）。
4. **`driver_async_probe=dwc2`** 放 bootargs：DWC2 100ms msleep 异步化，与 root wait 重叠，省 ~120ms；
   EHCI 不要异步（否则 USB 键盘可能赶不上 early login）。
5. **agetty 开机 Logo 最终方案（重要，三分平衡）**：`/sbin/agetty --noclear -l /usr/bin/gk-login-clear tty1 linux`；
   - 默认 agetty 清屏会在 ~2.8s 登录提示瞬间擦掉 Logo（显示器锁屏慢会完全看不到）；
   - 纯 `--noclear` 或仅登录后清屏会让 Logo 永久常驻（不登录就是 Linux 背景图，老板不接受）；
   - **最终**：`gk-early-init` 后台 `sleep 1.2` 后写 ANSI 序列只清除 1~43 行（Logo 区），
     保留第 44 行 login prompt，并用 `\0337`/`\0338` 保存/恢复光标；启动完成自动得到干净登录界面；
   - 用户提交登录名时 `gk-login-clear` 再 `printf '\033[2J\033[H'` 全清屏并 exec `/usr/bin/login.shadow "$@"`；
   - 实测 early shell 时 `/dev/fb0` 非零 233,988（Logo），1.2s 后自动清到 616（仅 prompt），
     `/dev/vcs1` 第 44 行 `(none) login:` 保持；
   - 注意 `/bin/login` -> `/usr/bin/login.shadow`，wrapper 要 exec `/usr/bin/login.shadow` 不能 exec `/bin/login`（会递归）。

### 6.3 坑与恢复
- **不要在 relocation 前/后早期调试中调用 `get_timer()`**：`board_init_f_r` 会把 `gd->timer=NULL`，
  调试打印会导致 U-Boot 卡在 `DRAM: 256 MiB` 后 32s 看门狗重启循环（本次踩过）。调试 U-Boot 时用
  `printf` 直接打静态阶段标记即可，不要调 timer。
- **USB DFU 恢复**（用户把板子 BOOT 切 USB + 接本机 USB 后）：
  ```sh
  STM32_Programmer_CLI -l usb    # 应看到 0483:df11 STM Device in DFU Mode
  cd 恢复目录 && STM32_Programmer_CLI -c port=usb1 -w FlashLayout_emmc_fsbl-fip-only.tsv
  ```
  该 TSV 保留完整分区行，仅 fsbl1/fsbl2/fip-a 为 P，不会重建 GPT/擦掉 bootfs/rootfs。
  恢复后用已知可用 FIP `d4efd1e9…`；板子卡死时 CubeProgrammer 需 1~2 分钟，烧完要切回 eMMC 启动。
- **串口 9600 恢复**：若误触发 `console=ttynull`，kernel ttySTM0 默认 9600；用 pyserial 9600
  发 `stty -F /dev/ttySTM0 115200` 即可恢复 115200 串口 shell。
- **网络小坑**：early shell 启动时 end1 尚未存在（late-network udev/模块约 kernel 15s 才出来）；
  需要网络传输时等 `/sys/class/net/end1` 出现再 `ip link/ip addr`；不要用 `while [ ! -e ... ]`
  阻塞串口 shell 太久。board→host `nc`/`wget` 比 host→board 更稳（host 侧 firewall/ARP 可能让 ping 失败）。
- **fbcon Logo 与 `loglevel`**：不装 0003 patch 就必须 `loglevel=5`（`-J/--noclear`），会慢 ~80~140ms；
  装了 0003 可以 `loglevel=0` 保留 logo。
- 最终交付包/日志哈希见：
  `<WORKSPACE>/downloads/gk-mp135-v01-flash-20261216-logo-fastboot/README.md`、
  `<WORKSPACE>/disco/GK_MP135_LOGO_FASTBOOT_FINAL_REPORT_20261216.md`、
  `<WORKSPACE>/disco/gk-final-loglevel0-fbcon-20261217.log`。

### 6.4 最终 UI：开机 Logo → 7" 大屏风格仪表盘（2026-12-17 最终）
- 用户最终要求：上电即显 Logo，启动完成直接看到仪表盘（类似 V10 7" 大屏 SDR UI），不要 tty1 登录/常驻背景；不影响 2.8s 启动基准。
- `gk-early-init` 最终逻辑：保留 ttySTM0 early shell；`mount -t sysfs sysfs /sys`；后台
  `/usr/bin/gk-sdr-dashboard --target 774000 >/dev/null 2>&1 &`，PID 写 `/dev/gk-early-dashboard.pid`；不再启动 agetty/自动清屏。
- dashboard 二进制来自 layer `recipes-apps/gk-sdr-dashboard`（deb 在 build tmp-glibc/work/.../deploy-debs；本地已更新 rootfs 镜像
  `/usr/bin/gk-sdr-dashboard`）；`gk-mp135-v01.conf` 的 IMAGE_INSTALL 已加入 `gk-sdr-dashboard`；
  `gk-sdr-dashboard.service` 加 `ConditionPathExists=!/dev/gk-early-dashboard.pid` 防止 systemd 重复启动。
- 实测：early shell ~2.75s（不变）；dashboard PID 59；`/dev/fb0` 非零 1,717,427；像素 (320,0)=0x10a2；`ltdc_px=74250000 Y`。
- raw `mmc read` 启动实验：收益仅 10~20ms 且需 bootfs 64MB raw 区扩展，已回退，最终保持 3.4MB FIP+20.4MB bootfs。

### 6.5 2026-12-17 深夜最终极速版（2.25~2.28s，Logo ~0.23s）
- 用户最终口径：只要“上电尽快亮 Logo + 极快开机”，仪表盘放弃。
- BL2 Logo RLE：raw 1,843,200 -> 103,780B payload；header 512B + payload 512B 对齐共 104,448B 放 fip-a+0x180000；解码到 0xC7100000 scratch 0xC7000000+512；load_images done 315ms、Logo 0.23s、HDMI 信号 0.16s。
- TF-A layer：0002 patch 含 RLE；关闭 PSA_FWU_SUPPORT（gk-mp135-v01-opteemin.conf `TF_A_CONFIG_OPTS_fwupdate = ""`，否则 Bkup-FWU-Metadata panic）与 EARLY_CONSOLE；FSBL 写 eMMC boot0/boot1（不是用户区 p1/p2）。
- U-Boot layer 0002 + uboot.cfg：serial_stm32 probe 在 STM32MP13 快速返回（省 238ms）；board_f 跳过 print_cpuinfo/show_board_info（省 BSEC/OP-TEE 240ms）；bootcmd raw mmc read（kernel bootfs offset 32MiB 0x15000 sectors count 0x3E57 for rev2 8,170,944B；dtb 48MiB 0x1D000 count 0x86）+ `|| ext4load...` fallback。
- Kernel fastboot-trim.cfg rev2：uImage 8,170,944B；同时 rootfs 内 `/lib/modules/6.6.129-ga6d3e9cd96b6-dirty` 必须替换为配套模块并 depmod（旧模块 struct module/符号 CRC 不兼容）。
- bootfs 64MiB：ext4 内 /uImage rev2 + raw kernel@32MiB + raw dtb@48MiB；rootfs 1G sha fbbf8d27…；FSBL edd9ada9…；FIP 0b0732ac…；最终板测 2.25~2.28s。

### 6.6 login 可见修复（Logo 过后不能全黑）
- 坑：loglevel=0 时 tty1 光标在第1行，旧逻辑先起 agetty 再清 1~43 行，把 login prompt 擦掉且不重绘 → 全黑。
- 最终 gk-early-init：early shell 后 sleep 1.0（保留 Logo，总体 sleep 1s，不叠加）→ `printf '\033[2J\033[H' >/dev/tty1` → 启动 `agetty --noclear -l /usr/bin/gk-login-clear tty1 linux`，loop 常驻；提交登录名时 gk-login-clear 整体清屏并 exec login.shadow。
- 验证：`/dev/vcs1` 含 `... tty1 gk-mp135-v01-opteemin login:`，fb0 非零 6400（仅 prompt）。rootfs sha 更新见包 SHA256SUMS。

## 7. V10 串口悬空启动修复（2026-12-19）

- 症状：MP13xSIP V10 不接 3 针串口无法启动；接上未连电脑的串口适配器可启动。
- 根因：UART4_RX（PD8）在所有阶段 DTB 中为 `bias-disable` 悬空；U-Boot 2023.10
  `abortboot_single_key()` 在 `bootdelay=0` 时仍执行一次 `tstc()`，噪声置位 RXNE
  被误判为按键，跳过 `bootcmd` 停在 U-Boot CLI（默认 `silent=1` 无日志/黑屏）。
- 修复：U-Boot 与内核 DTB 的 `uart4-0`/`uart4-idle-0` pins2 改 `bias-pull-up`；
  U-Boot `common/autoboot.c` 在 `bootdelay<=0` 时跳过 `tstc()`，且 `bootdelay<=0`
  直启动期间用 `disable_ctrlc(1)` 屏蔽 bootcmd 阶段的 Ctrl-C 输入轮询。
- 验证最快路径：SSH 推送候选 FIP/DTB 到板端 → 直接写 fip-a/fip-b 分区与 bootfs
  `/stm32mp135f-mp13xsip-v10-dmaprio.dtb` → 复位时通过串口注入噪声/`^C` 压力启动 →
  SSH 回读 `/sys/kernel/debug/pinctrl/.../pinconf-pins` 应显示 PD8 `pull up` 且
  `/dev/v10-dashboard-ready` 正常生成。
- 源码同步：layer `recipes-bsp/board-dts/mp13xsip-v10-adc/stm32mp13-test-pinctrl.dtsi`、
  `u-boot.dts`、`recipes-bsp/u-boot/files/0003-v10-uart4-rx-pullup-autoboot.patch` +
  bbappend；服务器工作树 U-Boot/内核的 `stm32mp13-test-pinctrl.dtsi` 必须同步。


- 多屏/单 rootfs（2026-12-19）：现有 J8 FPC50 无屏 ID，不能自动识别；采用同一 rootfs
  + 每屏 DTB。DTB `/chosen` 带 `v10,panel-flip-x/y`、`v10,panel-invert-x/y`；
  `v10-early-init` 读 DTB 生成 `/etc/v10-panel-flip`（含 FLIP/INVERT/GK 行）并导出
  `GK_*`；service 用 `EnvironmentFile=-/etc/v10-panel-flip`；`v10-dashboard-run`
  优先继承 env 否则读该文件；7in=0/1/0/1，5in=0/0/0/0。7"/5" rootfs 完全相同。

- 多屏实板/供电（2026-12-19）：5" HE050NA-01F（800×480，50P FPC）用 5" 包实板
  验证正常（profile 全 0，fb0 800×480，logo 0.83s / dashboard 0.89s）。J8 FPC50
  无屏 ID/EEPROM/EDID，不能自动识别屏型；rootfs 已统一，只有 bootfs DTB 不同，
  换屏需换 bootfs DTB（或烧对应屏完整包）。供电注意：5V 0.7A 在背光升压点亮时
  会掉到约 2.7V，整板欠压导致 eMMC/ext4 读错、画面花白、PID1 停在 v10-early-init；
  5V 1A 正常（建议 ≥1A、最好 2A）。点亮后背光默认 brightness=2/10（PWM 22/255
  ≈8.6%，内核 DTB 仍 default-brightness-level=0 防闪屏），降低背光功耗。

- 启动二次提速（2026-12-19，仅 rootfs 用户态，FIP/bootfs 未动）：
  `v10-bootanim` 6 帧 VSYNC + 5ms hold；`v10-early-init` 内置 dashboard 监管
  child（外部 v10-dashboard-run 保留回退）；`mp13-dashboard` fb_open 跳过
  VSYNC 探测等待、1 步 50% 淡出、单次 /proc 扫描、BRIGHT 2/10。
  5" 实板实测 `/dev/v10-logo-done 0.69s`、`/dev/v10-dashboard-ready 0.74s`
  （原 0.83/0.89）；reset→kernel 约 1.60s，reset→dashboard 约 2.34s。
  注意：U-Boot `bootcmd` 改 raw `mmc read` 的 FIP 试验未通过启动验证，已恢复原 FIP，
  不要用局部 TSV 重新烧录（会重建 GPT 丢分区）；必须用完整 FlashLayout 全量包。
  多屏：J8 无屏 ID，无法自动识别；rootfs 只有一个，仅按屏选 bootfs DTB。

- 统一时序 + LTDC 硬件翻转（2026-12-19 最终，7"/5" 均实板通过）：
  5" 公共时序（33.333MHz / HSW36 / HFP180 / HBP40 / VSW13 / VFP22 / VBP10）
  同时兼容 7" 大屏和 5" HE050NA-01F，7"/5" DTB 时序已统一。
  内核补丁 `0006-v10-ltdc-panel-hardware-rotation.patch` 在 `ltdc_load()` 读取
  `/chosen/v10,ltdc-rotation`（0x01/0x11/0x21/0x31），`ltdc_plane_update()` 将其
  X/Y 反射位与 DRM plane rotation 组合后写 LTDC 硬件：7"=0x21（REFLECT_Y）、
  5"=0x01（ROTATE_0）。DTB `panel-flip-x/y` 统一为 0（应用全部按正方向绘制，
  rootfs 未改），只保留 `v10,panel-invert-y`（7"=1，5"=0）控制触摸。
  dmesg 应见 `[drm] panel hardware rotation 0x21`（7"）或 `0x1`（5"）。
  实板结果：两屏方向/颜色/触摸正常，logo 0.69 s / dashboard 0.74 s 不变；
  rootfs SHA256 仍为 `6d964f82…`，换屏只需替换 bootfs DTB。
  服务器 `layers/meta-mp135` 与 `workspace/sources/linux-stm32mp` 均已同步
  （ltdc.c/h md5 3e95ddb7… / 8d1e6213…）。手工增量编内核时必须带
  `LOCALVERSION=-ga6d3e9cd96b6-dirty` 保持模块 ABI 版本串一致，
  命令示例：`make -C <LOCAL_WORK_DIR>/v10-kernel-fast-src O=<LOCAL_WORK_DIR>/v10-kernel-fast-build ARCH=arm
  CROSS_COMPILE=arm-ostl-linux-gnueabi- LOCALVERSION=-ga6d3e9cd96b6-dirty
  LOADADDR=0xC2000040 LZ4=lz4c -j48 uImage`（否则 Image Name 变成 Linux-6.6.129）。
  最终包已更新 bootfs（uImage MD5 `702df151…`；7" DTB MD5 `daf9f35f…`，
  5" DTB MD5 `8888a3b9…`）；7" tar `6a4860d0…`，5" tar `f58b623a…`，
  layer tar `36beaad0…`，报告 `V10_DEMO_OPTIMIZATION_REPORT_20261219.md`。

- 前端双网口仪表盘显示修复（2026-12-19）：`mp13-dashboard` 原只读 end0，
  接 end1 时显示 `?` 且速率固定 1000；改为自动选择 carrier UP 的 end0/end1
  （end0 优先，仅 end1 UP 时选 end1），标题动态 `NET / END0|END1 / 03`，
  MAC/IP/ARP/RX/TX 跟随活动口（end0=10.0.0.101，end1=10.0.1.102），速率改读
  `/sys/class/net/<if>/speed` 真实值且仅在 carrier UP 时查询并缓存 3 s。
  实板验证 end1 + 100M 交换机显示 `NET / END1 / 03 / 100 Mb/s / LINK UP /
  10.0.1.102` 正常。千兆配置未改：ethtool end1 Supported/Advertised 含
  1000baseT/Full，eth1ck_k/eth2ck_k=125MHz，PHY A003=0x20F8。该修复更新统一
  rootfs 为 SHA256 `b0b7ea31…`；新 tar：7in `d83bda4c…`，5in `c5b9077c…`，
  layer `76c7c2ec…`；最终报告/README 已更新。

- 参考 demoopt7-ltdc-v2 在线换屏 lcd-sync（2026-12-21 已实板验证）：仅采用其
  `/etc/lcd.conf` + `lcd-sync` 思路并适配我们已验证统一时序 DTB：
  `/usr/share/v10-panel/panel-5.dtb`（sha 991c4883…）与 `panel-7.dtb`
  （sha 157ceafe…）；`lcd-sync [5|7|auto]` 校验 SHA256SUMS 后挂载 bootfs
    （by-partlabel/bootfs，回退 mmcblk0p6）原子替换 dmaprio.dtb；`LCD_SIZE=auto`
  默认不改；lcd-sync.path 监听配置、lcd-stop.service 关机前同步。
  实板 `lcd-sync 5` -> 991c4883…，`lcd-sync 7` -> 157ceafe…，`auto` 不改动。
  未采用 v2 的用户态 lcd-init DRM 主控、0x31/0x11 旧旋转/旧双时序、双口 DHCP
  （仍固定 10.0.0.101/10.0.1.102）、写 uboot-env 的 preboot LED。
  最终 rootfs sha `a72772b5…`，7in tar `38c5f085…`，5in tar `169609f7…`，
  layer tar `e01c946e…`。板端 end0 直连 PC 实测 1000Mb/s Full（PC <PC_IFACE>
  也是 1000Mb/s Full、对端宣告 1000baseT/Full）；若 PC 无 IPv4 可用 IPv6
  link-local 访问板子（end0 MAC 5a:d7:bd:74:04:6a -> fe80::58d7:bdff:fe74:46a%<PC_IFACE>）。
