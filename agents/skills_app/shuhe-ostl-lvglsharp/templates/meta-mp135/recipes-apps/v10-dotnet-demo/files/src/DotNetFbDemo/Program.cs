using System.Diagnostics;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Text;

namespace DotNetFbDemo;

internal static class Program
{
    private const int W = 800;
    private const int H = 480;
    private const uint ColBg = 0x00080C14;
    private const uint ColPanel = 0x00101824;
    private const uint ColPanel2 = 0x00182434;
    private const uint ColGrid = 0x00243A52;
    private const uint ColText = 0x00EDE8DC;
    private const uint ColDim = 0x008C97A8;
    private const uint ColCyan = 0x0021D4D4;
    private const uint ColRed = 0x00D8342A;
    private const uint ColYellow = 0x00F2C14E;
    private const uint ColGreen = 0x0048E08A;

    private static readonly uint[] Bg = new uint[W * H];
    private static readonly ushort[] Bg16 = new ushort[W * H];
    private static readonly ushort[] Fb16 = new ushort[W * H];
    private static readonly ushort CText = To565(ColText);
    private static readonly ushort CDim = To565(ColDim);
    private static readonly ushort CCyan = To565(ColCyan);
    private static readonly ushort CRed = To565(ColRed);
    private static readonly ushort CYellow = To565(ColYellow);
    private static readonly ushort CGreen = To565(ColGreen);
    private static readonly ushort CGrid565 = To565(ColGrid);
    private static readonly ushort CBarBg = To565(0x00121C2A);
    private static readonly ushort CCyan2 = To565(0x001CA5CC);
    private static readonly ushort CMidLine = To565(0x002A4A62);
    private static int _bpp = 16;
    private static int _stride;
    private static bool _flipX, _flipY;
    private static byte[]? _outBuf;
    private static ushort[]? _out16;
    private const uint FBIO_WAITFORVSYNC = 0x40044620u;
    [DllImport("libc", EntryPoint = "ioctl", SetLastError = true)]
    private static extern int ioctl(int fd, uint request, ref uint arg);

