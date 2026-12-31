# Third-party notices / 第三方许可说明

This demo image is built from open-source components and project-generated
assets. The following notices are provided to satisfy the respective license
terms. All license texts are installed next to this file under
`/opt/lvglsharp-demo/licenses/`.

## 1. Noto Sans SC Regular (UI font)

- File: `assets/fonts/NotoSansSC-Regular.otf` (subset; original source is
  retained in the recipe under `fonts-src/NotoSansSC-Regular.otf`).
- Copyright © 2014-2020 Adobe (http://www.adobe.com/).
- Noto is a trademark of Google Inc.; the name is used only to identify the
  font and does not imply endorsement.
- License: **SIL Open Font License 1.1** — full text in
  `NotoSansSC-OFL.txt` and embedded in the original font metadata.

## 2. SixLabors.Fonts / SixLabors.ImageSharp / SixLabors.ImageSharp.Drawing

- Packages: `SixLabors.Fonts 2.1.3`, `SixLabors.ImageSharp 3.1.12`,
  `SixLabors.ImageSharp.Drawing 2.1.7` (transitive dependencies of the
  LVGLSharp NuGet packages; no direct PackageReference in the app).
- Copyright © Six Labors.
- License: **Six Labors Split License 1.0** — in this application the packages
  are consumed as **Transitive Package Dependencies**, for which Section 2 of
  the license grants the **Apache License 2.0** option. Both license texts are
  included: `SixLabors-LICENSE.txt` and `Apache-2.0.txt`.
- If this app is ever changed to reference SixLabors packages directly, review
  the Six Labors Split License conditions / commercial license before shipping.

## 3. LVGLSharp and LVGL

- `LVGLSharp.* 9.5.1` — Copyright © IoTSharp contributors — **MIT**
  (`LVGLSharp-MIT.txt`).
- `liblvgl.so` / LVGL — Copyright © 2021 LVGL Kft — **MIT**
  (`LVGL-MIT.txt`), rebuilt from LVGLSharp v9.5.1.0 source with the documented
  `LV_MEM_SIZE` / `LV_USE_TINY_TTF` configuration patch.

## 4. .NET 10 runtime / host / ASP.NET Core runtime

- `Microsoft.NETCore.App.Runtime.linux-arm`, `Microsoft.NETCore.App.Host.linux-arm`,
  `Microsoft.AspNetCore.App.Runtime.linux-arm` 10.0.16.
- Copyright © Microsoft Corporation — **MIT** (`dotnet-LICENSE.txt`);
  Microsoft's third-party notices are included verbatim in
  `dotnet-THIRD-PARTY-NOTICES.txt`.

## 5. Bitmap fonts and UI graphics (dashboard/SDR/SCOPE/terminal/logo)

- `font8x8_basic.h` — Author: Daniel Hepper; based on Marcel Sondaar / IBM
  public-domain VGA fonts — **Public Domain** (header retained verbatim in
  source; notice in `font8x8-PUBLIC-DOMAIN.txt`).
- Dashboard, SDR, SCOPE, terminal, video-player and boot animation graphics are
  project C source / own generated bitmaps. The “数核智能” boot mark is the
  project's own logo generated from `logo_bits.h` (per `v10-demo-assets`
  README).
- `gk_sdr_radio.c` / `mp13-dashboard` / other demo C sources and kernel modules
  are project sources; those carrying `SPDX-License-Identifier: GPL-2.0` are
  licensed under **GPL-2.0** (full text in `GPL-2.0.txt`). Corresponding source
  is available in the release manifest repository under
  `agents/skills_app/shuhe-ostl-lvglsharp/templates/`; `gk_sdr_radio.c` is the
  shortwave 5–15 MHz version with third-party receiver branding removed.

## 6. Demo audio and video

- `/root/demo_chime.wav`, `/root/video.wav`, `/root/video.rgb565` are generated
  at build time by `gen_demo_media.py` (synthesized sine chime and geometric
  color-bar/RGB565 animation). They contain no third-party music, voice, film,
  image or game assets.
- The previous third-party demo files (`juebieshu.wav`, `duanfa.mp3`, old
  external video) are **not** installed in the image and are not referenced by
  any runtime script (legacy `pwm_mp3_loop.sh` is only a compatibility wrapper
  that plays the generated demo WAV).

## 7. Other BSP / rootfs components

- Linux kernel, U-Boot, TF-A, OP-TEE, Yocto/OE recipes and standard rootfs
  packages are distributed under their respective upstream open-source
  licenses (GPL/LGPL/MIT/BSD/Apache etc.) as recorded in the source layers and
  package metadata. No additional closed-source media, fonts or artwork are
  bundled by this demo layer.
