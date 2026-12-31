using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using LVGLSharp.Interop;
using static LVGLSharp.Interop.LVGL;

namespace LvglSharpDemo;

/// <summary>
/// Minimal evdev relative-pointer reader. LVGLSharp's stock FrameBufferView
/// evdev path is used for absolute devices; on the V10 USB mouse it leaves the
/// pointer X axis stuck at the left edge, so relative mice are fed directly
/// into the existing LVGL pointer indev via lv_indev_set_read_cb().
/// Any number of relative devices (e.g. the physical USB mouse plus a test
/// uinput mouse) can be merged into the same virtual pointer.
/// </summary>
internal static unsafe class NativePointer
{
    private const int O_RDONLY = 0;
    private const ushort EV_KEY = 1;
    private const ushort EV_REL = 2;
    private const ushort REL_X = 0;
    private const ushort REL_Y = 1;
    private const ushort BTN_LEFT = 0x110;
    private const ushort BTN_RIGHT = 0x111;
    private const int EventSize = 16;

    [DllImport("libc", SetLastError = true)]
    private static extern int open([MarshalAs(UnmanagedType.LPUTF8Str)] string pathname, int flags);

    [DllImport("libc", SetLastError = true)]
    private static extern nint read(int fd, byte[] buffer, nuint count);

    private static readonly object s_lock = new();
    private static int s_x, s_y;
    private static int s_leftMask, s_rightMask; // one bit per opened device, so two mice never clobber each other's button state
    private static uint s_activityVersion;
    private static int s_maxX = 799, s_maxY = 479;
    private static volatile bool s_installed;

    public static bool Installed => s_installed;
    public static int X => Volatile.Read(ref s_x);
    public static int Y => Volatile.Read(ref s_y);
    public static bool LeftDown => Volatile.Read(ref s_leftMask) != 0;
    public static bool RightDown => Volatile.Read(ref s_rightMask) != 0;
    /// <summary>Incremented on every relative motion or button edge; lets the host notice pointer activity.</summary>
    public static uint ActivityVersion => Volatile.Read(ref s_activityVersion);

    public static bool Install(lv_indev_t* indev, string devicePath, int width, int height)
        => InstallAll(indev, new[] { devicePath }, width, height);

    public static bool InstallAll(lv_indev_t* indev, IReadOnlyList<string> devicePaths, int width, int height)
    {
        s_maxX = Math.Max(1, width) - 1;
        s_maxY = Math.Max(1, height) - 1;
        s_x = s_maxX / 2;
        s_y = s_maxY / 2;
        s_leftMask = 0;
        s_rightMask = 0;
        s_activityVersion = 0;
        int deviceIndex = 0;
        foreach (string devicePath in devicePaths)
        {
            if (string.IsNullOrWhiteSpace(devicePath)) continue;
            int fd = open(devicePath, O_RDONLY);
            if (fd < 0)
            {
                Console.Error.WriteLine($"lvglsharp-demo: native pointer open {devicePath} failed (errno={Marshal.GetLastWin32Error()})");
                continue;
            }
            int bit = deviceIndex++;
            var thread = new Thread(() => ReaderLoop(fd, bit)) { IsBackground = true, Name = "pointer-evdev-" + Path.GetFileName(devicePath) };
            thread.Start();
            Console.WriteLine($"lvglsharp-demo: native pointer reader started ({devicePath})");
        }
        if (deviceIndex == 0) return false;
        lv_indev_set_read_cb(indev, &ReadCallback);
        s_installed = true;
        return true;
    }

    private static void ReaderLoop(int fd, int deviceBit)
    {
        var buf = new byte[EventSize];
        int leftBit = 1 << deviceBit;
        while (true)
        {
            nint n = read(fd, buf, (nuint)buf.Length);
            if (n <= 0)
            {
                if (n < 0)
                {
                    int errno = Marshal.GetLastWin32Error();
                    if (errno == 4) continue;      // EINTR
                    if (errno == 11) { Thread.Sleep(2); continue; } // EAGAIN
                }
                Thread.Sleep(5);
                continue;
            }
            if (n < EventSize) continue;
            ushort type = BitConverter.ToUInt16(buf, 8);
            ushort code = BitConverter.ToUInt16(buf, 10);
            int value = BitConverter.ToInt32(buf, 12);
            if (type == EV_REL)
            {
                if (code == REL_X) { MoveCursor(value, 0); MarkActivity(); }
                else if (code == REL_Y) { MoveCursor(0, value); MarkActivity(); }
            }
            else if (type == EV_KEY && code == BTN_LEFT)
            {
                SetButtonMask(ref s_leftMask, leftBit, value != 0);
                MarkActivity();
            }
            else if (type == EV_KEY && code == BTN_RIGHT)
            {
                SetButtonMask(ref s_rightMask, leftBit, value != 0);
                MarkActivity();
            }
        }
    }

    private static void MarkActivity() => Interlocked.Increment(ref s_activityVersion);

    private static void MoveCursor(int dx, int dy)
    {
        lock (s_lock)
        {
            int nx = s_x + dx, ny = s_y + dy;
            if (nx < 0) nx = 0; else if (nx > s_maxX) nx = s_maxX;
            if (ny < 0) ny = 0; else if (ny > s_maxY) ny = s_maxY;
            Volatile.Write(ref s_x, nx);
            Volatile.Write(ref s_y, ny);
        }
    }

    private static void SetButtonMask(ref int mask, int bit, bool down)
    {
        while (true)
        {
            int oldValue = Volatile.Read(ref mask);
            int newValue = down ? (oldValue | bit) : (oldValue & ~bit);
            if (Interlocked.CompareExchange(ref mask, newValue, oldValue) == oldValue) break;
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void ReadCallback(lv_indev_t* indev, lv_indev_data_t* data)
    {
        *data = default;
        data->point.x = Volatile.Read(ref s_x);
        data->point.y = Volatile.Read(ref s_y);
        data->state = Volatile.Read(ref s_leftMask) != 0 ? lv_indev_state_t.LV_INDEV_STATE_PRESSED : lv_indev_state_t.LV_INDEV_STATE_RELEASED;
    }
}