    private static void Main(string[] args)
    {
        string? shot = null;
        string? fbPath = null;
        string? sysfs = null;
        double seconds = 0;
        int fps = 30;
        for (int i = 0; i < args.Length; i++)
        {
            switch (args[i])
            {
                case "--shot" when i + 1 < args.Length: shot = args[++i]; break;
                case "--fb" when i + 1 < args.Length: fbPath = args[++i]; break;
                case "--sysfs" when i + 1 < args.Length: sysfs = args[++i]; break;
                case "--seconds" when i + 1 < args.Length: seconds = double.Parse(args[++i], CultureInfo.InvariantCulture); break;
                case "--fps" when i + 1 < args.Length: fps = Math.Clamp(int.Parse(args[i + 1]), 1, 60); i++; break;
                case "--flip-x": _flipX = true; break;
                case "--flip-y": _flipY = true; break;
                case "-h" or "--help":
                    Console.WriteLine("usage: dotnet-fb-demo [--shot file.ppm] [--fb /dev/fb0] [--sysfs /sys/class/graphics/fb0] [--seconds N] [--fps 30]");
                    return;
            }
        }

        if (shot != null)
        {
            BuildBackground();
            DrawFrame(0.0, 1);
            WritePpm(shot);
            Console.WriteLine($"wrote {shot}");
            return;
        }

        sysfs ??= "/sys/class/graphics/fb0";
        fbPath ??= "/dev/fb0";
        try
        {
            if (int.TryParse(File.ReadAllText(Path.Combine(sysfs, "bits_per_pixel")).Trim(), out int bpp))
                _bpp = bpp;
        }
        catch { _bpp = 32; }
        if (_bpp != 16 && _bpp != 32) _bpp = 32;
        try
        {
            if (int.TryParse(File.ReadAllText(Path.Combine(sysfs, "stride")).Trim(), out int st) && st > 0)
                _stride = st;
        }
        catch { _stride = 0; }
        if (_stride < W * (_bpp / 8)) _stride = W * (_bpp / 8);

        using var fb = new FileStream(fbPath, FileMode.Open, FileAccess.Write, FileShare.ReadWrite, 1);
        BuildBackground();

        var stop = new ManualResetEventSlim(false);
        using var termReg = PosixSignalRegistration.Create(PosixSignal.SIGTERM, ctx => { ctx.Cancel = true; stop.Set(); });
        using var intReg = PosixSignalRegistration.Create(PosixSignal.SIGINT, ctx => { ctx.Cancel = true; stop.Set(); });
        Console.CancelKeyPress += (_, e) => { e.Cancel = true; stop.Set(); };

        int fbFd = -1;
        int vsyncOk = 0;
        if (fbPath.StartsWith("/dev/fb"))
        {
            try
            {
                fbFd = (int)fb.SafeFileHandle.DangerousGetHandle();
                uint zero = 0;
                vsyncOk = ioctl(fbFd, FBIO_WAITFORVSYNC, ref zero) == 0 ? 1 : 0;
            }
            catch { fbFd = -1; }
        }
        Console.WriteLine($"dotnet-fb-demo: {RuntimeInformation.FrameworkDescription}, {RuntimeInformation.ProcessArchitecture}, fb={fbPath} bpp={_bpp} stride={_stride} flipX={_flipX} flipY={_flipY} vsync={(vsyncOk == 1 ? "yes" : "no")} target={fps} fps");
        var sw = Stopwatch.StartNew();
        var frameSw = new Stopwatch();
        long frames = 0, lastFpsFrames = 0;
        double fpsNow = fps;
        double lastFpsT = 0;
        int lastSecond = -1;
        var stats = new SysStats();
        stats.Refresh();

        while (!stop.IsSet)
        {
            double t = sw.Elapsed.TotalSeconds;
            if (seconds > 0 && t >= seconds) break;
            int sec = (int)t;
            if (sec != lastSecond)
            {
                lastSecond = sec;
                stats.Refresh();
            }
            frameSw.Restart();
            DrawFrame(t, frames, fpsNow, stats);
            PrepareOutput(fb);
            if (vsyncOk == 1)
            {
                uint zero = 0;
                _ = ioctl(fbFd, FBIO_WAITFORVSYNC, ref zero);
            }
            WriteOutput(fb);
            frames++;
            if (t - lastFpsT >= 1.0)
            {
                fpsNow = (frames - lastFpsFrames) / Math.Max(0.001, t - lastFpsT);
                lastFpsFrames = frames;
                lastFpsT = t;
            }
            double target = 1000.0 / fps;
            double spent = frameSw.Elapsed.TotalMilliseconds;
            int sleep = (int)Math.Max(1, target - spent);
            if (stop.Wait(sleep)) break;
        }

        Console.WriteLine($"dotnet-fb-demo: exit after {frames} frames");
    }

    private sealed class SysStats
    {
        public double Uptime;
        public double Load1;
        public long MemTotalKb;
        public long MemAvailKb;
        public string Ip = "10.0.0.101";
        public string Oper = "?";
        public string Mac = "--:--:--:--:--:--";
        public string Kernel = "6.6.129";

        public void Refresh()
        {
            try
            {
                var up = File.ReadAllText("/proc/uptime").Split(' ', StringSplitOptions.RemoveEmptyEntries);
                Uptime = double.Parse(up[0], CultureInfo.InvariantCulture);
            }
            catch { }
            try
            {
                var la = File.ReadAllText("/proc/loadavg").Split(' ', StringSplitOptions.RemoveEmptyEntries);
                Load1 = double.Parse(la[0], CultureInfo.InvariantCulture);
            }
            catch { }
            try
            {
                foreach (var line in File.ReadLines("/proc/meminfo"))
                {
                    if (line.StartsWith("MemTotal:")) MemTotalKb = ParseKb(line);
                    else if (line.StartsWith("MemAvailable:")) MemAvailKb = ParseKb(line);
                }
            }
            catch { }
            try { Mac = File.ReadAllText("/sys/class/net/end0/address").Trim(); } catch { }
            try { Oper = File.ReadAllText("/sys/class/net/end0/operstate").Trim(); } catch { }
            try { Kernel = File.ReadAllText("/proc/sys/kernel/osrelease").Trim(); } catch { }
        }

        private static long ParseKb(string line)
        {
            var parts = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
            return parts.Length >= 2 && long.TryParse(parts[1], out long v) ? v : 0;
        }
    }

