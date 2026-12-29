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
/// </summary>
internal static unsafe class NativePointer
{
    private const int O_RDONLY = 0;
    private const ushort EV_KEY = 1;
    private const ushort EV_REL = 2;
    private const ushort REL_X = 0;
    private const ushort REL_Y = 1;
    private const ushort BTN_LEFT = 0x110;
    private const int EventSize = 16;

    [DllImport("libc", SetLastError = true)]
    private static extern int open([MarshalAs(UnmanagedType.LPUTF8Str)] string pathname, int flags);

    [DllImport("libc", SetLastError = true)]
    private static extern nint read(int fd, byte[] buffer, nuint count);

    private static int s_x, s_y, s_state;
    private static int s_maxX = 799, s_maxY = 479;

    public static bool Install(lv_indev_t* indev, string devicePath, int width, int height)
    {
        s_maxX = Math.Max(1, width) - 1;
        s_maxY = Math.Max(1, height) - 1;
        s_x = s_maxX / 2;
        s_y = s_maxY / 2;
        int fd = open(devicePath, O_RDONLY);
        if (fd < 0)
        {
            Console.Error.WriteLine($"lvglsharp-demo: native pointer open {devicePath} failed (errno={Marshal.GetLastWin32Error()})");
            return false;
        }
        lv_indev_set_read_cb(indev, &ReadCallback);
        var thread = new Thread(() => ReaderLoop(fd)) { IsBackground = true, Name = "pointer-evdev" };
        thread.Start();
        Console.WriteLine($"lvglsharp-demo: native pointer reader started ({devicePath})");
        return true;
    }

    private static void ReaderLoop(int fd)
    {
        var buf = new byte[EventSize];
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
                if (code == REL_X) MoveX(Volatile.Read(ref s_x) + value);
                else if (code == REL_Y) MoveY(Volatile.Read(ref s_y) + value);
            }
            else if (type == EV_KEY && code == BTN_LEFT)
            {
                Volatile.Write(ref s_state, value != 0 ? 1 : 0);
            }
        }
    }

    private static void MoveX(int v)
    {
        if (v < 0) v = 0;
        else if (v > s_maxX) v = s_maxX;
        Volatile.Write(ref s_x, v);
    }

    private static void MoveY(int v)
    {
        if (v < 0) v = 0;
        else if (v > s_maxY) v = s_maxY;
        Volatile.Write(ref s_y, v);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void ReadCallback(lv_indev_t* indev, lv_indev_data_t* data)
    {
        *data = default;
        data->point.x = Volatile.Read(ref s_x);
        data->point.y = Volatile.Read(ref s_y);
        data->state = (lv_indev_state_t)Volatile.Read(ref s_state);
    }
}
