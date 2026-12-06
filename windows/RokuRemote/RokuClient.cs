using System.IO;
using System.Net;
using System.Net.Http;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Text;
using System.Xml;
using System.Xml.Linq;

namespace RokuRemote;

public sealed record RokuDevice(string Address, string Name, string Model, string Mode, bool FindRemote, bool IsTv)
{
    public string Label => $"{Name} · {Address}";
    public bool Locked => Mode is "limited" or "disabled";
}
public sealed record RokuChannel(string Id, string Name);

// The Windows counterpart of src/backend.cpp. All traffic stays on Roku's ECP port.
public sealed class RokuClient : IDisposable
{
    private readonly HttpClient http;
    private readonly SemaphoreSlim commands = new(1, 1);
    private static readonly HashSet<string> Keys = new(StringComparer.Ordinal)
    {
        "Home", "Rev", "Fwd", "Play", "Select", "Left", "Right", "Down", "Up", "Back",
        "InstantReplay", "Info", "Backspace", "Search", "Enter", "VolumeDown", "VolumeUp",
        "VolumeMute", "Power", "FindRemote"
    };
    public RokuClient(HttpMessageHandler? handler = null)
    {
        http = new HttpClient(handler ?? new SocketsHttpHandler { UseProxy = false, AllowAutoRedirect = false });
        http.Timeout = TimeSpan.FromSeconds(4);
    }
    public static bool IsPrivateAddress(string text)
    {
        if (!IPAddress.TryParse(text, out var ip) || ip.AddressFamily != AddressFamily.InterNetwork) return false;
        var b = ip.GetAddressBytes();
        return b[0] == 10 || (b[0] == 172 && b[1] >= 16 && b[1] <= 31) || (b[0] == 192 && b[1] == 168);
    }
    private static Uri Endpoint(string address, string path)
    {
        if (!IsPrivateAddress(address)) throw new ArgumentException("Enter a local IPv4 address, such as 192.168.1.20.");
        return new Uri($"http://{IPAddress.Parse(address)}:8060/{path}");
    }
    public static XElement ParseXml(string xml, string root)
    {
        using var reader = XmlReader.Create(new System.IO.StringReader(xml), new XmlReaderSettings
        { DtdProcessing = DtdProcessing.Prohibit, XmlResolver = null, MaxCharactersInDocument = 1_000_000 });
        var element = XElement.Load(reader);
        if (element.Name != root) throw new InvalidDataException("This address did not return a Roku response.");
        return element;
    }
    public static RokuDevice ParseDevice(string xml, string address)
    {
        var root = ParseXml(xml, "device-info");
        string Field(string name) => ((string?)root.Element(name) ?? "").Trim();
        var name = new[] { Field("user-device-name"), Field("friendly-device-name"), Field("model-name"), address }.First(s => s.Length > 0);
        return new(address, name, Field("model-name"), Field("ecp-setting-mode"), Field("supports-find-remote") == "true", Field("is-tv") == "true");
    }
    private static void Check(HttpResponseMessage response)
    {
        if (response.StatusCode == HttpStatusCode.Forbidden)
            throw new InvalidOperationException("On your Roku: Settings → System → Advanced system settings → Control by mobile apps → Network access → Default.");
        response.EnsureSuccessStatusCode();
    }
    private async Task<string> Get(string address, string path, CancellationToken ct)
    {
        using var response = await http.GetAsync(Endpoint(address, path), ct);
        Check(response);
        return await response.Content.ReadAsStringAsync(ct);
    }
    public async Task<RokuDevice> Device(string address, CancellationToken ct) => ParseDevice(await Get(address, "query/device-info", ct), address);
    public async Task<List<RokuChannel>> Channels(string address, CancellationToken ct) =>
        ParseXml(await Get(address, "query/apps", ct), "apps").Elements("app")
            .Where(e => !string.IsNullOrEmpty((string?)e.Attribute("id")))
            .Select(e => new RokuChannel((string)e.Attribute("id")!, e.Value.Trim())).ToList();
    public async Task<string> Active(string address, CancellationToken ct) =>
        ParseXml(await Get(address, "query/active-app", ct), "active-app").Element("app")?.Value.Trim() ?? "Roku home";
    private async Task Post(string address, string path, CancellationToken ct)
    {
        using var body = new StringContent("", Encoding.UTF8, "text/plain");
        using var response = await http.PostAsync(Endpoint(address, path), body, ct);
        Check(response);
    }
    private async Task Serialized(Func<Task> action, CancellationToken ct)
    {
        await commands.WaitAsync(ct);
        try { await action(); } finally { commands.Release(); }
    }
    public Task Key(string address, string key, CancellationToken ct)
    {
        if (!Keys.Contains(key)) throw new ArgumentException("Unknown Roku key.");
        return Serialized(() => Post(address, "keypress/" + key, ct), ct);
    }
    public Task Launch(string address, string id, CancellationToken ct) =>
        Serialized(() => Post(address, "launch/" + Uri.EscapeDataString(id), ct), ct);
    public Task Type(string address, string text, CancellationToken ct) => Serialized(async () =>
    {
        foreach (var rune in text.EnumerateRunes())
            await Post(address, "keypress/Lit_" + Uri.EscapeDataString(rune.ToString()), ct);
    }, ct);

    public static IEnumerable<string> ScanTargets()
    {
        var targets = new HashSet<string>();
        foreach (var adapter in NetworkInterface.GetAllNetworkInterfaces())
        {
            if (adapter.OperationalStatus != OperationalStatus.Up ||
                adapter.NetworkInterfaceType is not (NetworkInterfaceType.Ethernet or NetworkInterfaceType.Wireless80211)) continue;
            var description = (adapter.Name + " " + adapter.Description).ToLowerInvariant();
            if (new[] { "virtual", "vpn", "tailscale", "wireguard", "hyper-v", "tap-", "tunnel" }.Any(description.Contains)) continue;
            foreach (var entry in adapter.GetIPProperties().UnicastAddresses)
            {
                if (!IsPrivateAddress(entry.Address.ToString())) continue;
                var ip = entry.Address.GetAddressBytes();
                var mask = entry.IPv4Mask.GetAddressBytes();
                // Bound automatic discovery to the local /24, respecting narrower subnet masks.
                for (var last = 1; last < 255; last++)
                {
                    if (last == ip[3] || (last & mask[3]) != (ip[3] & mask[3])) continue;
                    if ((last & ~mask[3]) == 0 || (last & ~mask[3]) == (255 & ~mask[3])) continue;
                    targets.Add($"{ip[0]}.{ip[1]}.{ip[2]}.{last}");
                }
            }
        }
        return targets;
    }
    public async Task Discover(Action<RokuDevice> found, CancellationToken ct)
    {
        await Parallel.ForEachAsync(ScanTargets(), new ParallelOptions { MaxDegreeOfParallelism = 48, CancellationToken = ct }, async (address, token) =>
        {
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
            timeout.CancelAfter(TimeSpan.FromMilliseconds(1600));
            try { found(await Device(address, timeout.Token)); }
            catch (Exception e) when (e is HttpRequestException or OperationCanceledException or XmlException or InvalidDataException or InvalidOperationException) { }
        });
    }
    public void Dispose() => http.Dispose();
}
