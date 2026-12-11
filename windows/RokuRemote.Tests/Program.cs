using System.Net;
using RokuRemote;

static void Assert(bool condition, string message) { if (!condition) throw new Exception(message); }
static async Task Reject<T>(Func<Task> action) where T : Exception
{
    try { await action(); } catch (T) { return; }
    throw new Exception($"Expected {typeof(T).Name}");
}
var handler = new FakeRoku();
using var client = new RokuClient(handler);
var ct = CancellationToken.None;
const string ip = "192.168.1.50";
var device = await client.Device(ip, ct);
Assert(device.Name == "Living & dining" && device.IsTv && device.FindRemote && !device.Locked, "Device parsing failed");
Assert((await client.Channels(ip, ct)).Single().Name == "Netflix", "Channels failed");
Assert(await client.Active(ip, ct) == "Netflix", "Active app failed");
await client.Key(ip, "Home", ct);
await client.Launch(ip, "12", ct);
await client.Type(ip, "a /%😀", ct);
var posts = handler.Requests.Where(r => r.StartsWith("POST")).ToArray();
Assert(posts.SequenceEqual(new[] { "POST /keypress/Home", "POST /launch/12", "POST /keypress/Lit_a", "POST /keypress/Lit_%20", "POST /keypress/Lit_%2F", "POST /keypress/Lit_%25", "POST /keypress/Lit_%F0%9F%98%80" }), "Commands or Unicode encoding/order failed: " + string.Join(", ", posts));
await Reject<ArgumentException>(() => client.Key(ip, "../launch/12", ct));
await Reject<ArgumentException>(() => client.Device("8.8.8.8", ct));
await Reject<InvalidDataException>(() => Task.FromResult(RokuClient.ParseDevice("<html/>", ip)));
await Reject<System.Xml.XmlException>(() => Task.FromResult(RokuClient.ParseDevice("<device-info>", ip)));
await Reject<System.Xml.XmlException>(() => Task.FromResult(RokuClient.ParseDevice("<!DOCTYPE x [<!ENTITY a SYSTEM 'file:///secret'>]><device-info>&a;</device-info>", ip)));
Assert(!RokuClient.IsPrivateAddress("172.32.0.1") && RokuClient.IsPrivateAddress("172.16.0.1") && !RokuClient.IsPrivateAddress("127.0.0.1"), "Address validation failed");
handler.Forbidden = true;
await Reject<InvalidOperationException>(() => client.Key(ip, "Home", ct));
handler.Forbidden = false;
using var cancel = new CancellationTokenSource();
cancel.Cancel();
var before = handler.Requests.Count;
await Reject<OperationCanceledException>(() => client.Type(ip, "do not send", cancel.Token));
Assert(handler.Requests.Count == before, "Cancelled text was sent");
handler.FailPost = handler.PostCount + 2;
before = handler.PostCount;
await Reject<HttpRequestException>(() => client.Type(ip, "abcd", ct));
Assert(handler.PostCount == before + 2, "Text continued after failure");
Console.WriteLine("PASS: device/channel parsing, protocol commands, Unicode order, address validation, malformed XML/DTD rejection, forbidden response, cancellation, and stop-on-failure.");

// Hold a real asynchronous request open so queued commands cannot pass unnoticed.
using (var delayed = new DelayedRoku())
using (var switchingClient = new RokuClient(delayed))
using (var oldSelection = new CancellationTokenSource())
{
    var oldText = switchingClient.Type(ip, "abc", oldSelection.Token);
    await delayed.Started.Task.WaitAsync(TimeSpan.FromSeconds(2));
    var queuedOldKey = switchingClient.Key(ip, "Home", oldSelection.Token);
    var newKey = switchingClient.Key("192.168.1.51", "Select", ct);
    Assert(delayed.Requests.Count == 1, "Command bypassed in-flight text");
    oldSelection.Cancel();
    await Reject<OperationCanceledException>(() => oldText.WaitAsync(TimeSpan.FromSeconds(2)));
    await Reject<OperationCanceledException>(() => queuedOldKey.WaitAsync(TimeSpan.FromSeconds(2)));
    await newKey.WaitAsync(TimeSpan.FromSeconds(2));
    Assert(delayed.Requests.ToArray().SequenceEqual(new[] { ip + "/keypress/Lit_a", "192.168.1.51/keypress/Select" }),
        "Device switch sent remaining text or a queued command to the old device");
}
using (var delayed = new DelayedRoku())
using (var serialClient = new RokuClient(delayed))
{
    var text = serialClient.Type(ip, "ab", ct);
    await delayed.Started.Task.WaitAsync(TimeSpan.FromSeconds(2));
    var key = serialClient.Key(ip, "Home", ct);
    Assert(delayed.Requests.Count == 1, "Key interleaved with held text request");
    delayed.Release.TrySetResult();
    await Task.WhenAll(text, key).WaitAsync(TimeSpan.FromSeconds(2));
    Assert(delayed.Requests.ToArray().SequenceEqual(new[] { ip + "/keypress/Lit_a", ip + "/keypress/Lit_b", ip + "/keypress/Home" }),
        "Key interleaved with text characters");
}
Console.WriteLine("PASS: in-flight cancellation, queued-command cancellation on device switch, and asynchronous command serialization.");

sealed class DelayedRoku : HttpMessageHandler
{
    public System.Collections.Concurrent.ConcurrentQueue<string> Requests { get; } = new();
    public TaskCompletionSource Started { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
    public TaskCompletionSource Release { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
    protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken ct)
    {
        Requests.Enqueue(request.RequestUri!.Host + request.RequestUri.AbsolutePath);
        if (Requests.Count == 1)
        {
            Started.TrySetResult();
            await Release.Task.WaitAsync(ct);
        }
        return new HttpResponseMessage(HttpStatusCode.OK) { Content = new StringContent("") };
    }
}

sealed class FakeRoku : HttpMessageHandler
{
    public List<string> Requests { get; } = [];
    public bool Forbidden { get; set; }
    public int PostCount { get; private set; }
    public int FailPost { get; set; } = -1;
    protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        AssertEndpoint(request);
        var path = request.RequestUri!.AbsolutePath;
        Requests.Add(request.Method + " " + path);
        if (request.Method == HttpMethod.Post) PostCount++;
        var status = Forbidden ? HttpStatusCode.Forbidden : PostCount == FailPost ? HttpStatusCode.InternalServerError : HttpStatusCode.OK;
        var content = path switch
        {
            "/query/device-info" => "<device-info><user-device-name>Living &amp; dining</user-device-name><model-name>Roku TV</model-name><is-tv>true</is-tv><supports-find-remote>true</supports-find-remote><ecp-setting-mode>default</ecp-setting-mode></device-info>",
            "/query/apps" => "<apps><app id='12'>Netflix</app></apps>",
            "/query/active-app" => "<active-app><app id='12'>Netflix</app></active-app>",
            _ => ""
        };
        return Task.FromResult(new HttpResponseMessage(status) { Content = new StringContent(content) });
    }
    private static void AssertEndpoint(HttpRequestMessage request)
    {
        if (request.RequestUri!.Port != 8060 || request.RequestUri.Scheme != "http") throw new Exception("Incorrect ECP endpoint");
    }
}
