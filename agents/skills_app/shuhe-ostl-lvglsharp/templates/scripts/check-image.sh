#!/usr/bin/env bash
# Offline acceptance checks for the V10 full image / release flash package.
# Usage: ./check-image.sh [release_dir]
# With no argument: pick the newest release dir from package-release.sh output
# location, or fall back to the raw deploy images directory.
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "$SCRIPT_DIR/env.sh"
[ -n "${ACTUAL_MACHINE:-}" ] || { echo "ERROR: MACHINE not configured in $BUILD_DIR/conf/local.conf" >&2; exit 1; }
[ "$ACTUAL_MACHINE" = "mp13xsip-v10-adc" ] || { echo "ERROR: this check targets mp13xsip-v10-adc (got $ACTUAL_MACHINE)" >&2; exit 1; }
command -v debugfs >/dev/null 2>&1 || { echo "ERROR: debugfs not found (install e2fsprogs)" >&2; exit 1; }

RELEASE_DIR="${1:-${RELEASE_DIR:-}}"
if [ -z "$RELEASE_DIR" ]; then
  RELEASE_DIR="$(ls -dt "$BUILD_DIR"/tmp-glibc/deploy/release/mp13xsip-v10-lvglsharp-release-* 2>/dev/null | head -n 1 || true)"
fi
if [ -n "$RELEASE_DIR" ]; then
  [ -f "$RELEASE_DIR/rootfs.ext4" ] || { echo "ERROR: release dir $RELEASE_DIR has no rootfs.ext4" >&2; exit 1; }
  ROOTFS="$RELEASE_DIR/rootfs.ext4"
  BOOTFS="$RELEASE_DIR/bootfs.ext4"
  TSV="$(ls "$RELEASE_DIR"/FlashLayout_*.tsv 2>/dev/null | head -n 1)"
  PKG_ROOT="$RELEASE_DIR"
else
  IMG_DIR="$BUILD_DIR/tmp-glibc/deploy/images/$ACTUAL_MACHINE"
  ROOTFS="$IMG_DIR/shuhe-test-image-core-openstlinux-weston-$ACTUAL_MACHINE.splitted-rootfs.ext4"
  BOOTFS="$IMG_DIR/shuhe-test-image-core-openstlinux-weston-$ACTUAL_MACHINE.splitted-bootfs.ext4"
  TSV="$(ls "$IMG_DIR"/flashlayout_shuhe-test-image-core/optee*/FlashLayout_emmc_*.tsv 2>/dev/null | head -n 1 || true)"
  PKG_ROOT="$IMG_DIR"
fi
[ -e "$ROOTFS" ] || { echo "ERROR: rootfs not found: $ROOTFS" >&2; exit 1; }
[ -e "$BOOTFS" ] || { echo "ERROR: bootfs not found: $BOOTFS" >&2; exit 1; }

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
FAIL=0
pass() { echo "  [ok] $*"; }
fail() { echo "  [FAIL] $*" >&2; FAIL=1; }

root_stat() { debugfs -R "stat $1" "$ROOTFS" 2>/dev/null | grep -q '^Inode:'; }
root_must_have() {
  if root_stat "$1"; then pass "rootfs: $1"; else fail "rootfs missing $1"; fi
}
root_must_not_have() {
  if root_stat "$1"; then fail "rootfs should not contain $1"; else pass "rootfs clean: $1 absent"; fi
}
root_ls_wants() { debugfs -R "ls $1" "$ROOTFS" 2>/dev/null || true; }

