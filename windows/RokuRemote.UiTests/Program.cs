using System.Windows;
using System.Windows.Controls;
using System.Windows.Interop;
using System.Windows.Threading;
using RokuRemote;

internal static class Program
{
    [STAThread]
    private static int Main()
    {
        var app = new App();
        app.InitializeComponent();
        app.ShutdownMode = ShutdownMode.OnExplicitShutdown;
        var result = 1;
        var window = new MainWindow(autoConnect: false) { ShowActivated = false, ShowInTaskbar = false };
        app.MainWindow = window;
        var timeout = new DispatcherTimer { Interval = TimeSpan.FromSeconds(15) };
        timeout.Tick += (_, _) => { Console.Error.WriteLine("FAIL: window did not become ready within 15 seconds."); window.Close(); app.Shutdown(1); };
        window.ContentRendered += (_, _) =>
        {
            try
            {
                Assert(new WindowInteropHelper(window).Handle != IntPtr.Zero, "No native window handle");
                Assert(window.IsLoaded && window.ActualWidth >= window.MinWidth, "Window failed to lay out");
                T Control<T>(string name) where T : FrameworkElement => window.FindName(name) as T ?? throw new Exception($"Missing {name}");
                Assert(Control<ComboBox>("Devices").IsEnabled, "Device picker disabled");
                Assert(Control<Button>("ScanButton").IsEnabled, "Discovery button disabled");
                Assert(!Control<StackPanel>("Remote").IsEnabled, "Remote enabled without a Roku");
                Assert(!Control<Button>("SendButton").IsVisible, "Collapsed text entry unexpectedly visible");
                Assert(Control<TextBlock>("NowPlaying").Text.Length > 0, "Missing now-playing placeholder");
                var address = Control<TextBox>("Address");
                address.Text = "not-an-ip";
                Control<Button>("ConnectButton").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                Assert(Control<TextBlock>("Error").Text.Contains("local IPv4"), "Invalid address did not show a useful error");
                Assert(Control<Button>("ConnectButton").IsEnabled, "Connect button did not recover after invalid input");
                Assert(!Control<StackPanel>("Remote").IsEnabled, "Invalid address enabled the remote");
                window.Width = window.MinWidth;
                window.Height = window.MinHeight;
                window.UpdateLayout();
                Assert(address.ActualWidth > 0, "Address input collapsed at minimum window size");
                result = 0;
                Console.WriteLine("PASS: native window, XAML controls, initial state, invalid-IP interaction, and minimum-size layout.");
            }
            catch (Exception e) { Console.Error.WriteLine("FAIL: " + e); }
            finally { timeout.Stop(); window.Close(); app.Shutdown(result); }
        };
        timeout.Start();
        window.Show();
        app.Run();
        Assert(!window.IsVisible, "Smoke test window was not closed");
        return result;
    }

    private static void Assert(bool condition, string message)
    {
        if (!condition) throw new Exception(message);
    }
}
