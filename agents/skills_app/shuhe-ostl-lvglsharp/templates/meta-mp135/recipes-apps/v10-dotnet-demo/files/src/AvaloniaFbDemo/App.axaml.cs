using Avalonia;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Markup.Xaml;

namespace AvaloniaFbDemo;

public partial class App : Application
{
    public override void Initialize() => AvaloniaXamlLoader.Load(this);

    public override void OnFrameworkInitializationCompleted()
    {
        Console.Error.WriteLine("AVALONIA_LIFETIME: " + ApplicationLifetime?.GetType().FullName);
        if (ApplicationLifetime is ISingleViewApplicationLifetime single)
            single.MainView = new MainView();
        else if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
            desktop.MainWindow = new MainWindow();
        base.OnFrameworkInitializationCompleted();
    }
}
