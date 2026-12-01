using System.Net.WebSockets;
using System.Text;
using System.Text.Json.Nodes;
using CineBridge.AddonSimulator;
using CineBridge.Core.Config;
using CineBridge.Core.Input;
using CineBridge.Core.Sources;
using Microsoft.Extensions.Logging.Abstractions;

namespace CineBridge.Core.Tests;

/// <summary>Companion in-process, Add-on-Simulator über echte Pipe, HA-Client über echten WebSocket.</summary>
public sealed class Fixture : IAsyncLifetime
{
    public const string Token = "test-token";
    public CompanionHost Host = null!;
    public SimulatedAddon Sim = null!;
    public CompanionConfig Config = null!;
    private readonly CancellationTokenSource _cts = new();
    public FakeKeys Keys = new();

    public sealed class FakeKeys : IKeySender
    {
        public KeyChord? Last;
        public string? Result;
        public string? Send(KeyChord chord) { Last = chord; return Result; }
    }

    public async Task InitializeAsync()
    {
        Config = new CompanionConfig
        {
            CompanionId = "11111111-2222-3333-4444-555555555555", Token = Token, Port = 0, Bind = "127.0.0.1",
            PipeName = "cinebridge-test-" + Guid.NewGuid().ToString("N"), MdnsEnabled = false,
        };
        Host = new CompanionHost(Config, NullLoggerFactory.Instance, null, Keys, () => false);
        await Host.StartAsync();
        Sim = new SimulatedAddon(Config.PipeName, Path.Combine(AppContext.BaseDirectory, "SampleData", "uniforms_runtime.txt"));
        _ = Sim.RunAsync(_cts.Token);
        await WaitFor(() => Host.Bridge.IsConnected && Host.Store.Get("reshade.available") is { } a && (bool)a);
    }

    public async Task DisposeAsync()
    {
        _cts.Cancel();
        await Host.DisposeAsync();
    }

    public static async Task WaitFor(Func<bool> cond, int ms = 8000)
    {
        var until = DateTime.UtcNow.AddMilliseconds(ms);
        while (!cond())
        {
            if (DateTime.UtcNow > until) throw new TimeoutException("Bedingung nicht erfüllt");
            await Task.Delay(20);
        }
    }
}

public sealed class WsClient : IAsyncDisposable
{
    private readonly ClientWebSocket _ws = new();
    public static async Task<WsClient> ConnectAsync(Fixture f)
    {
        var c = new WsClient();
        await c._ws.ConnectAsync(new Uri($"ws://127.0.0.1:{f.Host.Port}/ws"), CancellationToken.None);
        return c;
    }

    public Task SendAsync(object json) => SendRawAsync(json is JsonNode n ? n.ToJsonString() : json.ToString()!);
    public Task SendRawAsync(string text) =>
        _ws.SendAsync(Encoding.UTF8.GetBytes(text), WebSocketMessageType.Text, true, CancellationToken.None);

    public async Task<JsonObject?> ReceiveAsync(int ms = 5000)
    {
        using var cts = new CancellationTokenSource(ms);
        var buf = new byte[65536];
        using var ms2 = new MemoryStream();
        while (true)
        {
            var r = await _ws.ReceiveAsync(buf, cts.Token);
            if (r.MessageType == WebSocketMessageType.Close) return null;
            ms2.Write(buf, 0, r.Count);
            if (r.EndOfMessage) break;
        }
        return JsonNode.Parse(ms2.ToArray())!.AsObject();
    }

    private readonly List<JsonObject> _backlog = new();

    /// <summary>Wartet auf eine passende Nachricht; andere bleiben für spätere Aufrufe erhalten.</summary>
    public async Task<JsonObject> ReceiveUntilAsync(Func<JsonObject, bool> pred, int ms = 5000)
    {
        var until = DateTime.UtcNow.AddMilliseconds(ms);
        while (true)
        {
            var hit = _backlog.FirstOrDefault(pred);
            if (hit is not null) { _backlog.Remove(hit); return hit; }
            var left = (int)(until - DateTime.UtcNow).TotalMilliseconds;
            if (left <= 0) throw new TimeoutException("erwartete Nachricht nicht eingetroffen");
            _backlog.Add(await ReceiveAsync(left) ?? throw new InvalidOperationException("Verbindung geschlossen"));
        }
    }

