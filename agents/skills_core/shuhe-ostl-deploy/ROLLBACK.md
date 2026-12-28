# ROLLBACK — 改动原状与回滚方式(铁律 #5)

> 规则:任何改动落地前,先在此记录"原状 + 回滚方式";改动完成后更新为"当前状态"。
> 历史提交不可改写,回滚一律用新提交(revert / 改回旧值再 commit)。

## 当前架构（2026-12）

- **唯一真相源**：`.repo/manifests/agents/`（`oe-manifest` 仓库 `shuhe-dev` 分支），
  所有 skill 手册、模板、脚本相对工作区根目录存放，不再在仓库根保留 `skill*` stub，
  也不再在 `layers/meta-st/*/docs/` 保留重复副本。
- **安装注册**：`sh .repo/manifests/agents/setup.sh`，自动发现
  `agents/skills_*/*/` 并软链接到用户 agent skills 目录。
- **自研板层**：`layers/meta-mp135` 由
  `agents/skills_app/shuhe-ostl-lvglsharp/templates/scripts/install-layer.sh`
  从 skill 模板落地（干净 clone 不在 `default.xml` 中）。
- **板卡**：V10=`mp13xsip-v10-adc` / `build-container`；
  GK=`gk-mp135-v01-opteemin` / `build-openstlinuxweston-stm32mp13-disco-test`。
- **缓存策略**：只允许通过 `YOCTO_DL_DIR`/`DL_DIR` 复用已有 `downloads`；
  `sstate-cache`、`tmp-glibc`、旧 build 产物、layer 拷贝必须由新构建从头生成。

## 清理记录（可回滚）

| # | 改动 | 原状 | 回滚方式 |
|---|------|------|---------|
| 1 | 删除过时 skill 与文档（`shuhe-ostl-build`、`CUSTOM_MAP.md`、`DOCKER_VM.md`、`TEST_RESULTS.md`） | 随旧 `-test` 基线/个人 VM 交付保留 | `git checkout <old-commit> -- agents/<path>` 后重新提交 |
| 2 | 删除旧 `templates/local.conf.shuhe`、`local.conf.dk`、`machine-variant.tmpl` | 旧 test/DK 基线模板 | 同上 |
| 3 | 统一安装入口为 `agents/setup.sh`；移除根 `skill*` stub 与 `docs/shuhe-skill*` 指针 | 旧 stub 分发 / 层内文档副本 | 从 `oe-manifest` 历史提交取回对应路径 |
| 4 | 将文档/脚本中的个人绝对路径改为 `$HOME`、工作区相对路径或 `<ROOT>/<BUILD>` 占位符 | `/home/<user>/...` 硬编码 | 按需从历史版本恢复（不建议） |
| 5 | 清理 `templates/meta-mp135` 中的 `.bak-*` / `backup-pre-gk-*` 冗余文件 | 板级层快照带历史备份 | 从 `layers/meta-mp135` 当前提交重新生成快照 |

## 日常改动记录模板

```text
日期：
改动文件/命令：
原状（旧值/备份路径）：
验证结果：
回滚命令：
```
