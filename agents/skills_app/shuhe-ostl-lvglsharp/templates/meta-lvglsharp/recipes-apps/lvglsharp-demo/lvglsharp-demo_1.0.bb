SUMMARY = "LVGLSharp .NET 10 graphical demo with systemd autostart (STM32MP13 framebuffer)"
DESCRIPTION = "Yocto-compliant self-contained .NET 10 app using LVGLSharp runtime (FrameBuffer) installed in /opt/lvglsharp-demo and started by systemd."
HOMEPAGE = "https://gitee.com/IoTSharp/LVGLSharp"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

SRC_URI = " \
    file://app \
    file://nuget \
    file://lvgl-native \
    file://licenses \
    file://publish-dotnet.sh \
    file://lvglsharp-demo.service \
"

S = "${WORKDIR}/app"
B = "${WORKDIR}/publish"

# Host .NET 10 SDK used only at build time to publish the self-contained app.
# Can be overridden in local.conf: LVGLSHARP_DOTNET = "/path/to/dotnet"
LVGLSHARP_DOTNET ?= "${@os.path.join(os.environ.get('DOTNET_ROOT') or os.path.join(os.environ.get('HOME', ''), '.dotnet'), 'dotnet')}"

inherit systemd
SYSTEMD_SERVICE:${PN} = "lvglsharp-demo.service"
# Default UX: boot to the V10 dashboard; the 06 button starts this service on demand.
# Enable the unit manually (systemctl enable lvglsharp-demo.service) if autostart is required.
SYSTEMD_AUTO_ENABLE:${PN} = "disable"

do_compile() {
    if [ ! -x "${LVGLSHARP_DOTNET}" ]; then
        echo "ERROR: .NET 10 SDK not found at ${LVGLSHARP_DOTNET}; set DOTNET_ROOT or LVGLSHARP_DOTNET" >&2
        exit 1
    fi
    export PATH="$(dirname "${LVGLSHARP_DOTNET}"):$PATH"
    export DOTNET="${LVGLSHARP_DOTNET}"
    export NUGET_PACKAGES="${WORKDIR}/nuget-packages"
    export DOTNET_CLI_HOME="${WORKDIR}/dotnet-home"
    bash ${WORKDIR}/publish-dotnet.sh "${S}" "${B}" "${WORKDIR}/nuget" "linux-arm"
}

do_install() {
    install -d ${D}/opt/lvglsharp-demo
    cp -a ${B}/app/. ${D}/opt/lvglsharp-demo/
    # Replace NuGet's 64 KiB-heap liblvgl.so with the 512 KiB-heap rebuild
    # so LVGLSharp.Runtime.Linux.FrameBufferView has enough heap for fbdev.
    install -m 0755 ${WORKDIR}/lvgl-native/liblvgl.so ${D}/opt/lvglsharp-demo/liblvgl.so
    chmod 0755 ${D}/opt/lvglsharp-demo/lvglsharp-demo
    # Third-party license texts / notices (Noto OFL, SixLabors, LVGLSharp/LVGL,
    # .NET runtime). Installed beside the app so every binary distribution ships
    # the required copyright and license notices.
    install -d ${D}/opt/lvglsharp-demo/licenses
    install -m 0644 ${WORKDIR}/licenses/*.txt ${D}/opt/lvglsharp-demo/licenses/
    install -m 0644 ${WORKDIR}/licenses/THIRD-PARTY-NOTICES.md ${D}/opt/lvglsharp-demo/THIRD-PARTY-NOTICES.md
    install -d ${D}${systemd_system_unitdir}
    install -m 0644 ${WORKDIR}/lvglsharp-demo.service ${D}${systemd_system_unitdir}/
}

do_install:append() {
    # Keep only the target (linux-arm) native asset; drop foreign RIDs shipped by the NuGet package.
    for d in linux-x64 linux-arm64 osx-arm64 osx-x64 win-x64 win-x86 win-arm64; do
        rm -rf ${D}/opt/lvglsharp-demo/runtimes/$d
    done
    # Optional LTTng trace provider is not used on the target; package has no lttng-ust dependency.
    rm -f ${D}/opt/lvglsharp-demo/libcoreclrtraceptprovider.so
    find ${D}/opt/lvglsharp-demo -name '*.pdb' -delete
    chown -R root:root ${D}/opt/lvglsharp-demo
}

FILES:${PN} += "/opt/lvglsharp-demo ${systemd_system_unitdir}/lvglsharp-demo.service"
INSANE_SKIP:${PN} += "already-stripped libdir"
# .NET assemblies / ReadyToRun images are managed by dotnet publish, not OE strip/debugsplit.
INHIBIT_PACKAGE_DEBUG_SPLIT = "1"
INHIBIT_PACKAGE_STRIP = "1"