    // ---------------- drawing ----------------
    private static uint Rgb(int r, int g, int b) => (uint)(((r & 0xFF) << 16) | ((g & 0xFF) << 8) | (b & 0xFF));

    private static uint Mix(uint a, uint b, double t)
    {
        if (t <= 0) return a; if (t >= 1) return b;
        int ar = (int)(a >> 16) & 255, ag = (int)(a >> 8) & 255, ab = (int)a & 255;
        int br = (int)(b >> 16) & 255, bg = (int)(b >> 8) & 255, bb = (int)b & 255;
        return Rgb((int)(ar + (br - ar) * t), (int)(ag + (bg - ag) * t), (int)(ab + (bb - ab) * t));
    }

    private static void Fill(uint[] buf, int x, int y, int w, int h, uint c)
    {
        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        if (x + w > W) w = W - x;
        if (y + h > H) h = H - y;
        if (w <= 0 || h <= 0) return;
        for (int yy = y; yy < y + h; yy++)
            buf.AsSpan(yy * W + x, w).Fill(c);
    }

    private static void Rect(uint[] buf, int x, int y, int w, int h, uint c, int t = 1)
    {
        Fill(buf, x, y, w, t, c);
        Fill(buf, x, y + h - t, w, t, c);
        Fill(buf, x, y, t, h, c);
        Fill(buf, x + w - t, y, t, h, c);
    }

