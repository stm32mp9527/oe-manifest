---
name: shuhe-ostl-build
description: |
  STM32MP135 OpenSTLinux 全新工作区全量编译（-test 基线）：
  repo init/sync → skills 安装 → source layers/meta-st/scripts/envsetup.sh
  → 生成 build-openstlinuxweston-stm32mp13-disco-test → 只追加 local.conf 小配置
  → bitbake shuhe-test-image-core。
  触发词: 全量编译、全新目录编译、新环境编译、bitbake shuhe-test-image-core、
  build-openstlinuxweston-stm32mp13-disco-test、envsetup.sh、repo sync。
---

# shuhe-ostl-build — 全新工作区全量编译（-test 基线）

> **这不是自建层流程**：不复制、不启用 `layers/meta-mp135`（GK/V10 自研板层）；
> 也不使用 V10 的 `build-container`。本流程只做标准 `oe-manifest` + `meta-st`
> 层 + `build-openstlinuxweston-stm32mp13-disco-test` 的 `-test` 基线全量编译。

## 0. 规则

1. 所有命令在 Docker 容器里的 `ubuntu` 用户下执行，不要 `sudo`/root；
2. 必须是全新空目录，不同步/覆盖已有 `shuhe` 的本地修改；
3. `repo sync` 后已有 `layers/`，不需要复制 `meta-mp135`；
4. `envsetup.sh` 要用 `source`，不是 `sh`；
5. 只向新 build 的 `conf/local.conf` 追加少量配置（`DL_DIR`/`SSTATE_DIR` 等），
   不要整份复制别人的 `local.conf`/`bblayers.conf`/`site.conf`；
6. `DL_DIR`/`SSTATE_DIR` 可共享；`TMPDIR` 必须用新 build 自己的，不要指向旧 build。

## 1. 登录 + 容器

```sh
ssh shuhe
docker exec -it ubuntu2404 bash -c 'su - ubuntu'
```

检查磁盘和缓存：

```sh
df -h /home/ubuntu/work                       # 建议 >= 60G 空闲
du -sh /home/ubuntu/work/shuhe/build-openstlinuxweston-stm32mp13-disco-test/downloads
du -sh /home/ubuntu/work/shuhe/build-openstlinuxweston-stm32mp13-disco-test/sstate-cache
```

## 2. 全新空目录 + repo

```sh
mkdir -p /home/ubuntu/work/zhou && cd /home/ubuntu/work/zhou
ls -la                                        # 应该是空的

repo init -u https://github.com/stm32mp9527/oe-manifest.git \
          -b shuhe-dev \
          -m default.xml
repo sync -j8
```

如果 `repo init` 卡在 `Downloading Repo source from
https://gerrit.googlesource.com/git-repo` 或报 `Network is unreachable`
（容器不能直连 Google），复用已有 repo 工具（manifest 仍从 GitHub 拉）：

```sh
repo init -u https://github.com/stm32mp9527/oe-manifest.git \
          -b shuhe-dev \
          -m default.xml \
          --repo-url=/home/ubuntu/work/shuhe/.repo/repo \
          --repo-rev=35bbf701d04de5c6a71937279bc3d16f6ce36808 \
          --no-clone-bundle
repo sync -j8
```

同步后确认：

```sh
ls                                          # .repo  layers
ls layers                                   # meta-openembedded meta-st openembedded-core
ls layers/meta-st/scripts/envsetup.sh
ls .repo/manifests                          # Howto_cn.md agents skill* default.xml 等
sh .repo/manifests/agents/setup.sh          # 安装/更新 skills 软链接（幂等）
```

> `layers/meta-mp135` 不在 `default.xml` 里，本次不要复制。

## 3. envsetup 创建 build 目录

```sh
cd /home/ubuntu/work/zhou
source layers/meta-st/scripts/envsetup.sh
```

交互选择：

- DISTRO → `openstlinux-weston`
- MACHINE → `stm32mp13-disco-test`

或者非交互：

```sh
cd /home/ubuntu/work/zhou
DISTRO=openstlinux-weston MACHINE=stm32mp13-disco-test \
  source layers/meta-st/scripts/envsetup.sh
```

成功后会自动进入 `build-openstlinuxweston-stm32mp13-disco-test`，并生成
`conf/bblayers.conf`、`conf/local.conf`、`conf/site.conf`。确认：

```sh
pwd
ls conf
grep -nE '^(MACHINE|DISTRO)' conf/local.conf
grep -n 'meta-mp135\|workspace' conf/bblayers.conf   # 应无输出
```

## 4. 只追加 local.conf 小配置

