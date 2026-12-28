# shuhe-ostl-build — 全新工作区全量编译（-test 基线）

本目录是 manifest 仓库（`oe-manifest`, 分支 `shuhe-dev`）里的 build skill 入口，
随 `repo init` / `repo sync` 分发到所有工作区。

## 用途

从**全新空目录**开始，使用标准流程：

1. `repo init -u https://github.com/stm32mp9527/oe-manifest.git -b shuhe-dev -m default.xml`
2. `repo sync`
3. `source layers/meta-st/scripts/envsetup.sh`
   （DISTRO=`openstlinux-weston`，MACHINE=`stm32mp13-disco-test`）
4. 只向 `build-openstlinuxweston-stm32mp13-disco-test/conf/local.conf` 追加小配置
   （`DL_DIR` / `SSTATE_DIR` 等）
5. `bitbake shuhe-test-image-core`

**注意：这不是自建层流程**，不要复制 `layers/meta-mp135`；也不是 V10 的
`build-container`。

## 安装

已有 repo sync 的机器上：

```sh
cd <ROOT>
sh .repo/manifests/agents/setup.sh
```

之后可在 `.repo/manifests/agents/skills_core/shuhe-ostl-build/` 找到
`SKILL.md`（软链接到本目录），OpenCode 全局 skill 也会更新为
`shuhe-ostl-build`。

## 正文

- `SKILL.md`：完整流程、命令、产物路径、常见问题。
- `../Howto_cn.md`：标准 repo + envsetup 原始说明。
- `<ROOT>/layers/meta-st/meta-st-stm32mp/docs/shuhe-skill/templates/local.conf.shuhe`：
  可追加到 `local.conf` 的完整小配置模板。