    public async Task<JsonObject> LoginAsync(string token = Fixture.Token)
    {
        await SendAsync(new JsonObject { ["type"] = "auth", ["token"] = token, ["client"] = "test", ["protocol"] = 1 });
        return (await ReceiveAsync())!;
    }

    public async Task<JsonObject> CmdAsync(int req, string cmd, JsonObject? extra = null)
    {
        var m = extra is null ? new JsonObject() : (JsonObject)extra.DeepClone();
        m["type"] = "cmd"; m["req"] = req; m["cmd"] = cmd;
        await SendAsync(m);
        return await ReceiveUntilAsync(x => (string?)x["type"] == "result" && (int?)x["req"] == req);
    }

    public async ValueTask DisposeAsync()
    {
        try { await _ws.CloseAsync(WebSocketCloseStatus.NormalClosure, null, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(1)); } catch { }
        _ws.Dispose();
    }
}

/// <summary>Jeder Test bekommt einen frischen Companion samt Simulator (keine gemeinsamen Zustände).</summary>
public class EndToEndTests : IAsyncLifetime
{
    private readonly Fixture _f = new();
    public Task InitializeAsync() => _f.InitializeAsync();
    public Task DisposeAsync() => _f.DisposeAsync();

    private const string NoiseId = "nnDYKOREL_reworked_no_logo.fx::a6DF";

    private async Task<(WsClient, JsonObject state)> LoggedInAsync()
    {
        var c = await WsClient.ConnectAsync(_f);
        var ok = await c.LoginAsync();
        Assert.Equal("auth_ok", (string?)ok["type"]);
        var state = await c.ReceiveUntilAsync(m => (string?)m["type"] == "state");
        return (c, state);
    }

    [Fact]
    public async Task Wrong_token_is_rejected()
    {
        await using var c = await WsClient.ConnectAsync(_f);
        var r = await c.LoginAsync("falsch");
        Assert.Equal("auth_failed", (string?)r["type"]);
    }

    [Fact]
    public async Task Auth_ok_then_full_state_with_55_uniforms()
    {
        var (c, state) = await LoggedInAsync();
        await using var _ = c;
        var s = state["state"]!;
        Assert.True((bool)s["addon_connected"]!);
        Assert.Equal(55, s["reshade"]!["uniforms"]!.AsArray().Count);
        Assert.Equal("Format Wechsel", (string?)s["madvr"]!["profile_groups"]![0]!["active"]);
        Assert.False((bool)s["player"]!["running"]!);
    }

    [Fact]
    public async Task Auth_ok_contains_stable_id_and_protocol()
    {
        await using var c = await WsClient.ConnectAsync(_f);
        var ok = await c.LoginAsync();
        Assert.Equal(_f.Config.CompanionId, (string?)ok["companion_id"]);
        Assert.Equal(1, (int?)ok["protocol"]);
        Assert.False(string.IsNullOrEmpty((string?)ok["companion_version"]));
    }

    [Fact]
    public async Task Set_uniform_returns_readback_and_patches_all_clients()
    {
        var (a, _) = await LoggedInAsync();
        var (b, _) = await LoggedInAsync();
        await using var _a = a; await using var _b = b;

        var res = await a.CmdAsync(7, "reshade.set_uniform", new JsonObject { ["id"] = NoiseId, ["value"] = 4 });
        Assert.True((bool)res["ok"]!);
        Assert.Equal(4, (int?)res["value"]);

        foreach (var c in new[] { a, b })
        {
            var patch = await c.ReceiveUntilAsync(m => (string?)m["type"] == "patch");
            var op = patch["ops"]![0]!;
            Assert.Equal($"reshade.uniform:{NoiseId}", (string?)op["path"]);
            Assert.Equal(4, (int?)op["value"]);
        }
    }

    [Fact]
    public async Task Command_errors_are_reported()
    {
        var (c, _) = await LoggedInAsync();
        await using var _c = c;
        Assert.Equal("unknown_id", (string?)(await c.CmdAsync(1, "reshade.set_uniform", new JsonObject { ["id"] = "nix", ["value"] = 1 }))["error"]);
        Assert.Equal("invalid_value", (string?)(await c.CmdAsync(2, "reshade.set_uniform", new JsonObject { ["id"] = NoiseId, ["value"] = 99 }))["error"]);
        Assert.Equal("bad_request", (string?)(await c.CmdAsync(3, "reshade.set_uniform", new JsonObject { ["value"] = 1 }))["error"]);
        Assert.Equal("bad_request", (string?)(await c.CmdAsync(4, "reshade.set_technique", new JsonObject { ["id"] = "x", ["enabled"] = "ja" }))["error"]);
        Assert.Equal("unknown_cmd", (string?)(await c.CmdAsync(5, "reshade.explode"))["error"]);
        Assert.Equal("bad_request", (string?)(await c.CmdAsync(6, "send_key", new JsonObject { ["keys"] = "ctrl+" }))["error"]);
    }

