using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using LVGLSharp;
using LVGLSharp.Interop;
using static LVGLSharp.Interop.LVGL;

namespace LvglSharpDemo;

/// <summary>
/// Minimal Linux framebuffer backend for LVGLSharp.
///
/// Why not use LVGLSharp.Runtime.Linux.FrameBufferView?
/// The liblvgl.so shipped in LVGLSharp.Native 9.5.1 is built with a 64 KiB
/// built-in heap (LV_MEM_SIZE). LVGL's fbdev driver allocates its partial
/// draw buffer (60 lines * width * 2 bytes) through lv_malloc(): on an
/// 800x480 RGB565 panel that is 96 KiB, so lv_malloc() returns NULL and
/// LVGL's LV_ASSERT_HANDLER spins forever in the display setup. Using a
/// full-screen buffer allocated with NativeMemory and LVGL's public
/// display API (exactly what LVGLSharp's own OffscreenView does) avoids
/// the fbdev driver's oversized allocation entirely.
/// </summary>
internal sealed unsafe class FbDevView : ViewLifetimeBase
{
    private const int O_RDWR = 2;
    private const int PROT_READ = 1;
    private const int PROT_WRITE = 2;
    private const int MAP_SHARED = 1;

    [DllImport("libc", SetLastError = true)]
    private static extern int open([MarshalAs(UnmanagedType.LPUTF8Str)] string path, int flags);

    [DllImport("libc", SetLastError = true)]
    private static extern int close(int fd);

    [DllImport("libc", SetLastError = true)]
    private static extern IntPtr mmap(IntPtr addr, nuint length, int prot, int flags, int fd, nint offset);

    [DllImport("libc", SetLastError = true)]
    private static extern int munmap(IntPtr addr, nuint length);

    private lv_display_t* _display;
    private lv_indev_t* _indev;
    private lv_obj_t* _root;
    private byte* _drawBuffer;
    private byte* _fb;
    private uint _drawBufferSize;
    private int _fbFd = -1;
    private int _width;
    private int _height;
    private int _stride;
    private nuint _mapSize;
    private GCHandle _selfHandle;
    private bool _running;
    private bool _initialized;

    public override lv_obj_t* Root => _root;
    public override lv_group_t* KeyInputGroup => null;
    public override delegate* unmanaged[Cdecl]<lv_event_t*, void> SendTextAreaFocusCallback => null;

    protected override void OnOpenCore()
    {
        LvglNativeLibraryResolver.EnsureRegistered();

        (_width, _height) = ReadFrameBufferSize();
        _stride = ReadFrameBufferStride(_width);
        int bpp = ReadFrameBufferBpp();
        if (bpp != 16)
        {
            throw new NotSupportedException($"Only 16bpp RGB565 framebuffers are supported (got {bpp}bpp).");
        }

        _fbFd = open("/dev/fb0", O_RDWR);
        if (_fbFd < 0)
        {
            throw new IOException($"open(/dev/fb0) failed, errno={Marshal.GetLastPInvokeError()}");
        }

        _mapSize = (nuint)((long)_stride * _height);
        IntPtr mapped = mmap(IntPtr.Zero, _mapSize, PROT_READ | PROT_WRITE, MAP_SHARED, _fbFd, 0);
        if (mapped == new IntPtr(-1))
        {
            int errno = Marshal.GetLastPInvokeError();
            close(_fbFd);
            _fbFd = -1;
            throw new IOException($"mmap(/dev/fb0, {_mapSize} bytes) failed, errno={errno}");
        }
        _fb = (byte*)mapped;

        // Partial rendering with a 64-line strip: only dirty rectangles are rendered/copied,
        // which keeps CPU usage low on the Cortex-A7 while 64KB LVGL heap is not touched.
        const int DrawBufferLines = 64;
        _drawBufferSize = (uint)(_width * 2 * DrawBufferLines);
        _drawBuffer = (byte*)NativeMemory.AllocZeroed((nuint)_drawBufferSize);
        if (_drawBuffer == null)
        {
            throw new OutOfMemoryException("Failed to allocate LVGL framebuffer draw buffer.");
        }

        if (!lv_is_initialized())
        {
            lv_init();
        }

        _display = lv_display_create(_width, _height);
        if (_display == null)
        {
            throw new InvalidOperationException("lv_display_create() failed.");
        }

        if (!_selfHandle.IsAllocated)
        {
            _selfHandle = GCHandle.Alloc(this);
        }
        lv_display_set_user_data(_display, (void*)GCHandle.ToIntPtr(_selfHandle));
        lv_display_set_color_format(_display, lv_color_format_t.LV_COLOR_FORMAT_RGB565);
        lv_display_set_buffers(_display, _drawBuffer, null, _drawBufferSize,
            lv_display_render_mode_t.LV_DISPLAY_RENDER_MODE_PARTIAL);
        lv_display_set_flush_cb(_display, &FlushCb);

        TryCreateEvdev();

        _root = lv_scr_act();
        lv_obj_set_style_bg_opa(_root, 255, 0);
        lv_obj_set_style_bg_color(_root, lv_color_make(4, 9, 16), 0);
        _running = true;
        _initialized = true;
    }

