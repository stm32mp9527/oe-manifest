# board-dts —— 每块板一个自包含目录

## 约定

```
board-dts/<machine>/
├── kernel.dts            # 内核 DTB（自包含，无 #include）
├── u-boot.dts            # U-Boot DTB（自包含）
├── tf-a.dts              # TF-A BL2 DTS（源码形态，include 官方 dtsi）
├── tf-a-fw-config.dts    # DDR_SIZE / MCE 配置
├── ddr.dtsi              # DDR 时序参数（TF-A 用）
├── optee.dts             # OP-TEE 内嵌 DT（自包含）
├── kernel.cfg            # 内核配置片段（或全量 .config）
└── uboot.cfg             # U-Boot defconfig 片段
```

- **每个目录只属于一块板**，不跨板共用 dtsi。
- `kernel.dts` / `u-boot.dts` / `optee.dts` 是从已调通的 dtb 反编译出来的
  扁平设备树，自包含、改起来直观，也不会被别的板子误 include。
- `tf-a.dts` 保留源码形态（`#include "stm32mp135.dtsi"` 等官方 dtsi），
  只把 DDR 参数换成板目录里的 `<dts>-ddr.dtsi`。

## 从已编译 dtb 重新生成扁平 DTS

```bash
dtc -I dtb -O dts -o kernel.dts stm32mp135f-<machine>.dtb
dtc -I dtb -O dts -o u-boot.dts u-boot-stm32mp135f-<machine>-default.dtb
dtc -I dtb -O dts -o optee.dts stm32mp135f-<machine>-optee.dtb
```

生成后把 `model` / `compatible` 改成板名，并删掉 `__symbols__` 节点
（`dtc -O dts` 会带出来，重编时不需要）。

## 新增板子

不要手工复制散文件，用：

```bash
tools/new-board.sh <machine> --from <已知可用的板>
```

它会把 DTS 代号、`compatible` 自动替换成新板，并生成 machine conf。
