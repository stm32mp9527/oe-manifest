# shuhe-gk-mp135-fastboot

GK MP135 V01（opteemin）快速启动 / Logo / 串口板测 / HDMI 实验室记录。
正文见 `SKILL.md`；所有环境相关路径、主机别名、串口设备、网卡/IP 均以占位符
（`<ROOT>`/`<BUILD_HOST>`/`<SERIAL_DEV>`/`<PC_IP>` 等）表示，按实际环境替换，
不依赖某台个人电脑的绝对路径或临时文件。

> 状态提示：内容基于实验室 2026-12 的 GK bring-up 记录；动手前先在当前板上核对
> 版本、分区与配置。GK 当前无硬件可供本仓库持续验证。

相关：
- 板级层 `layers/meta-mp135`（由 LVGLSharp skill 的 `install-layer.sh` 从模板落地）
- 一般部署/板卡适配：`../shuhe-ostl-deploy/SKILL.md`
