using System.Diagnostics;
using System.Globalization;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using LVGLSharp;
using LVGLSharp.Drawing;
using LVGLSharp.Forms;
using LVGLSharp.Interop;
using static LVGLSharp.Interop.LVGL;

namespace LvglSharpDemo;

public sealed unsafe class MainForm : Form
{
    private static readonly Color ColBg = Rgb(4, 9, 16);
    private static readonly Color ColCard = Rgb(17, 33, 55);
    private static readonly Color ColCard2 = Rgb(26, 50, 82);
    private static readonly Color ColLine = Rgb(36, 66, 92);
    private static readonly Color ColWhite = Rgb(240, 246, 255);
    private static readonly Color ColMuted = Rgb(143, 166, 196);
    private static readonly Color ColDim = Rgb(94, 116, 144);
    private static readonly Color ColGreen = Rgb(0, 255, 136);
    private static readonly Color ColCyan = Rgb(51, 214, 255);
    private static readonly Color ColMagenta = Rgb(255, 59, 141);
    private static readonly Color ColYellow = Rgb(255, 209, 102);
    private static readonly FieldInfo s_lvglHandleField = typeof(Control).GetField("_lvglObjectHandle", BindingFlags.Instance | BindingFlags.NonPublic)!;

    private static readonly bool s_debugPointer = Environment.GetEnvironmentVariable("LVGLSHARP_DEBUG_POINTER") == "1";
    private int _dbgState = -1, _dbgX = -1, _dbgY = -1;

    [DllImport("lvgl", CallingConvention = CallingConvention.Cdecl, EntryPoint = "lv_tiny_ttf_create_data_ex")]
    private static extern lv_font_t* lv_tiny_ttf_create_data_ex(void* data, nuint dataSize, int fontSize, int kerning, nuint cacheSize);

    private readonly float _scale;
    private readonly float _offX, _offY;
    private readonly int _fbWidth, _fbHeight;
    private readonly Label _clockLabel = new();
    private readonly Label _dateLabel = new();
    private readonly Label _uptimeLabel = new();
    private readonly Label _tempLabel = new();
    private readonly Label _memLabel = new();
    private readonly Label _kernelLabel = new();
    private readonly Label _liveLabel = new();
    private readonly Label _helloLabel = new();
    private readonly Label _clickLabel = new();
    private readonly Button _pingButton = new();
    private readonly Button _exitButton = new();
    private readonly Panel _headerAccent = new();
    private readonly Panel _liveDot = new();
    private readonly Dictionary<Control, float> _fontSizes = new();
    private readonly Dictionary<int, nint> _fontsByPx = new();
    private bool _fontsApplied;
    private byte[]? _fontBytes;
    private GCHandle _fontPin;
    private nint _splashPanel, _splashBar, _splashText;
    private const int SplashMinMs = 700;
    private long _splashStartMs;
    private int _splashLastBarW = -1, _splashLastDots = -1;
    private long _lastSecond = -1;
    private int _clicks;
    private string _kernelText = string.Empty;

