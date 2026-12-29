IMAGE_INSTALL:append = " lvglsharp-demo"

# Remove the legacy .NET 8 demo if an older base rootfs/recipe still installs it.
lvglsharp_cleanup_legacy_demo() {
    rm -rf ${IMAGE_ROOTFS}/root/dotnet-demo
    rm -f ${IMAGE_ROOTFS}/root/dotnet-demo-play.sh
}
ROOTFS_POSTPROCESS_COMMAND += "lvglsharp_cleanup_legacy_demo;"