    private static void Line(uint[] buf, int x0, int y0, int x1, int y1, uint c, int t = 1)
    {
        int dx = Math.Abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
        int dy = -Math.Abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        while (true)
        {
            Fill(buf, x0, y0, t, t, c);
            if (x0 == x1 && y0 == y1) break;
            int e2 = err * 2;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }

    private static void Text(uint[] buf, int x, int y, string s, uint c, int scale = 1)
    {
        int cx = x;
        foreach (char ch0 in s)
        {
            int ch = ch0 < 128 ? ch0 : '?';
            int off = ch * 8;
            for (int row = 0; row < 8; row++)
            {
                byte bits = Font8x8.Data[off + row];
                int col = 0;
                while (col < 8)
                {
                    if ((bits & (1 << col)) == 0) { col++; continue; }
                    int run = 1;
                    while (col + run < 8 && (bits & (1 << (col + run))) != 0) run++;
                    Fill(buf, cx + col * scale, y + row * scale, run * scale, scale, c);
                    col += run;
                }
            }
            cx += 8 * scale;
        }
    }

    private static int TextW(string s, int scale) => s.Length * 8 * scale;

    private static void BuildBackground()
    {
        // Vertical gradient.
        for (int y = 0; y < H; y++)
        {
            uint c = Mix(Rgb(12, 17, 28), Rgb(5, 8, 13), y / (double)H);
            Fill(Bg, 0, y, W, 1, c);
        }
        // Subtle grid.
        for (int x = 0; x < W; x += 40) Fill(Bg, x, 0, 1, H, 0x001A2434);
        for (int y = 0; y < H; y += 40) Fill(Bg, 0, y, W, 1, 0x001A2434);
        // Structural accents (same visual language as V10 dashboard).
        Fill(Bg, 0, 0, 10, H, ColRed);
        Fill(Bg, 0, 0, 10, 140, Rgb(150, 28, 22));
        Fill(Bg, 26, 22, 4, 54, ColCyan);
        Fill(Bg, 26, 86, 4, 16, ColRed);
        Text(Bg, 44, 22, "STM32MP135F", ColText, 4);
        Text(Bg, 44, 60, ".NET 8 UI DEMO / DIRECT FRAMEBUFFER", ColCyan, 2);
        Text(Bg, 616, 28, "MP13xSIP V10", ColDim, 2);
        Text(Bg, 616, 50, "800x480 LCD", ColDim, 2);
        Fill(Bg, 40, 82, 730, 2, ColGrid);
        Fill(Bg, 40, 82, 120, 2, ColRed);
        Fill(Bg, 40, 82, 40, 2, ColCyan);

        // Left waveform panel.
        Fill(Bg, 30, 100, 410, 236, ColPanel);
        Rect(Bg, 30, 100, 410, 236, ColGrid);
        Fill(Bg, 30, 100, 410, 2, ColCyan);
        Text(Bg, 46, 114, "LIVE SIGNAL / MANAGED C#", ColText, 2);
        Text(Bg, 46, 136, "C# sine + harmonic  //  no native UI toolkit", ColDim, 1);
        int gx = 46, gy = 158, gw = 378, gh = 158;
        for (int x = gx; x <= gx + gw; x += gw / 6) Fill(Bg, x, gy, 1, gh, 0x001E3246);
        for (int y = gy; y <= gy + gh; y += gh / 4) Fill(Bg, gx, y, gw, 1, 0x001E3246);
        Fill(Bg, gx, gy, 1, gh, ColGrid);
        Fill(Bg, gx, gy + gh, gw, 1, ColGrid);
        Text(Bg, 344, 147, "ADC / PF12", ColYellow, 1);

        // Right card: clock / system.
        Fill(Bg, 456, 100, 314, 236, ColPanel);
        Rect(Bg, 456, 100, 314, 236, ColGrid);
        Fill(Bg, 456, 100, 314, 2, ColRed);
        Text(Bg, 472, 114, ".NET 8 RUNTIME", ColText, 2);
        Fill(Bg, 472, 184, 282, 1, ColGrid);
        Text(Bg, 472, 194, "UPTIME", ColDim, 1);
        Text(Bg, 472, 246, "LOAD 1M", ColDim, 1);
        Text(Bg, 472, 286, "MEMORY", ColDim, 1);
        Text(Bg, 472, 324, "END0", ColDim, 1);

        // Bottom status bar.
        Fill(Bg, 30, 352, 740, 52, ColPanel);
        Rect(Bg, 30, 352, 740, 52, ColGrid);
        Text(Bg, 44, 364, "DOTNET", ColCyan, 2);
        Text(Bg, 44, 386, "CROSS-PLATFORM  /  ARM32  /  SELF-CONTAINED", ColDim, 1);
        Text(Bg, 560, 364, "FRAME", ColDim, 1);

        // Footer.
        Fill(Bg, 30, 420, 740, 1, ColGrid);
        Text(Bg, 30, 432, "C# UI DEMO / NO X11 / NO WAYLAND / DIRECT /dev/fb0", ColDim, 1);
        Text(Bg, 586, 432, "STM32MP135F / 256MB", ColDim, 1);
        for (int i = 0; i < W * H; i++)
            Bg16[i] = To565(Bg[i]);
    }

    private static ushort To565(uint c) =>
        (ushort)((((c >> 16) & 0xF8) << 8) | (((c >> 8) & 0xFC) << 3) | ((c & 0xF8) >> 3));

    private static unsafe void FillPtr(ushort* fb, int x, int y, int w, int h, ushort c)
    {
        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        if (x + w > W) w = W - x;
        if (y + h > H) h = H - y;
        if (w <= 0 || h <= 0) return;
        for (int yy = y; yy < y + h; yy++)
        {
            ushort* p = fb + yy * W + x;
            for (int i = 0; i < w; i++) p[i] = c;
        }
    }

    private static unsafe void RectPtr(ushort* fb, int x, int y, int w, int h, ushort c)
    {
        FillPtr(fb, x, y, w, 1, c);
        FillPtr(fb, x, y + h - 1, w, 1, c);
        FillPtr(fb, x, y, 1, h, c);
        FillPtr(fb, x + w - 1, y, 1, h, c);
    }

    private static unsafe void LinePtr(ushort* fb, int x0, int y0, int x1, int y1, ushort c, int t)
    {
        int dx = Math.Abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
        int dy = -Math.Abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        while (true)
        {
            int ys = y0 < 0 ? 0 : y0;
            int ye = y0 + t > H ? H : y0 + t;
            int xs = x0 < 0 ? 0 : x0;
            int xe = x0 + t > W ? W : x0 + t;
            for (int yy = ys; yy < ye; yy++)
            {
                ushort* row = fb + yy * W;
                for (int xx = xs; xx < xe; xx++) row[xx] = c;
            }
            if (x0 == x1 && y0 == y1) break;
            int e2 = err * 2;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }

    private static unsafe void TextPtr(ushort* fb, int x, int y, string s, ushort c, int scale)
    {
        int cx = x;
        foreach (char ch0 in s)
        {
            int ch = ch0 < 128 ? ch0 : '?';
            int off = ch * 8;
            for (int row = 0; row < 8; row++)
            {
                int bits = Font8x8.Data[off + row];
                if (bits == 0) continue;
                int col = 0;
                while (col < 8)
                {
                    if ((bits & (1 << col)) == 0) { col++; continue; }
                    int run = 1;
                    while (col + run < 8 && (bits & (1 << (col + run))) != 0) run++;
                    int px = cx + col * scale;
                    int py = y + row * scale;
                    for (int sy = 0; sy < scale; sy++)
                    {
                        int yy = py + sy;
                        if ((uint)yy >= H) continue;
                        int xs = px < 0 ? 0 : px;
                        int xe = px + run * scale;
                        if (xe > W) xe = W;
                        if (xe > xs)
                        {
                            ushort* p = fb + yy * W + xs;
                            for (int xx = xs; xx < xe; xx++) *p++ = c;
                        }
                    }
                    col += run;
                }
            }
            cx += 8 * scale;
        }
    }

    private static unsafe void BarPtr(ushort* fb, int x, int y, int w, int h, double frac, ushort fill, ushort border)
    {
        frac = Math.Clamp(frac, 0, 1);
        FillPtr(fb, x, y, w, h, CBarBg);
        int fw = (int)Math.Round((w - 2) * frac);
        if (fw > 0) FillPtr(fb, x + 1, y + 1, fw, h - 2, fill);
        RectPtr(fb, x, y, w, h, border);
    }

    private static void DrawFrame(double t, long frames, double fps = 0, SysStats? stats = null)
    {
        Array.Copy(Bg16, Fb16, Fb16.Length);
        stats ??= new SysStats();
        var now = DateTime.Now;
        unsafe
        {
            fixed (ushort* fb = Fb16)
            {
                // Clock.
                string clock = now.ToString("HH:mm:ss", CultureInfo.InvariantCulture);
                TextPtr(fb, 472, 133, clock, CText, 4);
                TextPtr(fb, 472, 170, now.ToString("yyyy-MM-dd  ddd", CultureInfo.InvariantCulture).ToUpperInvariant(), CCyan, 1);

                // Right card dynamic values.
                string up = $"{(int)(stats.Uptime / 3600):00}:{(int)(stats.Uptime / 60) % 60:00}:{(int)stats.Uptime % 60:00}";
                TextPtr(fb, 472, 205, up, CText, 3);
                TextPtr(fb, 472, 232, $"KERNEL {stats.Kernel}", CDim, 1);
                TextPtr(fb, 472, 258, stats.Load1.ToString("0.00", CultureInfo.InvariantCulture), CCyan, 3);
                TextPtr(fb, 672, 258, ".NET 8.0.34", CDim, 1);

                long used = stats.MemTotalKb - stats.MemAvailKb;
                string mem = $"{(used / 1024.0):0}M / {(stats.MemTotalKb / 1024.0):0}M";
                TextPtr(fb, 472, 298, mem, CText, 2);
                BarPtr(fb, 640, 302, 116, 12, stats.MemTotalKb > 0 ? used / (double)stats.MemTotalKb : 0, CYellow, CGrid565);

                string oper = stats.Oper == "up" ? "LINK UP" : "NO LINK";
                TextPtr(fb, 532, 324, oper, stats.Oper == "up" ? CGreen : CRed, 1);
                TextPtr(fb, 600, 324, stats.Mac, CDim, 1);

                // Waveform panel dynamic.
                int gx = 46, gy = 158, gw = 378, gh = 158;
                int mid = gy + gh / 2;
                int prevY = mid;
                for (int x = 0; x < gw; x += 2)
                {
                    double p = x / (double)gw;
                    double y1 = Math.Sin(p * Math.PI * 6 - t * 3.2) * 38;
                    double y2 = Math.Sin(p * Math.PI * 15 + t * 5.0) * 11;
                    double env = 0.65 + 0.35 * Math.Sin(p * Math.PI * 2 + t * 1.3);
                    int y = mid + (int)((y1 + y2) * env);
                    if (x > 0) LinePtr(fb, gx + x - 2, prevY, gx + x, y, x % 16 < 8 ? CCyan : CCyan2, 2);
                    prevY = y;
                }
                int scanX = gx + (int)((t * 70) % gw);
                FillPtr(fb, scanX, gy, 2, gh, CRed);
                FillPtr(fb, gx, mid, gw, 1, CMidLine);
                TextPtr(fb, 46, 318, $"t={t:0.0}s", CDim, 1);
                TextPtr(fb, 132, 318, "R=1.0V/div  T=100us/div", CDim, 1);
                TextPtr(fb, 332, 318, $"fPH={stats.Load1:0.00}", CDim, 1);

                // Bottom bar dynamic: animated segments + frame/fps.
                int segX = 30;
                for (int i = 0; i < 30; i++)
                {
                    double v = 0.25 + 0.75 * (0.5 + 0.5 * Math.Sin(t * 2.0 + i * 0.5));
                    uint c = i % 7 == 0 ? ColRed : (i % 3 == 0 ? ColCyan : ColGreen);
                    FillPtr(fb, segX, 408, 13, 4, To565(Mix(0x001A2434, c, v)));
                    segX += 16;
                }
                TextPtr(fb, 560, 384, $"{fps:00.0} fps", CGreen, 2);
                TextPtr(fb, 700, 384, $"#{frames:000000}", CDim, 1);
            }
        }
    }

    private static void WritePpm(string path)
    {
        using var fs = File.Create(path);
        fs.Write(Encoding.ASCII.GetBytes($"P6\n{W} {H}\n255\n"));
        byte[] row = new byte[W * 3];
        for (int y = 0; y < H; y++)
        {
            for (int x = 0; x < W; x++)
            {
                ushort v = Fb16[y * W + x];
                int r = (v >> 11) & 0x1F, g = (v >> 5) & 0x3F, b = v & 0x1F;
                row[x * 3] = (byte)((r * 255 + 15) / 31);
                row[x * 3 + 1] = (byte)((g * 255 + 31) / 63);
                row[x * 3 + 2] = (byte)((b * 255 + 15) / 31);
            }
            fs.Write(row);
        }
    }

    private static unsafe void PrepareOutput(FileStream fb)
    {
        fb.Position = 0;
        if (_bpp == 32)
        {
            int outSize = _stride * H;
            if (_outBuf == null || _outBuf.Length != outSize)
                _outBuf = new byte[outSize];
            for (int y = 0; y < H; y++)
            {
                int sy = _flipY ? (H - 1 - y) : y;
                int d = y * _stride;
                int sbase = sy * W;
                for (int x = 0; x < W; x++)
                {
                    ushort v = Fb16[sbase + (_flipX ? W - 1 - x : x)];
                    int r = ((v >> 11) & 0x1F) * 255 / 31;
                    int g = ((v >> 5) & 0x3F) * 255 / 63;
                    int b = (v & 0x1F) * 255 / 31;
                    int o = d + x * 4;
                    _outBuf[o] = (byte)b;
                    _outBuf[o + 1] = (byte)g;
                    _outBuf[o + 2] = (byte)r;
                    _outBuf[o + 3] = 0;
                }
            }
        }
        else
        {
            int words = _stride / 2;
            int need = words * H;
            if (_out16 == null || _out16.Length != need)
                _out16 = new ushort[need];
            fixed (ushort* src = Fb16, dst = _out16)
            {
                if (!_flipX)
                {
                    for (int y = 0; y < H; y++)
                    {
                        int sy = _flipY ? (H - 1 - y) : y;
                        Buffer.MemoryCopy(src + sy * W, dst + y * words, (long)_stride, W * 2);
                    }
                }
                else
                {
                    for (int y = 0; y < H; y++)
                    {
                        int sy = _flipY ? (H - 1 - y) : y;
                        ushort* s = src + sy * W;
                        ushort* d = dst + y * words;
                        for (int x = 0; x < W; x++) d[x] = s[W - 1 - x];
                    }
                }
            }
        }
    }

    private static void WriteOutput(FileStream fb)
    {
        if (_bpp == 32)
            fb.Write(_outBuf!, 0, _stride * H);
        else
            fb.Write(MemoryMarshal.AsBytes(_out16.AsSpan()));
    }
}