```sh
cd /home/ubuntu/work/zhou/build-openstlinuxweston-stm32mp13-disco-test

cat >> conf/local.conf <<'EOF'

# 复用已有缓存（换机器请改成实际存在的绝对路径）
DL_DIR = "/home/ubuntu/work/shuhe/build-openstlinuxweston-stm32mp13-disco-test/downloads"
SSTATE_DIR = "/home/ubuntu/work/shuhe/build-openstlinuxweston-stm32mp13-disco-test/sstate-cache"

ACCEPT_EULA_stm32mp13-disco-test = "1"
ERROR_QA:remove = "version-going-backwards"

STM32MP_SOURCE_SELECTION:pn-linux-stm32mp = "github"
STM32MP_SOURCE_SELECTION:pn-optee-os-stm32mp = "github"
STM32MP_SOURCE_SELECTION:pn-tf-a-stm32mp = "github"
STM32MP_SOURCE_SELECTION:pn-u-boot-stm32mp = "github"

IMAGE_INSTALL:append = " dropbear dpkg lrzsz kernel-modules fbset"

TF_A_CONFIG[optee-emmc] = "\
    ${STM32MP_DT_FILES_EMMC},\
    ${TF_A_CONFIG_OPTS_optee} ${TF_A_CONFIG_OPTS_EXTDT} ${TF_A_CONFIG_OPTS_features} ${TF_A_CONFIG_OPTS_fwupdate} STM32MP_EMMC=1 STM32MP_EMMC_BOOT=1,\
    ${TF_A_CONFIG_BASENAME_BIN},\
    ${TF_A_CONFIG_MAKE_TARGET},\
    ${TF_A_CONFIG_DEPLOY_FTYPE} ${TF_A_CONFIG_DEPLOY_EXTRA},\
    ${EXTDT_SUFFIX_EMMC}"
EOF

grep -nE '^(MACHINE|DISTRO|DL_DIR|SSTATE_DIR)' conf/local.conf
```

> `/home/lwg/...` 是 `Howto_cn.md` 里另一台机器的示例路径，本机不可用；
> 先用 `ls -d` 确认真实缓存路径再写。额外软件包参考
> `layers/meta-st/meta-st-stm32mp/docs/shuhe-skill/templates/local.conf.shuhe`。

## 5. 编译

```sh
tmux new -s zhou
cd /home/ubuntu/work/zhou
DISTRO=openstlinux-weston MACHINE=stm32mp13-disco-test \
  source layers/meta-st/scripts/envsetup.sh
pwd      # 应进入 build-openstlinuxweston-stm32mp13-disco-test
bitbake shuhe-test-image-core 2>&1 | tee /tmp/zhou-build-test.log
```

- `Ctrl-B` 然后 `D` 可断开会话；回来 `tmux attach -t zhou`；
- 中断后重跑同一条命令会续编，不要删 `TMPDIR`；
- 首次约 1–3 小时（看缓存命中）。

## 6. 产物

```sh
cd /home/ubuntu/work/zhou
source layers/openembedded-core/oe-init-build-env build-openstlinuxweston-stm32mp13-disco-test
bitbake -e shuhe-test-image-core | grep -E '^(MACHINE|DISTRO|TMPDIR|DL_DIR|SSTATE_DIR)='

TMPDIR_REAL=$(bitbake -e shuhe-test-image-core | sed -n 's/^TMPDIR="\(.*\)"/\1/p')
ls -lh "$TMPDIR_REAL/deploy/images/stm32mp13-disco-test/" | head -40

# 稳定名是软链接 -> 带时间戳真实文件；必须 -L 看真实大小
ls -lhL "$TMPDIR_REAL/deploy/images/stm32mp13-disco-test/"*.ext4 | head -20
readlink -f "$TMPDIR_REAL/deploy/images/stm32mp13-disco-test/"shuhe-test-image-core-*.rootfs.ext4
```

> **不要被 4KB 骗了**：`...rootfs.ext4` / `...splitted-*.ext4` 等稳定名是
> **符号链接**，真实镜像是带时间戳的 `...-<时间>.ext4`。`du -h` 对软链接会显示
> 4.0K（只是链接本身），不是镜像只有 4KB。拷到 Windows/打包给 CubeProgrammer 时
> 要解引用软链接（`cp -L` 或 `tar -h`），否则 TSV 引用到的只是 4KB 链接文件。
> 真实大小：rootfs 约 95–130MB，splitted-rootfs 约 80–100MB，bootfs 约 20MB，
> vendorfs 16MB，userfs 约 1.4MB。
> 打包到 Windows/CubeProgrammer 时用 `cp -L`/`tar -h` 解引用软链接，TSV 与镜像放同一层目录。

重点：

- `shuhe-test-image-core-*.rootfs.ext4`
- `shuhe-test-image-core-*.splitted-{bootfs,rootfs,vendorfs,userfs}.ext4`
- `flashlayout_shuhe-test-image-core/optee/FlashLayout_emmc_stm32mp135f-test-optee.tsv`
- 可选检查 bootfs 非空：
  `debugfs -R "ls -p /" "$TMPDIR_REAL/deploy/images/stm32mp13-disco-test/"shuhe-test-image-core-*.splitted-bootfs-*.ext4 | grep -E 'uImage|dtb|extlinux|initrd'`

## 7. 不要做

- 不要复制/启用 `layers/meta-mp135`（不是本次基线）或 `shuhe` 的 `workspace`；
- 不要用 `build-container`（V10）；
- 不要整份复制别人的 `conf/`，只追加 `local.conf` 小配置；
- 不要删共享 `downloads`/`sstate-cache`，不要动别人的 `build-*`；
- 不要在已有工作区执行 `repo sync --force-sync`、`git clean`、`git reset --hard`。
