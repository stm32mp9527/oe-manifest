using System.Diagnostics;
using System.Globalization;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using LVGLSharp;
using LVGLSharp.Drawing;
using LVGLSharp.Forms;
using LVGLSharp.Interop;
using static LVGLSharp.Interop.LVGL;

namespace LvglSharpDemo;

/// <summary>
/// LVGLSharp host for "Starry Night Pilot": a full-screen LVGL canvas rendered by
/// StarryNightGame, plus a few tiny LVGL widgets (exit button, autopilot badge,
/// Chinese control hint, splash screen and pointer cursor). Everything is drawn
/// with LVGLSharp.Forms + native LVGL, with no X11/Wayland/Qt/SDL on the board.
/// </summary>
public sealed unsafe class MainForm : Form
{
    private static MainForm? s_active;

    [DllImport("lvgl", CallingConvention = CallingConvention.Cdecl, EntryPoint = "lv_tiny_ttf_create_data_ex")]
    private static extern lv_font_t* lv_tiny_ttf_create_data_ex(void* data, nuint dataSize, int fontSize, int kerning, nuint cacheSize);

    private static readonly float[] s_fontBuckets = [10f, 14f, 17f, 21f, 36f];

    private readonly Dictionary<Control, float> _fontSizes = new();
    private readonly Dictionary<int, nint> _fontsByPx = new();
    private byte[]? _fontBytes;
    private GCHandle _fontPin;
    private readonly int _fbWidth, _fbHeight;

    private StarryNightGame? _game;
    private GameAudio? _audio;
    private lv_obj_t* _exitButton, _modePill, _modeLabel, _hintLabel;
    private nint _splashPanel, _splashBar, _splashText;
    private lv_obj_t* _splashBarObj;
    private long _splashStartMs;
    private int _splashLastBarW = -1, _splashLastDots = -1;
    private const int SplashMinMs = 650;
    private const int FrameIntervalMs = 46; // ~20 fps target on the Cortex-A7 (keeps the single core responsive)

    private lv_indev_t* _indev;
    private bool _pointerRelative;
    private uint _lastPointerVersion;
    private int _lastPointerX = -1, _lastPointerY = -1;
    private bool _lastPointerLeft, _lastPointerRight;
    private bool _lastFrameManual;
    private long _lastTickMs, _nextFrameMs;
    private bool _started;
    private bool _exiting;

    private static readonly Color ColBg = Color.FromArgb(6, 16, 38);

    public MainForm()
    {
        s_active = this;
        (_fbWidth, _fbHeight) = ReadFrameBufferSize();
        Text = "Starry Night Pilot - LVGLSharp .NET 10";
        FormBorderStyle = FormBorderStyle.None;
        ClientSize = new Size(_fbWidth, _fbHeight);
        BackColor = ColBg;
        ForeColor = Color.FromArgb(247, 231, 166);
        Font = new Font("Noto Sans CJK SC", 14f);
        Load += (_, _) => StartApp();

    }

    private void StartApp()
    {
        if (_started) return;
        _started = true;
        var root = lv_scr_act();
        if (root != null)
        {
            lv_obj_set_style_bg_opa(root, 255, 0);
            lv_obj_set_style_bg_color(root, lv_color_make(6, 16, 38), 0);
        }

        var fontPath = Path.Combine(AppContext.BaseDirectory, "assets", "fonts", "NotoSansSC-Regular.otf");
        if (File.Exists(fontPath)) LoadTinyFonts(fontPath);

        // Splash sits on the system layer, above all game widgets.
        if (_fontsByPx.Count > 0) CreateSplash();

        _game = new StarryNightGame();
        _audio = new GameAudio();
        _game.Audio = _audio;
        _game.Attach(root);
        _audio.Start();

        CreateOverlayWidgets();

        _indev = lv_indev_get_next(null);
        if (_indev != null && Program.PointerIsRelative)
        {
            _pointerRelative = NativePointer.InstallAll(_indev, Program.PointerDevices, _fbWidth, _fbHeight);
        }
        // The game canvas paints its own pixel-style reticle at the pointer position,
        // so no LVGL cursor object is needed on the system layer.

        _splashStartMs = Environment.TickCount64;
        _lastTickMs = _splashStartMs;
        _nextFrameMs = 0;
        Console.WriteLine($"lvglsharp-demo: Starry Night Pilot ready (fb={_fbWidth}x{_fbHeight}, game={StarryNightGame.FW}x{StarryNightGame.FH}, pointer={(_pointerRelative ? "native-evdev" : "lvgl-evdev")})");
    }

