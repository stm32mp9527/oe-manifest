# Patched liblvgl.so (LVGLSharp.Native 9.5.1, linux-arm)

Why:
- Upstream `LVGLSharp.Native 9.5.1` (`libs/lv_conf.h`) builds LVGL with
  `LV_USE_STDLIB_MALLOC = LV_STDLIB_BUILTIN` and `LV_MEM_SIZE = 64 KiB`.
- Its `LVGLSharp.Runtime.Linux.FrameBufferView` calls `lv_linux_fbdev_set_file()`;
  the fbdev driver allocates a 60-line partial draw buffer with `lv_malloc()`:
  800x480 RGB565 -> 96 KiB, 1280x720 RGB565 -> 154 KiB, both > 64 KiB.
- `lv_malloc()` fails and LVGL's `LV_ASSERT_HANDLER` spins forever.

Fix:
- Rebuilt `liblvgl.so` for `linux-arm` from the exact LVGLSharp `v9.5.1.0` source
  (`fd0a90469352fe789be5e3d5a9aedb027ee2599b`) with LVGL submodule
  `85aa60d18b3d5e5588d7b247abf90198f07c8a63`.
- Changes in `lv_conf.patch`: `LV_MEM_SIZE` 64 KiB -> 512 KiB, and
  `LV_USE_TINY_TTF` 0 -> 1 so the demo can use LVGL's built-in tiny_ttf font
  engine (stb_truetype) for fast on-device glyph rasterization. The app pins
  the subset OTF bytes and creates its five font sizes with
  `lv_tiny_ttf_create_data_ex()`; LVGLSharp's managed SixLabors font path is
  disabled in the service (`LVGLSHARP_DISABLE_CUSTOM_FONT=1`).
- BSS grows by 448 KiB with the heap increase. The Yocto recipe installs this
  file over the NuGet binary at `/opt/lvglsharp-demo/liblvgl.so`.

Rebuild commands (from the LVGLSharp v9.5.1.0 checkout with submodules):
```sh
# apply lv_conf.patch to libs/lv_conf.h, then:
cp libs/lv_conf.h libs/lvgl/lv_conf.h
cmake -S libs/lvgl -B libs/lvgl/build_shared -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/libs/cmake/toolchains/arm-linux-gnueabihf.cmake" \
  -DCONFIG_LV_BUILD_EXAMPLES=OFF -DCONFIG_LV_BUILD_DEMOS=OFF \
  -DCONFIG_LV_USE_THORVG_INTERNAL=OFF -DBUILD_SHARED_LIBS=ON \
  -DCONFIG_LV_USE_PRIVATE_API=ON
cmake --build libs/lvgl/build_shared
cp libs/lvgl/build_shared/lib/liblvgl.so.9.5.0 liblvgl.so
sha256sum liblvgl.so
```
See `lvglsharp-core-font-origin.patch` sibling for the separate managed Core font patch.
