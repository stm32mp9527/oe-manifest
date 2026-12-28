using Avalonia;
using Avalonia.LinuxFramebuffer;
using Avalonia.LinuxFramebuffer.Input.NullInput;
using Avalonia.Controls;
using Avalonia.Headless;
using Avalonia.Threading;
using Avalonia.Media;

namespace AvaloniaFbDemo;

internal static class Program
{
    [STAThread]
    public static int Main(string[] args)
    {
        if (args.Length >= 2 && args[0] == "--headless-shot")
        {
            BuildAvaloniaApp()
                .UseHeadless(new AvaloniaHeadlessPlatformOptions { UseHeadlessDrawing = false })
                .SetupWithoutStarting();
            var view = new MainView();
            var win = new Window { Width = 800, Height = 480, Content = view };
            win.Show();
            Dispatcher.UIThread.RunJobs();
            for (int i = 0; i < 3; i++)
            {
                view.TickOnce();
                Dispatcher.UIThread.RunJobs();
            }
            var frame = win.CaptureRenderedFrame();
            if (frame == null) { Console.Error.WriteLine("no frame"); return 1; }
            frame.Save(args[1]);
            Console.WriteLine("wrote " + args[1]);
            return 0;
        }
        string fb = "/dev/fb0";
        for (int i = 0; i + 1 < args.Length; i++)
            if (args[i] == "--fb") fb = args[i + 1];

        System.Diagnostics.Trace.Listeners.Add(new System.Diagnostics.TextWriterTraceListener(Console.Error) { TraceOutputOptions = System.Diagnostics.TraceOptions.None });
        System.Diagnostics.Trace.AutoFlush = true;
        try {
            return BuildAvaloniaApp().StartLinuxFbDev(
                args, fb, 1.0, new NullInputBackend());
        } catch (Exception ex) {
            Console.Error.WriteLine("AVALONIA_START_EX: " + ex);
            return 99;
        }
    }

    public static AppBuilder BuildAvaloniaApp() =>
        AppBuilder.Configure<App>()
            .UseSkia()
            .WithInterFont()
            .With(new FontManagerOptions
            {
                DefaultFamilyName = "fonts:Inter#Inter"
            })
            .LogToTrace();
}