    // ------------------------------------------------------------------ fonts
    private void LoadTinyFonts(string fontPath)
    {
        try
        {
            _fontBytes = File.ReadAllBytes(fontPath);
            _fontPin = GCHandle.Alloc(_fontBytes, GCHandleType.Pinned);
            byte* data = (byte*)_fontPin.AddrOfPinnedObject();
            foreach (float px in s_fontBuckets)
            {
                int size = (int)MathF.Round(px);
                var font = lv_tiny_ttf_create_data_ex(data, (nuint)_fontBytes.Length, size, (int)lv_font_kerning_t.LV_FONT_KERNING_NONE, 128);
                if (font == null)
                {
                    Console.Error.WriteLine($"lvglsharp-demo: tiny_ttf create failed for {size}px");
                    continue;
                }
                _fontsByPx[size] = (nint)font;
            }
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine("lvglsharp-demo: tiny_ttf font load failed: " + ex.Message);
        }
    }

    private nint FontFor(int px) => _fontsByPx.TryGetValue(px, out var font) ? font : 0;

    private unsafe void StyleTextFont(lv_obj_t* obj, int px)
    {
        nint f = FontFor(px);
        if (f != 0) lv_obj_set_style_text_font(obj, (lv_font_t*)f, 0);
    }

    private static unsafe void SetLvText(lv_obj_t* obj, string text)
    {
        var bytes = Encoding.UTF8.GetBytes(text + "\0");
        fixed (byte* p = bytes) lv_label_set_text(obj, p);
    }