echo "== rootfs content checks"
for p in \
  /usr/bin/v10-early-init /usr/bin/v10-dashboard-stop /usr/bin/v10-dashboard-resume \
  /usr/bin/v10-dashboard-run /usr/bin/mp13-dashboard /usr/bin/v10-bootanim \
  /usr/bin/mp13-term /usr/bin/mp13-logo /usr/bin/mp13-video /usr/bin/gk-sdr-radio \
  /usr/bin/lcd-sync /usr/bin/aplay \
  /opt/lvglsharp-demo/lvglsharp-demo /opt/lvglsharp-demo/assets/fonts/NotoSansSC-Regular.otf \
  /opt/lvglsharp-demo/THIRD-PARTY-NOTICES.md \
  /opt/lvglsharp-demo/licenses/LVGLSharp-MIT.txt \
  /opt/lvglsharp-demo/licenses/LVGL-MIT.txt \
  /opt/lvglsharp-demo/licenses/NotoSansSC-OFL.txt \
  /opt/lvglsharp-demo/licenses/SixLabors-LICENSE.txt \
  /opt/lvglsharp-demo/licenses/Apache-2.0.txt \
  /opt/lvglsharp-demo/licenses/dotnet-LICENSE.txt \
  /opt/lvglsharp-demo/licenses/dotnet-THIRD-PARTY-NOTICES.txt \
  /opt/lvglsharp-demo/licenses/font8x8-PUBLIC-DOMAIN.txt \
  /opt/lvglsharp-demo/licenses/GPL-2.0.txt \
  /root/mp13-terminal.sh /root/mp13-sdr-once.sh /root/adc/use-5ms.sh \
  /root/pwm-dac-load.sh /root/pwm_wav_loop.sh /root/pwm_wav_loop_stop.sh \
  /root/pwm_mp3_loop.sh /root/pwm_mp3_loop_stop.sh /root/mp13-video-play.sh \
  /root/demo_chime.wav /root/video.wav /root/video.rgb565 \
  /root/mp135_pf12_wave_smp.ko /root/adc/mp135_adc_stream_5ms.ko \
  /root/adc/adc_capture /root/snd-pwm-dac.ko \
  /etc/v10-panel-flip /etc/lcd.conf \
  /etc/systemd/system/mp13-dashboard.service \
  /usr/lib/systemd/system/lvglsharp-demo.service; do
  root_must_have "$p"
done
for p in /root/juebieshu.wav /root/duanfa.mp3 /root/dotnet-demo /root/dotnet-demo-play.sh; do
  root_must_not_have "$p"
done

echo "== systemd default enable checks"
BASIC="$(root_ls_wants /etc/systemd/system/basic.target.wants)"
MULTI="$(root_ls_wants /etc/systemd/system/multi-user.target.wants)"
TIMERS="$(root_ls_wants /etc/systemd/system/timers.target.wants)"
echo "$BASIC" | grep -q 'mp135-pf12-adc.service' && pass "basic.target.wants has mp135-pf12-adc.service" || fail "basic.target.wants missing mp135-pf12-adc.service"
echo "$BASIC" | grep -q 'mp13-dashboard.service' && fail "basic.target.wants must NOT enable mp13-dashboard.service (early-init owns dashboard)" || pass "mp13-dashboard.service not enabled at boot"
echo "$MULTI" | grep -q 'lvglsharp-demo.service' && fail "multi-user.target.wants must NOT enable lvglsharp-demo.service (dashboard 06 starts it)" || pass "lvglsharp-demo.service not enabled at boot"
echo "$TIMERS" | grep -q 'time-sync.timer' && pass "time-sync.timer enabled" || fail "time-sync.timer missing"