    public MainForm()
    {
        (_fbWidth, _fbHeight) = ReadFrameBufferSize();
        _scale = Math.Min(_fbWidth / 1280f, _fbHeight / 720f);
        _offX = (_fbWidth - 1280f * _scale) / 2f;
        _offY = (_fbHeight - 720f * _scale) / 2f;

        Text = "STM32MP135F LVGLSharp Demo";
        FormBorderStyle = FormBorderStyle.None;
        ClientSize = new Size(_fbWidth, _fbHeight);
        BackColor = ColBg;
        ForeColor = ColWhite;
        Font = new Font("Noto Sans CJK SC", 14f * _scale);
        Load += (_, _) => StartSplashAndFontQueue();

        // All coordinates below are in a 1280x720 design space and are scaled by _scale.
        // Header
        _headerAccent.BackColor = ColGreen;
        _headerAccent.EnableLvglInputEvents = false;
        _headerAccent.Location = P(40, 34, 6, 64);
        _headerAccent.Size = S(6, 64);
        Controls.Add(_headerAccent);
        AddLabel("STM32MP135F  |  LVGLSharp", 62, 28, 640, 52, 30f, ColWhite, bold: true);
        AddLabel("OpenSTLinux 6.6  |  .NET 10  |  LVGLSharp 9.5  |  RGB565 FrameBuffer", 64, 78, 760, 30, 13.5f, ColMuted);
        _helloLabel.Text = "HELLO SHUHE";
        _helloLabel.Location = P(760, 32, 300, 46);
        _helloLabel.Size = S(300, 46);
        _helloLabel.ForeColor = ColCyan;
        Controls.Add(_helloLabel);
        TrackFont(_helloLabel, 34f);
        _liveDot.BackColor = ColGreen;
        _liveDot.EnableLvglInputEvents = false;
        _liveDot.Location = P(1104, 46, 14, 14);
        _liveDot.Size = S(14, 14);
        Controls.Add(_liveDot);
        _liveLabel.Text = "LIVE";
        _liveLabel.Location = P(1126, 38, 120, 30);
        _liveLabel.Size = S(120, 30);
        _liveLabel.ForeColor = ColGreen;
        Controls.Add(_liveLabel);
        TrackFont(_liveLabel, 14f);

        AddPanel(40, 112, 1200, 2, ColLine);

        // Top status cards
        float cardY = 136;
        float cardH = 124;
        float gap = 16;
        float cardW = (1200 - gap * 3) / 4f;
        AddStatusCard(40 + 0 * (cardW + gap), cardY, cardW, cardH, "SOC", "STM32MP135F", "Cortex-A7 650 MHz", ColGreen);
        AddStatusCard(40 + 1 * (cardW + gap), cardY, cardW, cardH, "DISPLAY", $"{_fbWidth} x {_fbHeight}", "RGB565 | /dev/fb0", ColCyan);
        AddStatusCard(40 + 2 * (cardW + gap), cardY, cardW, cardH, "RUNTIME", ".NET 10", "LVGLSharp 9.5.1 | ARM32", ColYellow);
        AddStatusCard(40 + 3 * (cardW + gap), cardY, cardW, cardH, "AUTOSTART", "systemd", "lvglsharp-demo.service", ColMagenta);

        // Clock / uptime card
        float mainY = cardY + cardH + 18;
        float mainH = 264;
        AddCard(40, mainY, 690, mainH, "LIVE CLOCK & UPTIME", ColCyan);
        _clockLabel.Text = "--:--:--";
        _clockLabel.Location = P(64, mainY + 48, 420, 92);
        _clockLabel.Size = S(420, 92);
        _clockLabel.ForeColor = ColWhite;
        Controls.Add(_clockLabel);
        TrackFont(_clockLabel, 58f);
        _dateLabel.Text = "----";
        _dateLabel.Location = P(68, mainY + 142, 420, 34);
        _dateLabel.Size = S(420, 34);
        _dateLabel.ForeColor = ColMuted;
        Controls.Add(_dateLabel);
        TrackFont(_dateLabel, 16f);
        AddLabel("BOARD UPTIME", 486, mainY + 66, 200, 26, 12f, ColDim);
        _uptimeLabel.Text = "00:00:00";
        _uptimeLabel.Location = P(486, mainY + 92, 220, 62);
        _uptimeLabel.Size = S(220, 62);
        _uptimeLabel.ForeColor = ColGreen;
        Controls.Add(_uptimeLabel);
        TrackFont(_uptimeLabel, 34f);
        AddPanel(64, mainY + 188, 642, 1, ColLine);
        _clickLabel.Text = "LVGLSharp button events: 0";
        _clickLabel.Location = P(68, mainY + 204, 420, 30);
        _clickLabel.Size = S(420, 30);
        _clickLabel.ForeColor = ColMuted;
        Controls.Add(_clickLabel);
        TrackFont(_clickLabel, 14f);

        // System monitor card
        AddCard(748, mainY, 492, mainH, "SYSTEM MONITOR", ColGreen);
        AddMetricRow(772, mainY + 58, "KERNEL", out _kernelLabel, ColWhite);
        AddMetricRow(772, mainY + 106, "TEMP", out _tempLabel, ColYellow);
        AddMetricRow(772, mainY + 154, "MEMORY", out _memLabel, ColCyan);
        AddMetricRow(772, mainY + 202, "HOSTNAME", out Label hostLabel, ColMagenta);
        hostLabel.Text = SafeHostName();

        // Footer card
        float footY = mainY + mainH + 18;
        AddCard(40, footY, 1200, 112, "FRAMEBUFFER GRAPHICS | LVGLSharp.Forms + LVGL", ColMagenta);
        AddLabel("Rendered by LVGL on /dev/fb0 without X11 / Wayland / Qt / SDL", 68, footY + 54, 680, 32, 14f, ColMuted);
        _pingButton.Text = "  SEND EVENT  ";
        _pingButton.Location = P(820, footY + 48, 180, 46);
        _pingButton.Size = S(180, 46);
        _pingButton.BackColor = ColGreen;
        _pingButton.ForeColor = ColBg;
        _pingButton.UseVisualStyleBackColor = false;
        _pingButton.Click += (_, _) => OnPingClicked();
        Controls.Add(_pingButton);
        TrackFont(_pingButton, 14f);
        _exitButton.Text = "退出 EXIT";
        _exitButton.Location = P(1020, footY + 48, 180, 46);
        _exitButton.Size = S(180, 46);
        _exitButton.BackColor = ColMagenta;
        _exitButton.ForeColor = ColWhite;
        _exitButton.UseVisualStyleBackColor = false;
        _exitButton.Click += (_, _) => OnExitClicked();
        Controls.Add(_exitButton);
        TrackFont(_exitButton, 14f);
        AddLabel("Yocto: meta-lvglsharp  |  中文显示 / dashboard 06 entry", 40, 684, 700, 24, 11.5f, ColDim);

        _kernelText = ReadText("/proc/sys/kernel/osrelease");
        if (string.IsNullOrWhiteSpace(_kernelText)) _kernelText = Environment.OSVersion.VersionString;
        _kernelLabel.Text = _kernelText;
    }