    [Fact]
    public async Task Missing_req_gives_bad_request_with_null_req()
    {
        var (c, _) = await LoggedInAsync();
        await using var _c = c;
        await c.SendAsync(new JsonObject { ["type"] = "cmd", ["cmd"] = "reshade.save_preset" });
        var r = await c.ReceiveUntilAsync(m => (string?)m["type"] == "result");
        Assert.Equal("bad_request", (string?)r["error"]);
        Assert.Null(r["req"]);
    }

    [Fact]
    public async Task Madvr_profile_technique_effects_preset_zoom()
    {
        var (c, _) = await LoggedInAsync();
        await using var _c = c;

        Assert.True((bool)(await c.CmdAsync(10, "madvr.activate_profile",
            new JsonObject { ["group"] = @"processing\Profile Group 1", ["profile"] = "Zoom" }))["ok"]!);
        var patch = await c.ReceiveUntilAsync(m => (string?)m["type"] == "patch" && ((string?)m["ops"]![0]!["path"])!.StartsWith("madvr.profile:"));
        Assert.Equal("Zoom", (string?)patch["ops"]![0]!["value"]!["active"]);

        Assert.True((bool)(await c.CmdAsync(11, "reshade.set_technique", new JsonObject { ["id"] = SimulatedAddon.TechniqueId, ["enabled"] = false }))["ok"]!);
        Assert.True((bool)(await c.CmdAsync(12, "reshade.set_effects", new JsonObject { ["enabled"] = false }))["ok"]!);
        Assert.False((bool)_f.Host.Store.Get("reshade.effects_enabled")!);

        Assert.True((bool)(await c.CmdAsync(13, "madvr.set_zoom", new JsonObject { ["factor_x"] = 1.2, ["factor_y"] = 1.2 }))["ok"]!);
        Assert.Equal(1.2, (double)_f.Host.Store.Get("madvr.zoom")!["factor_x"]!);

        // Preset-Wechsel: neues Preset, danach vollständiger Snapshot mit geänderten Werten
        Assert.True((bool)(await c.CmdAsync(14, "reshade.set_preset", new JsonObject { ["preset"] = "NZ9 Rauschen" }))["ok"]!);
        await Fixture.WaitFor(() => (int)_f.Host.Store.Get("reshade")!["uniforms"]!.AsArray()
            .First(u => (string?)u!["name"] == "a6DF")!["value"]! == 3);
        Assert.Contains("NZ9 Rauschen", (string)_f.Host.Store.Get("reshade.preset")!);

        Assert.True((bool)(await c.CmdAsync(15, "madvr.osd_message", new JsonObject { ["text"] = "Hallo" }))["ok"]!);
        Assert.True((bool)(await c.CmdAsync(16, "reshade.save_preset"))["ok"]!);
    }

    [Fact]
    public async Task Local_change_in_reshade_ui_is_pushed()
    {
        var (c, _) = await LoggedInAsync();
        await using var _c = c;
        _f.Sim.ChangeUniformLocally("a608", 1);
        var patch = await c.ReceiveUntilAsync(m => (string?)m["type"] == "patch");
        Assert.Equal("reshade.uniform:nnDYKOREL_reworked_no_logo.fx::a608", (string?)patch["ops"]![0]!["path"]);
        _f.Sim.ChangeInfo(25.0);
        var info = await c.ReceiveUntilAsync(m => (string?)m["type"] == "patch" && (string?)m["ops"]![0]!["path"] == "madvr.info");
        Assert.Equal(25.0, (double)info["ops"]![0]!["value"]!["frame_rate"]!);
    }

    [Fact]
    public async Task Madvr_found_after_snapshot_brings_profile_groups()
    {
        // Wie beim echten Player-Start: der Zustand kennt noch keine Profilgruppen, dann meldet das Add-on madVR.
        _f.Host.Store.Apply(new CineBridge.Core.State.PatchOp("madvr", new JsonObject { ["available"] = false }));
        _f.Sim.SetMadvrAvailable(true);
        await Fixture.WaitFor(() => _f.Host.Store.Get("madvr")?["profile_groups"] is JsonArray { Count: 1 });
    }

