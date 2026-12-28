using LVGLSharp;
using LVGLSharp.Forms;

namespace LvglSharpDemo;

internal static class Program
{
    [STAThread]
    private static void Main()
    {
        try
        {
            ApplicationConfiguration.Initialize();
            // Use our own framebuffer view instead of LVGLSharp.Runtime.Linux.FrameBufferView:
            // see FbDevView.cs for the 64 KiB LVGL heap / fbdev draw-buffer assert issue.
            Application.UseRuntime(_ => new FbDevView());
            Application.Run(new MainForm());
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine("lvglsharp-demo fatal: " + ex);
            Environment.ExitCode = 1;
            throw;
        }
    }
}