    protected override void OnMessageLoopIteration()
    {
        if (!_fontsApplied) return;
        if (_splashPanel != 0)
        {
            UpdateSplashAnimation();
            return;
        }
        if (s_debugPointer)
        {
            var di = lv_indev_get_next(null);
            if (di != null)
            {
                int st = (int)lv_indev_get_state(di);
                lv_point_t pt; lv_indev_get_point(di, &pt);
                if (st != _dbgState || pt.x != _dbgX || pt.y != _dbgY)
                {
                    Console.WriteLine($"lvglsharp-demo: pointer state={st} point={pt.x},{pt.y}");
                    _dbgState = st; _dbgX = pt.x; _dbgY = pt.y;
                }
            }
        }
        long nowSec = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        if (nowSec == _lastSecond) return;
        bool firstRefresh = _lastSecond < 0;
        _lastSecond = nowSec;
        var now = DateTime.Now;
        // Only the clock updates every second (one small dirty area); slower-changing
        // values refresh every 5s to keep the single Cortex-A7 mostly idle.
        SetLabelText(_clockLabel, now.ToString("HH:mm:ss", CultureInfo.InvariantCulture));
        SetLabelText(_dateLabel, now.ToString("yyyy-MM-dd  dddd", CultureInfo.InvariantCulture));
        if (firstRefresh || nowSec % 5 == 0)
        {
            SetLabelText(_uptimeLabel, FormatUptime(ReadUptimeSeconds()));
            SetLabelText(_tempLabel, ReadTemperature());
            SetLabelText(_memLabel, ReadMemory());
        }
    }