    [Fact]
    public async Task Ping_pong_and_get_state()
    {
        var (c, _) = await LoggedInAsync();
        await using var _c = c;
        await c.SendAsync(new JsonObject { ["type"] = "ping" });
        Assert.Equal("pong", (string?)(await c.ReceiveUntilAsync(m => (string?)m["type"] == "pong"))["type"]);
        await c.SendAsync(new JsonObject { ["type"] = "cmd", ["req"] = 9, ["cmd"] = "get_state" });
        var st = await c.ReceiveUntilAsync(m => (string?)m["type"] == "state");
        Assert.NotNull(st["state"]!["madvr"]);
    }

    [Fact]
    public async Task Send_key_uses_key_sender()
    {
        var (c, _) = await LoggedInAsync();
        await using var _c = c;
        _f.Keys.Result = null;
        Assert.True((bool)(await c.CmdAsync(20, "send_key", new JsonObject { ["keys"] = "ctrl+j" }))["ok"]!);
        Assert.Equal('J', _f.Keys.Last!.VirtualKey);
        _f.Keys.Result = "not_focused";
        Assert.Equal("not_focused", (string?)(await c.CmdAsync(21, "send_key", new JsonObject { ["keys"] = "ctrl+j" }))["error"]);
    }

    [Fact]
    public async Task Addon_loss_marks_unavailable_and_commands_fail_then_recovers()
    {
        var (c, _) = await LoggedInAsync();
        await using var _c = c;
        var connects = _f.Sim.ConnectCount;
        _f.Sim.DropConnection();

        var gone = await c.ReceiveUntilAsync(m => (string?)m["type"] == "patch" &&
            m["ops"]!.AsArray().Any(o => (string?)o!["path"] == "addon_connected" && !(bool)o["value"]!));
        Assert.Contains(gone["ops"]!.AsArray(), o => (string?)o!["path"] == "reshade" && !(bool)o["value"]!["available"]!);
        var err = await c.CmdAsync(30, "reshade.save_preset");
        Assert.Equal("addon_not_connected", (string?)err["error"]);

        // Simulator verbindet nach 2 s neu; Snapshot stellt alles wieder her
        await Fixture.WaitFor(() => _f.Sim.ConnectCount > connects && _f.Host.Bridge.IsConnected &&
            (bool)_f.Host.Store.Get("reshade.available")!, 10000);
        Assert.True((bool)(await c.CmdAsync(31, "reshade.save_preset"))["ok"]!);
    }
}

public class PlayerPollerTests
{
    private sealed class Stub(Func<string> body) : HttpMessageHandler
    {
        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage r, CancellationToken ct) =>
            Task.FromResult(new HttpResponseMessage { Content = new StringContent(body()) });
    }

    private static string Html(string state, int posMs) =>
        $"<p id=\"filepath\">x.mkv</p><p id=\"statestring\">{state}</p><p id=\"position\">{posMs}</p><p id=\"duration\">100000</p>";

    [Fact]
    public async Task Publishes_state_changes_and_throttles_position()
    {
        var store = new CineBridge.Core.State.StateStore();
        var html = Html("Playing", 0);
        var running = true;
        var poller = new PlayerPoller(store, "x", 1, new HttpClient(new Stub(() => html)), NullLogger.Instance,
            () => running, positionInterval: TimeSpan.FromSeconds(30));

        await poller.PollOnceAsync(default);
        Assert.Equal("playing", (string?)store.Get("player.state"));
        Assert.Equal("x.mkv", (string?)store.Get("player.file"));

        var sink = new CountingSink();
        store.Subscribe(sink); // 1 = state
        html = Html("Playing", 1000);
        await poller.PollOnceAsync(default);
        Assert.Equal(1, sink.Count); // Position allein: gedrosselt

        html = Html("Paused", 1000);
        await poller.PollOnceAsync(default);
        Assert.Equal(2, sink.Count);

        running = false;
        await poller.PollOnceAsync(default);
        Assert.False((bool)store.Get("player.running")!);
    }

    private sealed class CountingSink : CineBridge.Core.State.IPatchSink
    {
        public int Count;
        public bool TryEnqueue(string message) { Count++; return true; }
    }
}
