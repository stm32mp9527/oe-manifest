# V10 .NET 8 UI demo source

- `files/src/DotNetFbDemo`: pure C# direct `/dev/fb0` 800x480 demo (dashboard
  button `06 .NET DEMO` uses this). 16bpp RGB565 direct rendering (prebuilt
  static background + unsafe pointer primitives), stride=1664 per-row output,
  Y flip for 7" / no flip for 5", `FBIO_WAITFORVSYNC` sync (render before
  vsync, single write after), `--flip-x`, `--flip-y`, `--seconds`, `--fps`
  (default 30, wrapper 30 fps). No black flash on exit.
- `files/src/AvaloniaFbDemo`: Avalonia 11.3 XAML + LinuxFramebuffer feasibility
  demo (slow startup/render on A7/256MB; not used by the quick button demo).
- Build on PC with .NET SDK 8:
  `dotnet publish -c Release -r linux-arm --self-contained true -p:PublishTrimmed=true -p:PublishReadyToRun=true`
  (ReadyToRun cuts first frame latency on A7 from ~5.5 s to ~1.1 s).
- Runtime files in rootfs: `/root/dotnet-demo/fb-demo/` (~16MB),
  `/root/dotnet-demo/avalonia-demo/`, `/root/dotnet-demo-play.sh`.
- Dashboard button action: `action_dotnet()` in
  `recipes-apps/lcd-fix/files/dashboard-auto.c` calls
  `/root/dotnet-demo-play.sh` (runs 20 s directly over the blocked dashboard,
  exits and dashboard redraws).
- Measured on V10 7": first frame ~1.1 s after trigger, 595 frames / 20 s
  (~29.75 fps), ~21 MB RSS, `flipX=False flipY=True stride=1664 vsync=yes`.
