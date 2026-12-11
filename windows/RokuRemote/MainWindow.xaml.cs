using System.Collections.ObjectModel;
using System.IO;
using System.Net.Http;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;

namespace RokuRemote;

public partial class MainWindow : Window
{
    private readonly RokuClient client = new();
    private readonly ObservableCollection<RokuDevice> devices = [];
    private readonly CancellationTokenSource lifetime = new();
    private CancellationTokenSource selection = new();
    private readonly DispatcherTimer poll = new() { Interval = TimeSpan.FromSeconds(4) };
    private readonly string settings = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "RokuRemote", "last-device.txt");
    private RokuDevice? current;
    private bool refreshing;
    private bool channelsLoaded;

    public MainWindow() : this(true) { }

    // UI smoke tests use the real window without automatic LAN discovery or saved settings.
    public MainWindow(bool autoConnect)
    {
        InitializeComponent();
        Devices.ItemsSource = devices;
        Loaded += async (_, _) =>
        {
            if (!autoConnect) return;
            try { if (File.Exists(settings)) Address.Text = (await File.ReadAllTextAsync(settings)).Trim(); }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
            if (RokuClient.IsPrivateAddress(Address.Text)) await Connect();
            if (current is null) await Scan();
            poll.Start();
        };
        poll.Tick += async (_, _) => await Refresh();
        Closed += (_, _) => { poll.Stop(); lifetime.Cancel(); selection.Cancel(); client.Dispose(); };
    }
    private void AddDevice(RokuDevice device)
    {
        if (devices.All(d => d.Address != device.Address)) devices.Add(device);
    }
    private async Task Run(Func<Task> action, CancellationToken ct)
    {
        Error.Text = "";
        try { await action(); }
        catch (OperationCanceledException) { if (!ct.IsCancellationRequested) Error.Text = "Roku did not respond. Check that it is on and connected to this network."; }
        catch (Exception e) when (e is HttpRequestException or InvalidOperationException or ArgumentException or System.Xml.XmlException or InvalidDataException)
        { if (!ct.IsCancellationRequested) Error.Text = e is HttpRequestException ? "Could not reach the Roku. Check its IP address and network connection. " + e.Message : e.Message; }
    }
    private async Task Scan()
    {
        if (!ScanButton.IsEnabled) return;
        ScanButton.IsEnabled = false;
        ScanButton.Content = "Searching…";
        Status.Text = "Looking for Rokus on your local network…";
        await Run(() => client.Discover(d => Dispatcher.Invoke(() => AddDevice(d)), lifetime.Token), lifetime.Token);
        if (current is null && devices.Count > 0) Devices.SelectedIndex = 0;
        Status.Text = current is null ? "No Roku found. Enter its IP from Settings → Network → About." : current.Label;
        ScanButton.Content = "Find Rokus";
        ScanButton.IsEnabled = true;
    }
    private async Task Connect()
    {
        if (!ConnectButton.IsEnabled) return;
        ConnectButton.IsEnabled = false;
        await Run(async () =>
        {
            var device = await client.Device(Address.Text.Trim(), lifetime.Token);
            AddDevice(device);
            Devices.SelectedItem = devices.First(d => d.Address == device.Address);
        }, lifetime.Token);
        ConnectButton.IsEnabled = true;
    }
    private async void OnDeviceSelected(object sender, SelectionChangedEventArgs e)
    {
        selection.Cancel();
        selection.Dispose();
        selection = CancellationTokenSource.CreateLinkedTokenSource(lifetime.Token);
        current = Devices.SelectedItem as RokuDevice;
        channelsLoaded = false;
        Channels.ItemsSource = null;
        NowPlaying.Text = "—";
        Error.Text = "";
        if (current is null) { Remote.IsEnabled = false; return; }
        Address.Text = current.Address;
        SetDeviceState(current);
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(settings)!);
            File.WriteAllText(settings, current.Address);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { Error.Text = "Connected, but Windows could not save this device for next time."; }
        await Refresh();
    }
    private void SetDeviceState(RokuDevice device)
    {
        Status.Text = device.Locked ? "Network control is locked. Change Network access to Default in your Roku settings." : device.Label + " · " + device.Model;
        Remote.IsEnabled = !device.Locked;
        PowerButton.IsEnabled = device.IsTv;
        VolumeControls.IsEnabled = device.IsTv;
        FindRemoteButton.IsEnabled = device.FindRemote;
    }
    private async Task Refresh()
    {
        if (current is null || refreshing) return;
        var device = current;
        var ct = selection.Token;
        refreshing = true;
        try
        {
            var updated = await client.Device(device.Address, ct);
            if (ct.IsCancellationRequested) return;
            current = updated;
            SetDeviceState(updated);
            if (updated.Locked) { channelsLoaded = false; Channels.ItemsSource = null; NowPlaying.Text = "Network control locked"; return; }
            var active = await client.Active(device.Address, ct);
            if (ct.IsCancellationRequested) return;
            NowPlaying.Text = active;
            if (!channelsLoaded)
            {
                var channels = await client.Channels(device.Address, ct);
                if (ct.IsCancellationRequested) return;
                Channels.ItemsSource = channels;
                channelsLoaded = true;
            }
        }
        catch (Exception e) when (e is HttpRequestException or OperationCanceledException or InvalidOperationException or System.Xml.XmlException or InvalidDataException)
        {
            if (!ct.IsCancellationRequested)
            {
                Status.Text = "Roku unavailable or network control refused. Check the TV and network settings.";
                NowPlaying.Text = "Unavailable";
                Channels.ItemsSource = null;
                channelsLoaded = false;
            }
        }
        finally { refreshing = false; }
    }
    private async Task SendKey(string key)
    {
        if (current is null || !Remote.IsEnabled) return;
        if ((key.StartsWith("Volume") || key == "Power") && !current.IsTv) return;
        if (key == "FindRemote" && !current.FindRemote) return;
        var ct = selection.Token;
        var address = current.Address;
        await Run(() => client.Key(address, key, ct), ct);
    }
    private async void OnRemote(object sender, RoutedEventArgs e) => await SendKey((string)((Button)sender).Tag);
    private async void OnScan(object sender, RoutedEventArgs e) => await Scan();
    private async void OnConnect(object sender, RoutedEventArgs e) => await Connect();
    private async void OnAddressKey(object sender, KeyEventArgs e) { if (e.Key == Key.Enter) { e.Handled = true; await Connect(); } }
    private async void OnRefreshChannels(object sender, RoutedEventArgs e) { channelsLoaded = false; await Refresh(); }
    private async void OnLaunch(object sender, RoutedEventArgs e)
    {
        if (current is null) return;
        var ct = selection.Token;
        var address = current.Address;
        var id = (string)((Button)sender).Tag;
        await Run(() => client.Launch(address, id, ct), ct);
    }
    private async void OnSend(object sender, RoutedEventArgs e)
    {
        if (current is null || string.IsNullOrEmpty(TypedText.Text)) return;
        var ct = selection.Token;
        var address = current.Address;
        var text = TypedText.Text;
        SendButton.IsEnabled = false;
        SendButton.Content = "Sending…";
        await Run(async () =>
        {
            await client.Type(address, text, ct);
            if (!ct.IsCancellationRequested && TypedText.Text == text) TypedText.Clear();
        }, ct);
        SendButton.IsEnabled = true;
        SendButton.Content = "Send text";
    }
    private async void OnKeyDown(object sender, KeyEventArgs e)
    {
        if (Keyboard.Modifiers.HasFlag(ModifierKeys.Control) || Keyboard.Modifiers.HasFlag(ModifierKeys.Alt) || Keyboard.Modifiers.HasFlag(ModifierKeys.Windows)) return;
        if (Keyboard.FocusedElement is TextBox)
        {
            if (e.Key == Key.Escape) { Keyboard.ClearFocus(); Focus(); e.Handled = true; }
            return;
        }
        // Keep keyboard navigation usable in lists and buttons.
        if (Keyboard.FocusedElement is ComboBox || (Keyboard.FocusedElement is Button && e.Key is Key.Enter or Key.Space)) return;
        string? command = e.Key switch
        {
            Key.Up => "Up", Key.Down => "Down", Key.Left => "Left", Key.Right => "Right",
            Key.Enter => "Select", Key.Escape or Key.Back => "Back", Key.H => "Home", Key.Space => "Play",
            Key.OemComma => "Rev", Key.OemPeriod => "Fwd", Key.I => "InstantReplay", Key.M => "VolumeMute",
            Key.OemMinus or Key.Subtract => "VolumeDown", Key.OemPlus or Key.Add => "VolumeUp",
            Key.Multiply => "Info", Key.D8 when Keyboard.Modifiers.HasFlag(ModifierKeys.Shift) => "Info",
            Key.OemQuestion => "Search", Key.F => "FindRemote", _ => null
        };
        if (command is not null) { e.Handled = true; await SendKey(command); }
        else if (e.Key == Key.R) { e.Handled = true; await Scan(); }
        else if (e.Key == Key.T && Remote.IsEnabled)
        {
            e.Handled = true;
            var parent = System.Windows.Media.VisualTreeHelper.GetParent(TypedText);
            while (parent is not null && parent is not Expander) parent = System.Windows.Media.VisualTreeHelper.GetParent(parent);
            if (parent is Expander expander) expander.IsExpanded = true;
            TypedText.Focus();
        }
    }
}