    private void OnPingClicked()
    {
        _clicks++;
        _clickLabel.Text = $"LVGLSharp button events: {_clicks}";
        _clickLabel.ForeColor = ColGreen;
        InvalidateControl(_clickLabel);
        bool odd = (_clicks & 1) == 1;
        _helloLabel.Text = odd ? "HELLO SHUHE!" : "HELLO SHUHE";
        _helloLabel.ForeColor = odd ? ColYellow : ColCyan;
        InvalidateControl(_helloLabel);
        _liveDot.BackColor = ColGreen;
        InvalidateControl(_liveDot);
    }

    private void OnExitClicked()
    {
        Console.WriteLine("lvglsharp-demo: exit requested via UI button");
        bool resumed = false;
        const string resumeTool = "/usr/bin/v10-dashboard-resume";
        if (File.Exists(resumeTool))
        {
            try
            {
                using var p = Process.Start(new ProcessStartInfo(resumeTool) { UseShellExecute = false });
                if (p != null)
                {
                    if (p.WaitForExit(3000))
                    {
                        resumed = p.ExitCode == 0;
                    }
                    else
                    {
                        try { p.Kill(true); } catch { }
                    }
                }
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine("lvglsharp-demo: dashboard resume failed: " + ex.Message);
            }
        }
        if (resumed)
        {
            Console.WriteLine("lvglsharp-demo: legacy dashboard resume requested");
        }
        else
        {
            // No legacy dashboard on this image: leave a clean black screen instead
            // of a stale UI.
            try
            {
                int stride = _fbWidth * 2;
                try
                {
                    stride = int.Parse(File.ReadAllText("/sys/class/graphics/fb0/stride").Trim(), CultureInfo.InvariantCulture);
                }
                catch { }
                using var fs = new FileStream("/dev/fb0", FileMode.Open, FileAccess.Write);
                var zeros = new byte[Math.Max(stride * _fbHeight, 4096)];
                fs.Write(zeros, 0, zeros.Length);
                fs.Flush();
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine("lvglsharp-demo: failed to clear framebuffer: " + ex.Message);
            }
        }
        Environment.Exit(0);
    }