    private void TryCreateEvdev()
    {
        try
        {
            IntPtr lib = NativeLibrary.Load(Path.Combine(AppContext.BaseDirectory, "liblvgl.so"));
            if (NativeLibrary.TryGetExport(lib, "lv_evdev_create", out IntPtr export))
            {
                var create = (delegate* unmanaged[Cdecl]<lv_indev_type_t, byte*, lv_indev_t*>)export;
                byte[] pathBytes = Encoding.ASCII.GetBytes("/dev/input/event0\0");
                fixed (byte* p = pathBytes)
                {
                    _indev = create(lv_indev_type_t.LV_INDEV_TYPE_POINTER, p);
                }
            }
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"lvglsharp-demo: evdev input disabled: {ex.Message}");
        }
    }

    public override void HandleEvents()
    {
        if (_initialized)
        {
            lv_timer_handler();
        }
    }

    protected override void RunLoopCore(Action iteration)
    {
        long lastTick = Environment.TickCount64;
        while (_running)
        {
            long now = Environment.TickCount64;
            uint delta = (uint)Math.Max(0, now - lastTick);
            lastTick = now;
            if (delta > 0)
            {
                lv_tick_inc(delta);
            }
            HandleEvents();
            iteration?.Invoke();
            Thread.Sleep(5);
        }
    }

    public override void RegisterTextInput(lv_obj_t* textArea)
    {
    }

    protected override void OnCloseCore()
    {
        _running = false;
        if (_indev != null)
        {
            lv_indev_delete(_indev);
            _indev = null;
        }
        if (_display != null)
        {
            lv_display_delete(_display);
            _display = null;
        }
        if (_drawBuffer != null)
        {
            NativeMemory.Free(_drawBuffer);
            _drawBuffer = null;
        }
        if (_fb != null)
        {
            munmap((IntPtr)_fb, _mapSize);
            _fb = null;
        }
        if (_fbFd >= 0)
        {
            close(_fbFd);
            _fbFd = -1;
        }
        if (_selfHandle.IsAllocated)
        {
            _selfHandle.Free();
        }
        _root = null;
        _initialized = false;
    }

    protected override bool CanSkipClose() => !_initialized && !_running && _display == null && _fb == null;

    private static FbDevView? GetView(lv_display_t* display)
    {
        if (display == null)
        {
            return null;
        }
        void* userData = lv_display_get_user_data(display);
        return userData == null ? null : (FbDevView?)GCHandle.FromIntPtr((IntPtr)userData).Target;
    }

    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static void FlushCb(lv_display_t* display, lv_area_t* area, byte* pxMap)
    {
        FbDevView? view = GetView(display);
        if (view == null || view._fb == null || pxMap == null)
        {
            lv_display_flush_ready(display);
            return;
        }

        int x1 = Math.Max(0, area->x1);
        int y1 = Math.Max(0, area->y1);
        int x2 = Math.Min(view._width - 1, area->x2);
        int y2 = Math.Min(view._height - 1, area->y2);
        int w = x2 - x1 + 1;
        int h = y2 - y1 + 1;
        if (w > 0 && h > 0)
        {
            int srcStride = w * 2;
            int rowBytes = w * 2;
            byte* dstRow = view._fb + ((long)y1 * view._stride) + ((long)x1 * 2);
            for (int y = 0; y < h; y++)
            {
                Buffer.MemoryCopy(pxMap + ((long)y * srcStride), dstRow, rowBytes, rowBytes);
                dstRow += view._stride;
            }
        }
        lv_display_flush_ready(display);
    }

    private static (int W, int H) ReadFrameBufferSize()
    {
        string raw = File.ReadAllText("/sys/class/graphics/fb0/virtual_size").Trim();
        string[] parts = raw.Split(',');
        if (parts.Length == 2 &&
            int.TryParse(parts[0], out int w) && int.TryParse(parts[1], out int h) &&
            w > 0 && h > 0)
        {
            return (w, h);
        }
        throw new InvalidOperationException($"Invalid /sys/class/graphics/fb0/virtual_size: '{raw}'");
    }

    private static int ReadFrameBufferStride(int width)
    {
        try
        {
            string raw = File.ReadAllText("/sys/class/graphics/fb0/stride").Trim();
            if (int.TryParse(raw, out int stride) && stride >= width * 2)
            {
                return stride;
            }
        }
        catch
        {
        }
        return width * 2;
    }

    private static int ReadFrameBufferBpp()
    {
        try
        {
            string raw = File.ReadAllText("/sys/class/graphics/fb0/bits_per_pixel").Trim();
            if (int.TryParse(raw, out int bpp))
            {
                return bpp;
            }
        }
        catch
        {
        }
        return 16;
    }
}
