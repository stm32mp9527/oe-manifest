---
name: shuhe-ostl-deploy
description: |
  shuhe OpenSTLinux(STM32MP135F 多板型 / meta-mp135)部署/构建/板卡适配手册入口
  (完整版随构建树分发)。触发词:一键部署、shuhe 部署、复刻到新电脑、出个镜像、
  新板子适配、新板建层、meta-mp135、改外设、新增外设、PHY/LCD 调试、本地改 dts、
  烧录包检查。
---

# shuhe-ostl-deploy — 入口 stub(完整手册随 repo sync 分发)

**本文件只是入口,不含手册正文(省 token)。** 完整手册位置:

- 正文:`<ROOT>/layers/meta-st/meta-st-stm32mp/docs/shuhe-skill/SKILL.md`
  (`<ROOT>` = repo sync 根目录,本机为 `/home/ubuntu/work/shuhe`)
- 统一的 agent 入口:`<ROOT>/.repo/manifests/agents/`
  其中 `skills_core/shuhe-ostl-deploy/` 就是本 skill
- 该目录已软链接:`MULTIBOARD_MAP.md` / `CUSTOM_MAP.md` / `HARDWARE_MAP.md` /
  `ROLLBACK.md` / `CUSTOMER_PROMPT.md` / `templates/`
- **新板优先 `layers/meta-mp135`**;建层/微调/烧录包完整性先读 `MULTIBOARD_MAP.md`
- **部署、适配、改 dts、烧录前,必须先读完整手册,并遵守其第 0 节铁律**

**新电脑还没 sync(找不到完整手册)时,先执行:**

```bash
mkdir -p ~/work/shuhe && cd ~/work/shuhe
repo init -u https://github.com/stm32mp9527/oe-manifest.git -b shuhe-dev -m default.xml
repo sync -j8
sh .repo/manifests/agents/setup.sh
```

sync 完成后读上面的完整手册路径,再开始部署。

- 本 stub 的安装/更新方法见同目录 `README.md`,或直接运行 `<ROOT>/.repo/manifests/agents/setup.sh`
- 手册主体改动请改 meta-st-stm32mp 层内文件(本仓库只留 stub,唯一真相源在层里)