    private static unsafe void SetupPointerCursor()
    {
        var indev = lv_indev_get_next(null);
        if (indev == null)
        {
            Console.WriteLine("lvglsharp-demo: no pointer indev for cursor");
            return;
        }
        if (lv_indev_get_cursor(indev) != null) return;
        var sysLayer = lv_layer_sys();
        var cursor = lv_obj_create(sysLayer);
        if (cursor == null) return;
        lv_obj_set_size(cursor, 14, 14);
        lv_obj_set_style_radius(cursor, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(cursor, lv_color_make(255, 255, 255), 0);
        lv_obj_set_style_bg_opa(cursor, 255, 0);
        lv_obj_set_style_border_color(cursor, lv_color_make(0, 0, 0), 0);
        lv_obj_set_style_border_width(cursor, 2, 0);
        lv_obj_set_style_border_opa(cursor, 255, 0);
        lv_indev_set_cursor(indev, cursor);
        Console.WriteLine($"lvglsharp-demo: pointer cursor created (indev={(nint)indev:x}, cursor={(nint)cursor:x})");
    }

    private static void SetLabelText(Label label, string text)
    {
        if (string.Equals(label.Text, text, StringComparison.Ordinal)) return;
        label.Text = text;
        InvalidateControl(label);
    }

    private static void InvalidateControl(Control control)
    {
        var handle = GetLvglHandle(control);
        if (handle != 0)
        {
            unsafe { lv_obj_invalidate((lv_obj_t*)handle); }
        }
    }

    private static readonly float[] s_fontBuckets = [8f, 10f, 17f, 21f, 36f];

    private void TrackFont(Control control, float pt)
    {
        float px = pt * _scale;
        float best = s_fontBuckets[0];
        float bestDelta = Math.Abs(px - best);
        for (int i = 1; i < s_fontBuckets.Length; i++)
        {
            float delta = Math.Abs(px - s_fontBuckets[i]);
            if (delta < bestDelta) { best = s_fontBuckets[i]; bestDelta = delta; }
        }
        _fontSizes[control] = best;
    }
    private static nint GetLvglHandle(Control control) => (nint)(s_lvglHandleField.GetValue(control) ?? 0L);

    private unsafe void StartSplashAndFontQueue()
    {
        if (_fontsApplied) return;
        var screen = lv_scr_act();
        if (screen != null)
        {
            lv_obj_set_style_bg_opa(screen, 255, 0);
            lv_obj_set_style_bg_color(screen, lv_color_make(4, 9, 16), 0);
        }
        var fontPath = Path.Combine(AppContext.BaseDirectory, "assets", "fonts", "NotoSansSC-Regular.otf");
        if (File.Exists(fontPath)) LoadTinyFonts(fontPath);
        _fontsApplied = true;
        if (_fontsByPx.Count > 0)
        {
            _splashStartMs = Environment.TickCount64;
            CreateSplash();
        }
        // Cursor must be created last so it stays above the splash on sys layer.
        var indev = lv_indev_get_next(null);
        if (indev != null && Program.PointerIsRelative)
            NativePointer.Install(indev, Program.PointerDevice, _fbWidth, _fbHeight);
        SetupPointerCursor();
    }

    private unsafe void LoadTinyFonts(string fontPath)
    {
        _fontBytes = File.ReadAllBytes(fontPath);
        _fontPin = GCHandle.Alloc(_fontBytes, GCHandleType.Pinned);
        byte* data = (byte*)_fontPin.AddrOfPinnedObject();
        foreach (float px in s_fontBuckets)
        {
            int size = (int)MathF.Round(px);
            var font = lv_tiny_ttf_create_data_ex(data, (nuint)_fontBytes.Length, size, (int)lv_font_kerning_t.LV_FONT_KERNING_NONE, 96);
            if (font == null)
            {
                Console.Error.WriteLine($"lvglsharp-demo: tiny_ttf create failed for {size}px");
                continue;
            }
            _fontsByPx[size] = (nint)font;
            foreach (var pair in _fontSizes)
            {
                if (Math.Abs(pair.Value - px) > 0.0001f) continue;
                var handle = GetLvglHandle(pair.Key);
                if (handle == 0) continue;
                var obj = (lv_obj_t*)handle;
                lv_obj_set_style_text_font(obj, font, 0);
                if (pair.Key is Button)
                {
                    var child = lv_obj_get_child(obj, 0);
                    if (child != null) lv_obj_set_style_text_font(child, font, 0);
                }
            }
        }
    }

    private nint FontFor(int px) => _fontsByPx.TryGetValue(px, out var font) ? font : 0;

    private unsafe void CreateSplash()
    {
        var layer = lv_layer_sys();
        var panel = lv_obj_create(layer);
        lv_obj_set_pos(panel, 0, 0);
        lv_obj_set_size(panel, _fbWidth, _fbHeight);
        lv_obj_set_style_bg_color(panel, lv_color_make(4, 9, 16), 0);
        lv_obj_set_style_bg_opa(panel, 255, 0);
        lv_obj_set_style_border_width(panel, 0, 0);
        lv_obj_set_style_radius(panel, 0, 0);
        lv_obj_add_flag(panel, lv_obj_flag_t.LV_OBJ_FLAG_CLICKABLE);
        _splashPanel = (nint)panel;

        var title = lv_label_create(panel);
        SetLvLabel(title, "LVGLSharp .NET 10");
        var font36 = FontFor(36);
        if (font36 != 0) lv_obj_set_style_text_font(title, (lv_font_t*)font36, 0);
        lv_obj_set_style_text_color(title, lv_color_make(0, 255, 136), 0);
        lv_obj_align(title, lv_align_t.LV_ALIGN_CENTER, 0, -48);

        var sub = lv_label_create(panel);
        SetLvLabel(sub, "STM32MP135F  |  OpenSTLinux 6.6  |  Yocto");
        var font17 = FontFor(17);
        if (font17 != 0) lv_obj_set_style_text_font(sub, (lv_font_t*)font17, 0);
        lv_obj_set_style_text_color(sub, lv_color_make(143, 166, 196), 0);
        lv_obj_align(sub, lv_align_t.LV_ALIGN_CENTER, 0, -2);

        var barBg = lv_obj_create(panel);
        lv_obj_set_size(barBg, 360, 8);
        lv_obj_align(barBg, lv_align_t.LV_ALIGN_CENTER, 0, 38);
        lv_obj_set_style_bg_color(barBg, lv_color_make(17, 33, 55), 0);
        lv_obj_set_style_bg_opa(barBg, 255, 0);
        lv_obj_set_style_radius(barBg, 4, 0);
        lv_obj_set_style_border_width(barBg, 0, 0);

        var bar = lv_obj_create(barBg);
        lv_obj_set_pos(bar, 0, 0);
        lv_obj_set_size(bar, 4, 8);
        lv_obj_set_style_bg_color(bar, lv_color_make(0, 255, 136), 0);
        lv_obj_set_style_bg_opa(bar, 255, 0);
        lv_obj_set_style_radius(bar, 4, 0);
        lv_obj_set_style_border_width(bar, 0, 0);
        _splashBar = (nint)bar;

        var status = lv_label_create(panel);
        _splashText = (nint)status;
        SetLvLabel(status, "Starting");
        var font10 = FontFor(10);
        if (font10 != 0) lv_obj_set_style_text_font(status, (lv_font_t*)font10, 0);
        lv_obj_set_style_text_color(status, lv_color_make(94, 116, 144), 0);
        lv_obj_align(status, lv_align_t.LV_ALIGN_CENTER, 0, 66);
    }

    private unsafe void UpdateSplashAnimation()
    {
        if (_splashPanel == 0) return;
        long elapsed = Environment.TickCount64 - _splashStartMs;
        float t = Math.Clamp(elapsed / (float)SplashMinMs, 0f, 1f);
        float eased = 1f - (1f - t) * (1f - t) * (1f - t);
        int w = Math.Max(4, (int)Math.Round(360f * eased));
        if (w != _splashLastBarW)
        {
            lv_obj_set_width((lv_obj_t*)_splashBar, w);
            _splashLastBarW = w;
        }
        int dots = (int)(Math.Max(0, elapsed) / 180) % 4;
        if (dots != _splashLastDots)
        {
            SetLvLabel((lv_obj_t*)_splashText, "Starting" + new string('.', dots));
            _splashLastDots = dots;
        }
        if (elapsed >= SplashMinMs)
        {
            lv_obj_delete((lv_obj_t*)_splashPanel);
            _splashPanel = _splashBar = _splashText = 0;
        }
    }

    private static unsafe void SetLvLabel(lv_obj_t* label, string text)
    {
        var bytes = Encoding.UTF8.GetBytes(text + "\0");
        fixed (byte* p = bytes) lv_label_set_text(label, p);
    }

    private void AddStatusCard(float x, float y, float w, float h, string title, string value, string sub, Color accent)
    {
        AddCard(x, y, w, h, title, accent);
        AddLabel(value, x + 22, y + 40, w - 36, 46, 27f, ColWhite, bold: true);
        AddLabel(sub, x + 22, y + 86, w - 36, 26, 12.5f, ColMuted);
    }

    private void AddCard(float x, float y, float w, float h, string title, Color accent)
    {
        var panel = new Panel();
        panel.BackColor = ColCard;
        panel.EnableLvglInputEvents = false;
        panel.Location = P(x, y, w, h);
        panel.Size = S(w, h);
        Controls.Add(panel);
        var bar = new Panel();
        bar.BackColor = accent;
        bar.EnableLvglInputEvents = false;
        bar.Location = new Point(Scale(14), Scale(14));
        bar.Size = S(4, 22);
        panel.Controls.Add(bar);
        var lab = new Label();
        lab.Text = title;
        lab.Location = new Point(Scale(28), Scale(10));
        lab.Size = S(w - 44, 28);
        lab.ForeColor = accent;
        panel.Controls.Add(lab);
        TrackFont(lab, 12.5f);
    }

    private void AddMetricRow(float x, float y, string title, out Label value, Color color)
    {
        AddLabel(title, x, y, 110, 30, 12.5f, ColDim);
        value = AddLabel("--", x + 118, y - 6, 260, 36, 17f, color, bold: true);
    }

    private Label AddLabel(string text, float x, float y, float w, float h, float pt, Color color, bool bold = false)
    {
        var label = new Label();
        label.Text = text;
        label.Location = P(x, y, w, h);
        label.Size = S(w, h);
        label.ForeColor = color;
        Controls.Add(label);
        TrackFont(label, pt);
        return label;
    }

    private void AddPanel(float x, float y, float w, float h, Color color)
    {
        var panel = new Panel();
        panel.EnableLvglInputEvents = false;
        panel.BackColor = color;
        panel.Location = P(x, y, w, h);
        panel.Size = S(w, h);
        Controls.Add(panel);
    }

    private Point P(float x, float y, float w = 0, float h = 0) =>
        new((int)Math.Round(_offX + x * _scale), (int)Math.Round(_offY + y * _scale));
    private Size S(float w, float h) => new(Math.Max(1, (int)Math.Round(w * _scale)), Math.Max(1, (int)Math.Round(h * _scale)));
    private int Scale(float v) => Math.Max(1, (int)Math.Round(v * _scale));

    private static Color Rgb(byte r, byte g, byte b) => Color.FromArgb(r, g, b);

    private static (int W, int H) ReadFrameBufferSize()
    {
        try
        {
            var raw = File.ReadAllText("/sys/class/graphics/fb0/virtual_size").Trim();
            var p = raw.Split(',');
            if (p.Length == 2 && int.TryParse(p[0], out int w) && int.TryParse(p[1], out int h) && w > 0 && h > 0)
                return (w, h);
        }
        catch { }
        return (1280, 720);
    }

    private static string ReadText(string path)
    {
        try { return File.ReadAllText(path).Trim(); } catch { return string.Empty; }
    }

    private static double ReadUptimeSeconds()
    {
        try
        {
            var raw = File.ReadAllText("/proc/uptime").Trim().Split(' ')[0];
            return double.TryParse(raw, NumberStyles.Float, CultureInfo.InvariantCulture, out double sec) ? sec : 0;
        }
        catch { return 0; }
    }

    private static string FormatUptime(double sec)
    {
        int s = (int)Math.Max(0, sec);
        return $"{s / 3600:00}:{(s / 60) % 60:00}:{s % 60:00}";
    }

    private static string ReadTemperature()
    {
        foreach (var path in new[] { "/sys/class/thermal/thermal_zone0/temp", "/sys/class/thermal/thermal_zone1/temp", "/sys/class/hwmon/hwmon0/temp1_input" })
        {
            try
            {
                var raw = File.ReadAllText(path).Trim();
                if (int.TryParse(raw, out int milli))
                    return (milli / 1000.0).ToString("0.0", CultureInfo.InvariantCulture) + " C";
            }
            catch { }
        }
        return "N/A";
    }

    private static string ReadMemory()
    {
        try
        {
            long total = 0, avail = 0;
            foreach (var line in File.ReadLines("/proc/meminfo"))
            {
                var parts = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
                if (parts.Length < 2) continue;
                if (parts[0] == "MemTotal:") long.TryParse(parts[1], out total);
                else if (parts[0] == "MemAvailable:") long.TryParse(parts[1], out avail);
            }
            if (total <= 0) return "N/A";
            return $"{avail / 1024} MB free / {total / 1024} MB";
        }
        catch { return "N/A"; }
    }

    private static string SafeHostName()
    {
        try { return Environment.MachineName; } catch { return "stm32mp135"; }
    }
}