echo "== bootfs/extlinux checks"
EXTLINUX="$(debugfs -R 'cat /extlinux/extlinux.conf' "$BOOTFS" 2>/dev/null || true)"
echo "$EXTLINUX" | grep -q 'init=/usr/bin/v10-early-init' && pass "extlinux.conf init=/usr/bin/v10-early-init" || fail "extlinux.conf missing init=/usr/bin/v10-early-init"
echo "$EXTLINUX" | grep -q 'gk-early-init' && fail "extlinux.conf still contains gk-early-init" || pass "extlinux.conf has no gk-early-init"
[ -s "$BOOTFS" ] || fail "empty bootfs"
debugfs -R 'stat /stm32mp135f-mp13xsip-v10-adc.dtb' "$BOOTFS" 2>/dev/null | grep -q '^Inode:' && pass "bootfs DTB present" || fail "bootfs DTB missing"
if command -v dtc >/dev/null 2>&1; then
  debugfs -R "dump /stm32mp135f-mp13xsip-v10-adc.dtb $TMP/boot.dtb" "$BOOTFS" >/dev/null 2>&1 || true
  if [ -s "$TMP/boot.dtb" ]; then
    dtc -I dtb -O dts "$TMP/boot.dtb" > "$TMP/boot.dts" 2>/dev/null || true
    if grep -q 'v10,ltdc-rotation = <0x01>' "$TMP/boot.dts"; then
      pass "bootfs DTB default panel profile = 5in (rotation 0x01)"
    else
      fail "bootfs DTB default panel profile is not 5in (rotation 0x01); current small screen will be rotated"
    fi
    if grep -q 'shuhe,channels = <0x05>' "$TMP/boot.dts" && \
       grep -q 'shuhe,scope-channel = <0x06>' "$TMP/boot.dts"; then
      pass "bootfs DTB ADC5 SDR/SCOPE profile (channels=5, scope-channel=6)"
    else
      fail "bootfs DTB missing restored ADC5 SDR/SCOPE properties (channels=5, scope-channel=6)"
    fi
  else
    fail "cannot dump bootfs DTB for panel profile check"
  fi
fi

echo "== restored SDR/SCOPE panel asset checks"
for _panel in panel-5.dtb:1d93a8c79ed17d4e0ee921ec6675808560d67d9d086a20ef7de677f53af26da4 \
               panel-7.dtb:a820df60230e3470f4b3a32e84076b56eb1b0b8f1b4c9674c6e617b6394da4e1; do
  _name="${_panel%%:*}"
  _want="${_panel##*:}"
  _out="$TMP/$_name"
  if debugfs -R "dump /usr/share/v10-panel/$_name $_out" "$ROOTFS" >/dev/null 2>&1 && [ -s "$_out" ]; then
    _got="$(sha256sum "$_out" | awk '{print $1}')"
    if [ "$_got" = "$_want" ]; then
      pass "rootfs panel asset $_name matches 2026-12-22 baseline"
    else
      fail "rootfs panel asset $_name hash mismatch (got $_got, want $_want)"
    fi
  else
    fail "cannot dump rootfs panel asset $_name"
  fi
done

echo "== module/kernel vermagic checks"
root_must_have "/lib/modules"
for p in /root/mp135_pf12_wave_smp.ko /root/adc/mp135_adc_stream_5ms.ko /root/snd-pwm-dac.ko; do
  out="$TMP/$(basename "$p")"
  debugfs -R "dump $p $out" "$ROOTFS" >/dev/null 2>&1 || { fail "cannot dump $p"; continue; }
  vm="$(strings "$out" | sed -n 's/^vermagic=\([^ ]*\).*/\1/p' | head -n 1 || true)"
  [ -n "$vm" ] && pass "$p vermagic=$vm" || fail "$p missing vermagic"
  printf '%s\n' "$vm" >> "$TMP/vermagics"
  if command -v readelf >/dev/null 2>&1; then
    if readelf -S "$out" 2>/dev/null | grep -q '\.symtab'; then
      pass "$p has .symtab (loadable)"
    else
      fail "$p stripped (.symtab missing; kernel rejects 'module has no symbols')"
    fi
  fi
done
if [ "$(sort -u "$TMP/vermagics" 2>/dev/null | wc -l)" = "1" ]; then pass "all demo modules share same vermagic"; else fail "demo module vermagic mismatch"; fi

echo "== dashboard / OP-TEE regression checks"
debugfs -R "dump /usr/bin/mp13-dashboard $TMP/dash" "$ROOTFS" >/dev/null 2>&1 || fail "cannot dump mp13-dashboard"
strings "$TMP/dash" 2>/dev/null | grep -q '06  LVGLSharp' && pass "dashboard has 06 LVGLSharp entry" || fail "dashboard missing 06 LVGLSharp entry"
strings "$TMP/dash" 2>/dev/null | grep -q 'juebieshu' && fail "dashboard still references old juebieshu.wav" || pass "dashboard uses redistributable demo audio"
# SDR/SCOPE baseline: shortwave 5-15 MHz (2026-12-24 shortwave version), not the
# older 0.1-1.7 MHz medium-wave build. No third-party receiver brand in UI.
debugfs -R "dump /usr/bin/gk-sdr-radio $TMP/sdr" "$ROOTFS" >/dev/null 2>&1 || fail "cannot dump gk-sdr-radio"
if strings "$TMP/sdr" 2>/dev/null | grep -q 'SW 5-15 MHz'; then
  pass "SDR is shortwave 5-15 MHz baseline"
