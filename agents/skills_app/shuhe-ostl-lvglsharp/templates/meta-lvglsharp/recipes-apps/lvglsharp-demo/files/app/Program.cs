using LVGLSharp;
using LVGLSharp.Forms;
using LVGLSharp.Runtime.Linux;

namespace LvglSharpDemo;

internal static class Program
{
    [STAThread]
    private static void Main()
    {
        try
        {
            ApplicationConfiguration.Initialize();
            // The recipe installs a liblvgl.so rebuilt with LV_MEM_SIZE=512 KiB
            // (see files/lvgl-native/README.md), so the stock FrameBufferView works.
            Application.UseRuntime(_ => new FrameBufferView());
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
