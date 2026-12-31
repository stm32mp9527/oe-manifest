#!/usr/bin/env bash
# Collect a self-contained V10 flash release directory from the bitbake deploy
# artifacts (usable directly by STM32CubeProgrammer; no manual borrowing of old
# programmer files). Prints the release directory path on stdout.
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "$SCRIPT_DIR/env.sh"
check_machine >/dev/null 2>&1 || true
[ -n "${ACTUAL_MACHINE:-}" ] || { echo "ERROR: MACHINE not configured in $BUILD_DIR/conf/local.conf" >&2; exit 1; }
IMG_DIR="$BUILD_DIR/tmp-glibc/deploy/images/$ACTUAL_MACHINE"
[ -d "$IMG_DIR" ] || { echo "ERROR: deploy images dir missing: $IMG_DIR (run build.sh --image first)" >&2; exit 1; }
[ "$ACTUAL_MACHINE" = "mp13xsip-v10-adc" ] || { echo "ERROR: V10 release packaging expects MACHINE=mp13xsip-v10-adc (got $ACTUAL_MACHINE)" >&2; exit 1; }

find_latest() { # pattern
  ls -t $1 2>/dev/null | head -n 1
}
ROOTFS_LINK="$IMG_DIR/shuhe-test-image-core-openstlinux-weston-$ACTUAL_MACHINE.splitted-rootfs.ext4"
BOOTFS_LINK="$IMG_DIR/shuhe-test-image-core-openstlinux-weston-$ACTUAL_MACHINE.splitted-bootfs.ext4"
VENDORFS_LINK="$IMG_DIR/shuhe-test-image-core-openstlinux-weston-$ACTUAL_MACHINE.splitted-vendorfs.ext4"
USERFS_LINK="$IMG_DIR/shuhe-test-image-core-openstlinux-weston-$ACTUAL_MACHINE.splitted-userfs.ext4"
for f in "$ROOTFS_LINK" "$BOOTFS_LINK" "$VENDORFS_LINK" "$USERFS_LINK"; do
  [ -e "$f" ] || { echo "ERROR: missing image $f (build shuhe-test-image-core first)" >&2; exit 1; }
done

TFA_DIR="$IMG_DIR/arm-trusted-firmware"
FIP_DIR="$IMG_DIR/fip"
TFA_USB="tf-a-stm32mp135f-$ACTUAL_MACHINE-optee-programmer-usb.stm32"
TFA_EMMC="tf-a-stm32mp135f-$ACTUAL_MACHINE-optee-emmc.stm32"
FIP_USB="fip-stm32mp135f-$ACTUAL_MACHINE-optee-programmer-usb.bin"
FIP_EMMC="fip-stm32mp135f-$ACTUAL_MACHINE-optee-emmc.bin"
for f in "$TFA_DIR/$TFA_USB" "$TFA_DIR/$TFA_EMMC" "$TFA_DIR/metadata.bin" "$FIP_DIR/$FIP_USB" "$FIP_DIR/$FIP_EMMC"; do
  [ -s "$f" ] || { echo "ERROR: missing firmware artifact $f" >&2; exit 1; }
done

STAMP="$(date +%Y%m%d-%H%M%S)"
REL_ROOT="${RELEASE_OUT_DIR:-$BUILD_DIR/tmp-glibc/deploy/release}"
REL_DIR="$REL_ROOT/mp13xsip-v10-lvglsharp-release-$STAMP"
rm -rf "$REL_DIR"
mkdir -p "$REL_DIR/arm-trusted-firmware" "$REL_DIR/fip"
# Resolve symlinks when copying
cp -L "$TFA_DIR/$TFA_USB" "$TFA_DIR/$TFA_EMMC" "$TFA_DIR/metadata.bin" "$REL_DIR/arm-trusted-firmware/"
cp -L "$FIP_DIR/$FIP_USB" "$FIP_DIR/$FIP_EMMC" "$REL_DIR/fip/"
cp -L "$FIP_DIR/$FIP_EMMC" "$REL_DIR/fip/fip-stm32mp135f-$ACTUAL_MACHINE-optee-emmc-b.bin"
cp -L "$BOOTFS_LINK" "$REL_DIR/bootfs.ext4"
cp -L "$VENDORFS_LINK" "$REL_DIR/vendorfs.ext4"
cp -L "$ROOTFS_LINK" "$REL_DIR/rootfs.ext4"
cp -L "$USERFS_LINK" "$REL_DIR/userfs.ext4"

TSV="FlashLayout_emmc_v10-lvglsharp-release.tsv"
cat > "$REL_DIR/$TSV" <<TSVEOF
#Opt	Id	Name	Type	IP	Offset	Binary
-	0x01	fsbl-boot	Binary	none	0x0	arm-trusted-firmware/$TFA_USB
-	0x03	fip-boot	FIP	none	0x0	fip/$FIP_USB
P	0x04	fsbl1	Binary	mmc1	boot1	arm-trusted-firmware/$TFA_EMMC
P	0x05	fsbl2	Binary	mmc1	boot2	arm-trusted-firmware/$TFA_EMMC
PD	0x06	metadata1	FWU_MDATA	mmc1	0x00080000	arm-trusted-firmware/metadata.bin
PD	0x07	metadata2	FWU_MDATA	mmc1	0x00100000	arm-trusted-firmware/metadata.bin
P	0x08	fip-a	FIP	mmc1	0x00180000	fip/$FIP_EMMC
P	0x09	fip-b	FIP	mmc1	0x00580000	fip/fip-stm32mp135f-$ACTUAL_MACHINE-optee-emmc-b.bin
PED	0x0A	u-boot-env	ENV	mmc1	0x00980000	none
P	0x10	bootfs	System	mmc1	0x00A00000	bootfs.ext4
P	0x11	vendorfs	FileSystem	mmc1	0x04A00000	vendorfs.ext4
P	0x12	rootfs	FileSystem	mmc1	0x05A00000	rootfs.ext4
P	0x13	userfs	FileSystem	mmc1	0xC5A00000	userfs.ext4
TSVEOF

cat > "$REL_DIR/README-V10-RELEASE.md" <<RELEOF
# MP13xSIP V10 LVGLSharp demo release ($STAMP)

Target: MACHINE=$ACTUAL_MACHINE, image=shuhe-test-image-core.
Flash only with \`$TSV\` (STM32CubeProgrammer binary path = this directory).

Boot chain: kernel \`init=/usr/bin/v10-early-init\` -> backlight brightness=2 ->
bootanim + single early dashboard supervisor -> systemd. \`mp13-dashboard.service\`
and \`lvglsharp-demo.service\` are NOT enabled at boot; the dashboard
\`06 LVGLSharp\` button starts the .NET 10 app via systemd and the app exit button
returns to the dashboard.

Demos included: 01 MUSIC (PWM DAC + demo_chime.wav), 02 TERMINAL, 03 VIDEO
(generated video.rgb565 + video.wav), 04 SCOPE (PF12 ADC module, 2026-12-22
baseline), 05 SDR (shortwave 5-15 MHz, 5 MS/s + adc_capture), 06 LVGLSharp .NET 10.

Demo media are generated at build time and are legally redistributable
(sine-chime WAV + geometric RGB565 clip); no third-party music/video is included.
Third-party font/runtime/library license texts and notices are installed in
/opt/lvglsharp-demo/licenses/ and /opt/lvglsharp-demo/THIRD-PARTY-NOTICES.md.
RELEOF

( cd "$REL_DIR" && find . -type f ! -name SHA256SUMS -printf '%P\n' | sort | xargs sha256sum > SHA256SUMS )
echo "$REL_DIR"