else
  fail "SDR is not the shortwave 5-15 MHz baseline"
fi
if strings "$TMP/sdr" 2>/dev/null | grep -qE '2000OK|SPECTRUM  0\.1 - 1\.7 MHz'; then
  fail "SDR still contains old medium-wave UI or third-party brand string"
else
  pass "SDR UI is brand-neutral shortwave"
fi
# Licensing/notice audit: Noto font OFL, SixLabors (transitive Apache-2.0),
# LVGLSharp/LVGL MIT, .NET MIT/third-party notices, public-domain font8x8,
# project GPL-2.0 sources.
for _l in NotoSansSC-OFL.txt SixLabors-LICENSE.txt Apache-2.0.txt LVGLSharp-MIT.txt LVGL-MIT.txt dotnet-LICENSE.txt dotnet-THIRD-PARTY-NOTICES.txt font8x8-PUBLIC-DOMAIN.txt GPL-2.0.txt; do
  if root_stat "/opt/lvglsharp-demo/licenses/$_l"; then pass "license notice present: $_l"; else fail "missing license notice: $_l"; fi
done
for fip in "$PKG_ROOT"/fip/*.bin; do
  [ -e "$fip" ] || continue
  strings "$fip" > "$TMP/fip_strings.txt" 2>/dev/null || true
  if grep -q 'OP-TEE version' "$TMP/fip_strings.txt"; then
    pass "OP-TEE logs/config present in $(basename "$fip")"
  else
    fail "$(basename "$fip") missing default OP-TEE config (BL32 could hang)"
  fi
done

echo "== dashboard referenced file checks"
strings "$TMP/dash" 2>/dev/null | grep -oE '/(root|usr/bin|opt/lvglsharp-demo)/[A-Za-z0-9_./-]+' | sort -u > "$TMP/dash_paths.txt" || true
while IFS= read -r p; do
  case "$p" in
    *.log|*/tmp/*) continue;;
  esac
  if root_stat "$p"; then pass "dashboard ref exists: $p"; else fail "dashboard references missing rootfs path: $p"; fi
done < "$TMP/dash_paths.txt"

echo "== FlashLayout TSV checks"
if [ -n "$TSV" ] && [ -f "$TSV" ]; then
  if grep -q 'gk-early-init' "$TSV"; then fail "TSV contains gk-early-init"; fi
  for id in 0x01 0x03 0x04 0x05 0x08 0x10 0x12; do
    grep -qE "[[:space:]]$id[[:space:]]" "$TSV" && pass "TSV has $id" || fail "TSV missing phase $id"
  done
  while IFS=$'\t' read -r opt id name type ip off bin; do
    case "$opt" in ''|'#'*) continue;; esac
    [ "$bin" = "none" ] && continue
    if [ -s "$PKG_ROOT/$bin" ]; then pass "TSV $id -> $bin"; else fail "TSV $id references missing/empty $bin"; fi
  done < "$TSV"
  grep -qE '0x01.*programmer-usb.*stm32' "$TSV" && pass "TSV 0x01 uses USB programmer TF-A" || fail "TSV 0x01 is not USB programmer TF-A"
  grep -qE '0x03.*fip-boot.*FIP' "$TSV" && pass "TSV 0x03 has programmer FIP" || fail "TSV 0x03 programmer FIP missing"
  grep -qE '0x09[[:space:]].*fip-b' "$TSV" && pass "TSV includes FIP-B fallback slot" || fail "TSV missing FIP-B slot"
else
  fail "no FlashLayout TSV found"
fi

if [ "$FAIL" = "0" ]; then
  echo "IMAGE_CHECK_PASS rootfs=$ROOTFS"
else
  echo "IMAGE_CHECK_FAIL" >&2
  exit 1
fi
