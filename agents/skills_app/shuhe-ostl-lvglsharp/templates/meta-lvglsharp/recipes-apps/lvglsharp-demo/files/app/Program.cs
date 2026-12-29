using System.Globalization;
using LVGLSharp;
using LVGLSharp.Forms;
using LVGLSharp.Runtime.Linux;

namespace LvglSharpDemo;

internal static class Program
{
    internal static string PointerDevice = "/dev/input/event0";
    internal static bool PointerIsRelative;

    [STAThread]
    private static void Main()
    {
        try
        {
            ApplicationConfiguration.Initialize();
            // The recipe installs a liblvgl.so rebuilt with LV_MEM_SIZE=512 KiB
            // (see files/lvgl-native/README.md), so the stock FrameBufferView works.
            // FrameBufferView defaults to /dev/input/event0, which on V10 is gpio-keys;
            // pick the actual mouse/touch event device from /proc/bus/input/devices.
            var pointer = FindPointerDevice();
            PointerDevice = pointer;
            PointerIsRelative = IsRelativeDevice(pointer);
            Console.WriteLine($"lvglsharp-demo: framebuffer=/dev/fb0 pointer={pointer}");
            Application.UseRuntime(_ => new FrameBufferView("/dev/fb0", pointer, 72f));
            Application.Run(new MainForm());
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine("lvglsharp-demo fatal: " + ex);
            Environment.ExitCode = 1;
            throw;
        }
    }

    private static string FindPointerDevice()
    {
        var overrideDev = Environment.GetEnvironmentVariable("LVGLSHARP_POINTER_DEVICE");
        if (!string.IsNullOrWhiteSpace(overrideDev)) return overrideDev;
        try
        {
            var text = File.ReadAllText("/proc/bus/input/devices");
            foreach (var block in text.Split("\n\n", StringSplitOptions.RemoveEmptyEntries))
            {
                string? evLine = null;
                string? handlers = null;
                foreach (var line in block.Split('\n'))
                {
                    if (line.StartsWith("B: EV=", StringComparison.Ordinal))
                        evLine = line.Substring("B: EV=".Length).Trim();
                    else if (line.StartsWith("H: Handlers=", StringComparison.Ordinal))
                        handlers = line.Substring("H: Handlers=".Length).Trim();
                }
                if (evLine == null || handlers == null) continue;
                if (!long.TryParse(evLine, NumberStyles.HexNumber, CultureInfo.InvariantCulture, out long ev)) continue;
                const long EV_KEY = 1L << 1;
                const long EV_REL = 1L << 2;
                const long EV_ABS = 1L << 3;
                if ((ev & EV_KEY) == 0 || ((ev & EV_REL) == 0 && (ev & EV_ABS) == 0)) continue;
                foreach (var handler in handlers.Split(' ', StringSplitOptions.RemoveEmptyEntries))
                {
                    if (!handler.StartsWith("event", StringComparison.Ordinal)) continue;
                    var path = "/dev/input/" + handler;
                    if (File.Exists(path)) return path;
                }
            }
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine("lvglsharp-demo: pointer detection failed: " + ex.Message);
        }
        return "/dev/input/event0";
    }

    private static bool IsRelativeDevice(string path)
    {
        try
        {
            var name = Path.GetFileName(path);
            var relPath = $"/sys/class/input/{name}/device/capabilities/rel";
            if (!File.Exists(relPath)) return true;
            var text = File.ReadAllText(relPath).Trim();
            if (text.StartsWith("0x", StringComparison.OrdinalIgnoreCase)) text = text.Substring(2);
            return ulong.TryParse(text, NumberStyles.HexNumber, CultureInfo.InvariantCulture, out var bits) && bits != 0;
        }
        catch
        {
            return true;
        }
    }
}