    // ---------------------------------------------------------------- overlays
    private unsafe void CreateOverlayWidgets()
    {
        var top = lv_layer_top();

        int uw = _fbWidth == 800 ? 0 : _fbWidth - 800;
        int uh = _fbHeight == 480 ? 0 : _fbHeight - 480;
        // --- exit button, top-right (returns to the V10 dashboard via v10-dashboard-resume)
        _exitButton = lv_button_create(top);
        lv_obj_set_pos(_exitButton, 724 + uw, 10);
        lv_obj_set_size(_exitButton, 68, 34);
        lv_obj_set_style_radius(_exitButton, 8, 0);
        lv_obj_set_style_bg_color(_exitButton, lv_color_make(11, 33, 72), 0);
        lv_obj_set_style_bg_opa(_exitButton, 240, 0);
        lv_obj_set_style_bg_color(_exitButton, lv_color_make(27, 60, 116), (uint)lv_state_t.LV_STATE_PRESSED);
        lv_obj_set_style_border_color(_exitButton, lv_color_make(242, 212, 138), 0);
        lv_obj_set_style_border_width(_exitButton, 1, 0);
        lv_obj_set_style_border_opa(_exitButton, 255, 0);
        lv_obj_set_style_shadow_width(_exitButton, 0, 0);
        lv_obj_set_style_outline_width(_exitButton, 0, 0);
        lv_obj_set_style_pad_all(_exitButton, 0, 0);
        lv_obj_remove_flag(_exitButton, lv_obj_flag_t.LV_OBJ_FLAG_SCROLLABLE);
        var exitLabel = lv_label_create(_exitButton);
        SetLvText(exitLabel, "退出");
        lv_obj_set_style_text_color(exitLabel, lv_color_make(250, 236, 184), 0);
        StyleTextFont(exitLabel, 17);
        lv_obj_center(exitLabel);
        lv_obj_add_event_cb(_exitButton, &ExitButtonCallback, lv_event_code_t.LV_EVENT_CLICKED, null);

        // --- autopilot / manual pill below the exit button
        _modePill = lv_obj_create(top);
        lv_obj_set_pos(_modePill, 606 + uw, 50);
        lv_obj_set_size(_modePill, 104, 28);
        lv_obj_set_style_radius(_modePill, 9, 0);
        lv_obj_set_style_bg_color(_modePill, lv_color_make(6, 19, 45), 0);
        lv_obj_set_style_bg_opa(_modePill, 214, 0);
        lv_obj_set_style_border_color(_modePill, lv_color_make(74, 124, 172), 0);
        lv_obj_set_style_border_width(_modePill, 1, 0);
        lv_obj_set_style_border_opa(_modePill, 220, 0);
        lv_obj_set_style_shadow_width(_modePill, 0, 0);
        lv_obj_set_style_pad_all(_modePill, 0, 0);
        lv_obj_remove_flag(_modePill, lv_obj_flag_t.LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(_modePill, lv_obj_flag_t.LV_OBJ_FLAG_CLICKABLE);
        _modeLabel = lv_label_create(_modePill);
        SetLvText(_modeLabel, "自动巡航");
        lv_obj_set_style_text_color(_modeLabel, lv_color_make(111, 220, 235), 0);
        StyleTextFont(_modeLabel, 14);
        lv_obj_center(_modeLabel);

        // --- static Chinese control hint in the dark strip at the bottom
        _hintLabel = lv_label_create(top);
        SetLvText(_hintLabel, "移动鼠标控制机头  ·  左键长按加速  ·  右键发射机炮  ·  静置 3 秒自动巡航");
        lv_obj_set_style_text_color(_hintLabel, lv_color_make(244, 231, 184), 0);
        StyleTextFont(_hintLabel, 14);
        lv_obj_set_width(_hintLabel, 800);
        lv_obj_set_style_text_align(_hintLabel, lv_text_align_t.LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(_hintLabel, 0, 452);
        lv_obj_remove_flag(_hintLabel, lv_obj_flag_t.LV_OBJ_FLAG_CLICKABLE);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void ExitButtonCallback(lv_event_t* e)
    {
        var form = s_active;
        if (form != null) form.OnExitClicked();
    }

    private unsafe void UpdateModePill(bool manual)
    {
        if (_modeLabel == null) return;
        SetLvText(_modeLabel, manual ? "手动驾驶" : "自动巡航");
        lv_obj_set_style_text_color(_modeLabel, manual ? lv_color_make(255, 156, 86) : lv_color_make(111, 220, 235), 0);
        lv_obj_center(_modeLabel);
    }

    // ----------------------------------------------------------------- splash
    private unsafe void CreateSplash()
    {
        var layer = lv_layer_sys();
        var panel = lv_obj_create(layer);
        lv_obj_set_pos(panel, 0, 0);
        lv_obj_set_size(panel, _fbWidth, _fbHeight);
        lv_obj_set_style_bg_color(panel, lv_color_make(6, 18, 44), 0);
        lv_obj_set_style_bg_opa(panel, 255, 0);
        lv_obj_set_style_border_width(panel, 0, 0);
        lv_obj_set_style_radius(panel, 0, 0);
        lv_obj_set_style_shadow_width(panel, 0, 0);
        lv_obj_set_style_pad_all(panel, 0, 0);
        lv_obj_add_flag(panel, lv_obj_flag_t.LV_OBJ_FLAG_CLICKABLE);
        _splashPanel = (nint)panel;

        // few decorative pixel stars around the title
        var stars = lv_label_create(panel);
        SetLvText(stars, "+        .          *        .          +        .");
        lv_obj_set_style_text_color(stars, lv_color_make(255, 205, 95), 0);
        StyleTextFont(stars, 21);
        lv_obj_align(stars, lv_align_t.LV_ALIGN_CENTER, 0, -96);

        var title = lv_label_create(panel);
        SetLvText(title, "STARRY NIGHT PILOT");
        StyleTextFont(title, 36);
        lv_obj_set_style_text_color(title, lv_color_make(250, 232, 165), 0);
        lv_obj_align(title, lv_align_t.LV_ALIGN_CENTER, 0, -42);

        var sub = lv_label_create(panel);
        SetLvText(sub, "LVGLSharp .NET 10  |  3D pixel flight  |  STM32MP135F");
        StyleTextFont(sub, 17);
        lv_obj_set_style_text_color(sub, lv_color_make(128, 202, 228), 0);
        lv_obj_align(sub, lv_align_t.LV_ALIGN_CENTER, 0, 4);

        var barBg = lv_obj_create(panel);
        lv_obj_set_size(barBg, 360, 8);
        lv_obj_align(barBg, lv_align_t.LV_ALIGN_CENTER, 0, 46);
        lv_obj_set_style_bg_color(barBg, lv_color_make(20, 44, 92), 0);
        lv_obj_set_style_bg_opa(barBg, 255, 0);
        lv_obj_set_style_radius(barBg, 4, 0);
        lv_obj_set_style_border_width(barBg, 0, 0);
        lv_obj_set_style_pad_all(barBg, 0, 0);

        var bar = lv_obj_create(barBg);
        _splashBarObj = bar;
        lv_obj_set_pos(bar, 0, 0);
        lv_obj_set_size(bar, 4, 8);
        lv_obj_set_style_bg_color(bar, lv_color_make(250, 208, 100), 0);
        lv_obj_set_style_bg_opa(bar, 255, 0);
        lv_obj_set_style_radius(bar, 4, 0);
        lv_obj_set_style_border_width(bar, 0, 0);
        lv_obj_set_style_pad_all(bar, 0, 0);
        _splashBar = (nint)bar;

        var status = lv_label_create(panel);
        _splashText = (nint)status;
        SetLvText(status, "Painting the sky");
        StyleTextFont(status, 14);
        lv_obj_set_style_text_color(status, lv_color_make(143, 176, 206), 0);
        lv_obj_align(status, lv_align_t.LV_ALIGN_CENTER, 0, 76);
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
            lv_obj_set_width(_splashBarObj, w);
            _splashLastBarW = w;
        }
        int dots = (int)(Math.Max(0, elapsed) / 160) % 4;
        if (dots != _splashLastDots)
        {
            SetLvText((lv_obj_t*)_splashText, "Painting the sky" + new string('.', dots));
            _splashLastDots = dots;
        }
        if (elapsed >= SplashMinMs)
        {
            lv_obj_delete((lv_obj_t*)_splashPanel);
            _splashPanel = _splashBar = _splashText = 0;
            _lastTickMs = Environment.TickCount64;
            _nextFrameMs = 0;
        }
    }

    // ------------------------------------------------------------ frame pump
    protected override void OnMessageLoopIteration()
    {
        if (!_started || _exiting) return;
        if (_splashPanel != 0)
        {
            UpdateSplashAnimation();
            return;
        }
        if (_game == null) return;

        long now = Environment.TickCount64;
        if (now < _nextFrameMs) return;
        long dtMs = Math.Clamp(now - _lastTickMs, 8, 80);
        _lastTickMs = now;
        _nextFrameMs = now + FrameIntervalMs;

        ReadPointer(now);

        _game.Update(dtMs / 1000f, now);
        bool manualNow = _game.IsManualMode;
        _audio?.UpdateState(_game.Speed, _game.BoostAmount, manualNow);
        _game.Render();
        _game.Invalidate();

        bool manual = _game.IsManualMode;
        if (manual != _lastFrameManual)
        {
            _lastFrameManual = manual;
            UpdateModePill(manual);
            _audio?.ModeSwitch();
            Console.WriteLine($"lvglsharp-demo: flight mode -> {(manual ? "MANUAL (mouse)" : "AUTO PILOT (idle 3s)")}");
        }
    }

    private void ReadPointer(long now)
    {
        int fbX = _lastPointerX, fbY = _lastPointerY;
        bool left = _lastPointerLeft, right = _lastPointerRight;
        bool changed = false;

        if (_pointerRelative)
        {
            int x = NativePointer.X, y = NativePointer.Y;
            bool l = NativePointer.LeftDown, r = NativePointer.RightDown;
            uint ver = NativePointer.ActivityVersion;
            if (ver != _lastPointerVersion || x != _lastPointerX || y != _lastPointerY || l != _lastPointerLeft || r != _lastPointerRight)
            {
                _lastPointerVersion = ver;
                fbX = x; fbY = y; left = l; right = r;
                _lastPointerX = x; _lastPointerY = y; _lastPointerLeft = l; _lastPointerRight = r;
                changed = true;
            }
        }
        else if (_indev != null)
        {
            lv_point_t pt;
            lv_indev_get_point(_indev, &pt);
            bool l = lv_indev_get_state(_indev) == lv_indev_state_t.LV_INDEV_STATE_PRESSED;
            int x = pt.x, y = pt.y;
            if (x != _lastPointerX || y != _lastPointerY || l != _lastPointerLeft)
            {
                fbX = x; fbY = y; left = l; right = false;
                _lastPointerX = x; _lastPointerY = y; _lastPointerLeft = l;
                changed = true;
            }
        }

        if (_game == null) return;
        if (changed) _game.NotifyPointerEvent(fbX, fbY, left, right, now);
        else _game.SetButtons(left, right, now);
    }

    // ------------------------------------------------------------------ exit
    private void OnExitClicked()
    {
        if (_exiting) return;
        _exiting = true;
        Console.WriteLine("lvglsharp-demo: exit requested via UI button");
        try { _audio?.Dispose(); } catch { }
        _audio = null;
        bool resumed = false;
        const string resumeTool = "/usr/bin/v10-dashboard-resume";
        if (File.Exists(resumeTool))
        {
            try
            {
                using var p = Process.Start(new ProcessStartInfo(resumeTool) { UseShellExecute = false });
                if (p != null)
                {
                    if (p.WaitForExit(3000)) resumed = p.ExitCode == 0;
                    else { try { p.Kill(true); } catch { } }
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
            // No legacy dashboard on this image: leave a clean black screen instead of a stale UI.
            try
            {
                int stride = _fbWidth * 2;
                try { stride = int.Parse(File.ReadAllText("/sys/class/graphics/fb0/stride").Trim(), CultureInfo.InvariantCulture); } catch { }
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

    private static (int W, int H) ReadFrameBufferSize()
    {
        try
        {
            var forced = Environment.GetEnvironmentVariable("LVGLSHARP_FB_SIZE");
            if (!string.IsNullOrWhiteSpace(forced))
            {
                var fp = forced.ToLowerInvariant().Split('x');
                if (fp.Length == 2 && int.TryParse(fp[0], out int fw) && int.TryParse(fp[1], out int fh) && fw > 0 && fh > 0)
                    return (fw, fh);
            }
            var raw = File.ReadAllText("/sys/class/graphics/fb0/virtual_size").Trim();
            var p = raw.Split(',');
            if (p.Length == 2 && int.TryParse(p[0], out int w) && int.TryParse(p[1], out int h) && w > 0 && h > 0)
                return (w, h);
        }
        catch { }
        return (800, 480);
    }
}
