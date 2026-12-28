using System.Diagnostics;
using System.Globalization;
using System.Runtime.InteropServices;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Shapes;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.Threading;

namespace AvaloniaFbDemo;

public partial class MainView : UserControl
{
    private readonly DispatcherTimer _timer = new() { Interval = TimeSpan.FromMilliseconds(50) };
    private readonly Stopwatch _sw = Stopwatch.StartNew();
    private long _frames;
    private double _lastFpsT;
    private long _lastFpsFrames;
    private double _fps = 20;
    private int _lastSecond = -1;
    private double _uptime;
    private double _load;
    private long _memTotal, _memAvail;
    private string _net = "end0";

    public MainView()
    {
        InitializeComponent();
        RuntimeText.Text = RuntimeInformation.FrameworkDescription;
        WaveCanvas.SizeChanged += (_, _) => UpdateWave(0);
        _timer.Tick += (_, _) => Tick();
        AttachedToVisualTree += (_, _) => { _timer.Start(); };
        DetachedFromVisualTree += (_, _) => { _timer.Stop(); };
    }

    private void RefreshStats()
    {
        try
        {
            var up = File.ReadAllText("/proc/uptime").Split(' ', StringSplitOptions.RemoveEmptyEntries);
            _uptime = double.Parse(up[0], CultureInfo.InvariantCulture);
        }
        catch { }
        try
        {
            var la = File.ReadAllText("/proc/loadavg").Split(' ', StringSplitOptions.RemoveEmptyEntries);
            _load = double.Parse(la[0], CultureInfo.InvariantCulture);
        }
        catch { }
        try
        {
            foreach (var line in File.ReadLines("/proc/meminfo"))
            {
                if (line.StartsWith("MemTotal:")) _memTotal = ParseKb(line);
                else if (line.StartsWith("MemAvailable:")) _memAvail = ParseKb(line);
            }
        }
        catch { }
        try
        {
            string oper = File.ReadAllText("/sys/class/net/end0/operstate").Trim();
            string mac = File.ReadAllText("/sys/class/net/end0/address").Trim();
            _net = $"end0  {oper}  {mac}";
        }
        catch { _net = "end0"; }
    }

    private static long ParseKb(string line)
    {
        var p = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
        return p.Length > 1 && long.TryParse(p[1], out long v) ? v : 0;
    }

    private void UpdateWave(double t)
    {
        double w = Math.Max(100, WaveCanvas.Bounds.Width);
        double h = Math.Max(80, WaveCanvas.Bounds.Height);
        int n = 96;
        var pts = new List<Point>(n);
        for (int i = 0; i < n; i++)
        {
            double p = i / (double)(n - 1);
            double y = 0.5 + 0.32 * Math.Sin(p * Math.PI * 6 - t * 3.2) * (0.7 + 0.3 * Math.Sin(p * 6.28 + t * 1.3));
            pts.Add(new Point(p * w, y * h));
        }
        WaveLine.Points = pts;
        ScanLine.StartPoint = new Point((t * 80) % w, 0);
        ScanLine.EndPoint = new Point((t * 80) % w, h);
    }

    public void TickOnce() => Tick();

    private void Tick()
    {
        double t = _sw.Elapsed.TotalSeconds;
        _frames++;
        int sec = (int)t;
        if (sec != _lastSecond)
        {
            _lastSecond = sec;
            RefreshStats();
            ClockText.Text = DateTime.Now.ToString("HH:mm:ss", CultureInfo.InvariantCulture);
            DateText.Text = DateTime.Now.ToString("yyyy-MM-dd  ddd", CultureInfo.InvariantCulture).ToUpperInvariant();
            UptimeText.Text = $"{(int)(_uptime / 3600):00}:{(int)(_uptime / 60) % 60:00}:{(int)_uptime % 60:00}";
            LoadText.Text = _load.ToString("0.00", CultureInfo.InvariantCulture);
            long used = _memTotal - _memAvail;
            MemText.Text = $"{(used / 1024.0):0}M / {(_memTotal / 1024.0):0}M";
            MemBar.Value = _memTotal > 0 ? used / (double)_memTotal : 0;
            NetText.Text = _net;
        }
        UpdateWave(t);
        SignalInfo.Text = $"t={t:0.0}s  /  managed UI";
        if (t - _lastFpsT >= 1.0)
        {
            _fps = (_frames - _lastFpsFrames) / Math.Max(0.001, t - _lastFpsT);
            _lastFpsFrames = _frames;
            _lastFpsT = t;
        }
        FpsText.Text = $"{_fps:00.0} fps";
        FrameText.Text = $"#{_frames:000000}";
    }
}
