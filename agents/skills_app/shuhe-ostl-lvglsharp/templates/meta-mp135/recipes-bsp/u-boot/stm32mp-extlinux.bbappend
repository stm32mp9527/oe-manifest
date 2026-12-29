# GK fast boot kernel cmdline / extlinux settings.
# TIMEOUT 0: 不再等 1s 菜单（U-Boot 直接加载 kernel）。
# 去掉 initrd：resize-initrd 无必要，rootfs 镜像已按分区大小生成。
# ipv6.disable=1：领导明确不要 IPv6。
# init= 由 machine 的 MP135_EARLY_INIT 决定：V10 用 /usr/bin/v10-early-init，GK 用 /usr/bin/gk-early-init。
UBOOT_EXTLINUX_TIMEOUT = "0"
UBOOT_EXTLINUX_INITRD = ""
# GK 内核 DTB 文件名是 stm32mp135f-gk-mp135-v01.dtb（MP135_DTS），但 U-Boot 的
# board_late_init() 按 DT compatible（st,stm32mp135f-test）把 fdtfile 设成
# stm32mp135f-test.dtb。原 ST 默认 FDTDIR="/" 会按 fdtfile 找 stm32mp135f-test.dtb，
# 而 bootfs 里只有 stm32mp135f-gk-mp135-v01.dtb -> 从新包烧录后会 "Skipping fdtdir"
# 找不到 DTB。这里显式指定 FDT 绝对路径，和现场已验证的 extlinux 写法一致。
UBOOT_EXTLINUX_FDTDIR = ""
UBOOT_EXTLINUX_FDT = "/${MP135_DTS}.dtb"
# 显式写串口 console，避免依赖 extlinux APPEND 里的 ${console}/${baudrate} 环境变量展开。
UBOOT_EXTLINUX_CONSOLE = "console=ttySTM0,115200"
# NB: 不能写 loglevel=0/quiet —— 内核 fbcon 在 console_loglevel <= QUIET(4) 时会主动
# 禁止画 boot logo（drivers/video/fbdev/core/fbcon.c fbcon_init），这正是之前
# U-Boot logo 被清掉后内核也不画 logo 的原因之一。loglevel=5 只保留 warning/error，
# 同时允许 fbcon 画自定义 224 色开机 logo。
# clk_ignore_unused 必须加：U-Boot 用 LTDC+SiI9022 配好 74.25MHz 的 ltdc_px 时钟并保持
# 显示输出，Linux 里屏蔽了 stm_drm（避免 6s 后接管清屏），没有驱动 claim 这个时钟，
# 内核 late_initcall 的 clk_disable_unused 会在 kernel 0.57s 把 ltdc_px 关掉 -> HDMI
# 断信号、物理显示器全黑（fb0 内存里虽然还有 logo 但屏幕无输出）。加 clk_ignore_unused
# 后内核日志为 "clk: Not disabling unused clocks"，ltdc_px 保持 enable，HDMI 持续输出，
# 直到 simpledrm + fbcon 把 Logo 交给内核显示、后续 agetty 显示 login。
UBOOT_EXTLINUX_KERNEL_ARGS:append = " loglevel=5 clk_ignore_unused systemd.show_status=0 cpufreq.default_governor=performance fbcon=nodefer vt.global_cursor_default=0 ipv6.disable=1"
# V10: /usr/bin/v10-early-init (v10-demo-assets); GK: /usr/bin/gk-early-init (gk-fastboot).
UBOOT_EXTLINUX_KERNEL_ARGS:append = "${@' init=' + d.getVar('MP135_EARLY_INIT') if d.getVar('MP135_EARLY_INIT') else ''}"
