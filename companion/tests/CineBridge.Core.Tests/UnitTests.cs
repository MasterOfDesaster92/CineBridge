using System.Net;
using System.Text.Json.Nodes;
using CineBridge.Core;
using CineBridge.Core.Config;
using CineBridge.Core.Input;
using CineBridge.Core.Net;
using CineBridge.Core.Sources;
using CineBridge.Core.State;
using Microsoft.Extensions.Logging.Abstractions;

namespace CineBridge.Core.Tests;

public class StateStoreTests
{
    private sealed class Sink : IPatchSink
    {
        public List<string> Messages { get; } = new();
        public bool TryEnqueue(string message) { Messages.Add(message); return true; }
    }

    private static JsonObject Reshade() => JsonNode.Parse("""
    { "available": true, "preset": "a.ini", "effects_enabled": true,
      "techniques": [ { "id": "fx::t", "enabled": true } ],
      "uniforms": [ { "id": "fx::u1", "value": 1, "category": "A" }, { "id": "fx::u2", "value": 2, "category": "B" } ] }
    """)!.AsObject();

    private static JsonObject Madvr() => JsonNode.Parse("""
    { "available": true, "profile_groups": [ { "path": "processing\\Profile Group 1", "profiles": ["Format Wechsel","Zoom"], "active": "Format Wechsel", "autoselect": false } ] }
    """)!.AsObject();

    private static StateStore Loaded()
    {
        var s = new StateStore();
        s.Apply(new PatchOp("reshade", Reshade()), new PatchOp("madvr", Madvr()));
        return s;
    }

    [Fact]
    public void Subscriber_gets_state_first_then_only_real_changes()
    {
        var store = Loaded();
        var sink = new Sink();
        Assert.True(store.Subscribe(sink));
        Assert.Equal("state", (string?)JsonNode.Parse(sink.Messages[0])!["type"]);

        store.Apply(new PatchOp("reshade.uniform:fx::u1", 5));
        store.Apply(new PatchOp("reshade.uniform:fx::u1", 5)); // keine Änderung → kein Patch
        Assert.Equal(2, sink.Messages.Count);
        var op = JsonNode.Parse(sink.Messages[1])!["ops"]![0]!;
        Assert.Equal("reshade.uniform:fx::u1", (string?)op["path"]);
        Assert.Equal(5, (int?)op["value"]);
        Assert.Equal(5, (int?)store.Get("reshade")!["uniforms"]![0]!["value"]);
    }

    [Fact]
    public void Technique_effects_preset_and_profile_paths()
    {
        var store = Loaded();
        Assert.Single(store.Apply(new PatchOp("reshade.technique:fx::t", false)));
        Assert.Single(store.Apply(new PatchOp("reshade.effects_enabled", false)));
        Assert.Single(store.Apply(new PatchOp("reshade.preset", "b.ini")));
        var changed = store.Apply(new PatchOp("madvr.profile:processing\\Profile Group 1",
            new JsonObject { ["active"] = "Zoom", ["autoselect"] = false }));
        Assert.Single(changed);
        Assert.Equal("Zoom", (string?)store.Get("madvr")!["profile_groups"]![0]!["active"]);
        // Gruppenauflösung über letzten Pfadteil
        Assert.Single(store.Apply(new PatchOp("madvr.profile:Profile Group 1",
            new JsonObject { ["active"] = "Format Wechsel", ["autoselect"] = true })));
    }

    [Theory]
    [InlineData("reshade.uniform:unknown")]
    [InlineData("reshade.technique:unknown")]
    [InlineData("madvr.profile:nope")]
    [InlineData("bogus")]
    [InlineData("reshade.bogus")]
    public void Unknown_paths_are_ignored(string path)
    {
        var store = Loaded();
        Assert.Empty(store.Apply(new PatchOp(path, new JsonObject { ["active"] = "x" })));
    }

    [Fact]
    public void Disconnect_resets_reshade_and_madvr()
    {
        var store = Loaded();
        store.Apply(new PatchOp("addon_connected", true));
        store.Apply(new PatchOp("reshade", new JsonObject { ["available"] = false }));
        Assert.False((bool)store.Get("reshade.available")!);
    }

    [Fact]
    public void Slow_sink_is_removed()
    {
        var store = Loaded();
        var bad = new FailingSink();
        Assert.True(store.Subscribe(bad));
        store.Apply(new PatchOp("reshade.effects_enabled", false));
        Assert.Equal(0, store.SubscriberCount);
    }

    private sealed class FailingSink : IPatchSink
    {
        private int _n;
        public bool TryEnqueue(string message) => _n++ == 0;
    }

    [Fact]
    public void Filters_apply_to_snapshot()
    {
        var cfg = new CompanionConfig { CategoryFilter = { "a" }, MadvrProfileGroup = "Profile Group 1" };
        var r = SnapshotFilter.FilterReshade(Reshade(), cfg);
        Assert.Single((JsonArray)r["uniforms"]!);
        cfg.MadvrProfileGroup = "Other";
        Assert.Empty((JsonArray)SnapshotFilter.FilterMadvr(Madvr(), cfg)["profile_groups"]!);
    }

    [Fact]
    public void Effect_filter_keeps_only_listed_effects()
    {
        var snapshot = JsonNode.Parse("""
            {"uniforms":[{"id":"a.fx::x","effect":"a.fx"},{"id":"b.fx::x","effect":"b.fx"}],
             "techniques":[{"id":"a.fx::t","effect":"a.fx"},{"id":"b.fx::t","effect":"b.fx"}]}
            """)!.AsObject();
        var r = SnapshotFilter.FilterReshade(snapshot, new CompanionConfig { EffectFilter = { "A.FX" } });
        Assert.Equal("a.fx::x", (string?)((JsonArray)r["uniforms"]!).Single()!["id"]);
        Assert.Equal("a.fx::t", (string?)((JsonArray)r["techniques"]!).Single()!["id"]);
        Assert.Equal(2, ((JsonArray)SnapshotFilter.FilterReshade(snapshot, new CompanionConfig())["uniforms"]!).Count);
    }

    [Fact]
    public void Translator_maps_all_topics()
    {
        JsonObject E(string json) => JsonNode.Parse(json)!.AsObject();
        Assert.Equal("reshade.uniform:i", PipeEventTranslator.ToOps(E("""{"topic":"reshade.uniform","id":"i","value":3}""")).Single().Path);
        Assert.Equal("reshade.technique:i", PipeEventTranslator.ToOps(E("""{"topic":"reshade.technique","id":"i","enabled":true}""")).Single().Path);
        Assert.Equal("reshade.preset", PipeEventTranslator.ToOps(E("""{"topic":"reshade.preset","preset":"p"}""")).Single().Path);
        Assert.Equal("reshade.effects_enabled", PipeEventTranslator.ToOps(E("""{"topic":"reshade.effects","enabled":false}""")).Single().Path);
        Assert.Equal("madvr.available", PipeEventTranslator.ToOps(E("""{"topic":"madvr.available","available":false}""")).Single().Path);
        Assert.Equal("madvr.profile:g", PipeEventTranslator.ToOps(E("""{"topic":"madvr.profile","group":"g","active":"a","autoselect":false}""")).Single().Path);
        Assert.Equal("madvr.info", PipeEventTranslator.ToOps(E("""{"topic":"madvr.info","info":{}}""")).Single().Path);
        Assert.Empty(PipeEventTranslator.ToOps(E("""{"topic":"x"}""")));
        Assert.Empty(PipeEventTranslator.ToOps(E("""{"topic":"reshade.uniform"}""")));
    }
}

public class MiscTests
{
    [Theory]
    [InlineData("ctrl+j", true, false, false, 'J')]
    [InlineData("Strg+Alt+F5", true, true, false, 0x74)]
    [InlineData("shift+enter", false, false, true, 0x0D)]
    [InlineData("9", false, false, false, '9')]
    public void KeyChord_parses(string text, bool ctrl, bool alt, bool shift, int vk)
    {
        Assert.True(KeyChord.TryParse(text, out var c));
        Assert.Equal((ctrl, alt, shift, vk), (c!.Ctrl, c.Alt, c.Shift, c.VirtualKey));
    }

    [Theory]
    [InlineData("")]
    [InlineData("ctrl+")]
    [InlineData("a+b")]
    [InlineData("ctrl+bogus")]
    [InlineData("f99")]
    public void KeyChord_rejects(string text) => Assert.False(KeyChord.TryParse(text, out _));

    [Fact]
    public void MpcHc_variables_are_parsed()
    {
        var html = """
        <html><body><p id="file">film.mkv</p><p id="filepath">D:\Filme\film &amp; mehr.mkv</p>
        <p id="state">2</p><p id="statestring">Playing</p><p id="position">90500</p><p id="duration">7200000</p></body></html>
        """;
        var p = MpcHcVariables.Parse(html);
        Assert.Equal(new PlayerInfo(true, "playing", @"D:\Filme\film & mehr.mkv", 90.5, 7200), p);
        Assert.Equal("stopped", MpcHcVariables.Parse("""<p id="state">-1</p><p id="statestring">N/A</p>""").State);
        Assert.Equal("playing", MpcHcVariables.Parse("""<p id="state">2</p><p id="statestring">Wiedergabe</p>""").State);
        Assert.Equal("paused", MpcHcVariables.Parse("""<p id="state">1</p><p id="statestring">Pause</p>""").State);
    }

    [Fact]
    public void Config_is_created_once_and_stable()
    {
        var path = Path.Combine(Path.GetTempPath(), "cb-" + Guid.NewGuid().ToString("N"), "config.json");
        var a = ConfigStore.LoadOrCreate(path);
        var b = ConfigStore.LoadOrCreate(path);
        Assert.False(string.IsNullOrEmpty(a.Token));
        Assert.Equal(a.Token, b.Token);
        Assert.Equal(a.CompanionId, b.CompanionId);
        Assert.True(Guid.TryParse(a.CompanionId, out _));
        Assert.Contains("\"companion_id\"", File.ReadAllText(path));
        Assert.Equal(8765, b.Port);
    }

    [Fact]
    public void Mdns_advertises_only_default_gateway_interface()
    {
        var eth = IPAddress.Parse("192.168.178.85");
        var xilica = IPAddress.Parse("192.168.1.100");
        var result = MdnsAdvertiser.SelectAdvertised(new[] { (xilica, false), (eth, true) }, null);
        Assert.Equal(new[] { eth }, result);
    }

    [Fact]
    public void Mdns_falls_back_to_all_addresses_without_gateway()
    {
        var a = IPAddress.Parse("192.168.1.10");
        var b = IPAddress.Parse("10.0.0.5");
        Assert.Equal(new[] { a, b }, MdnsAdvertiser.SelectAdvertised(new[] { (a, false), (b, false) }, null));
    }

    [Fact]
    public void Mdns_configured_addresses_win_and_invalid_ones_are_ignored()
    {
        var eth = IPAddress.Parse("192.168.178.85");
        var result = MdnsAdvertiser.SelectAdvertised(new[] { (eth, true) }, new[] { " 192.168.1.100 ", "kaputt", "::1" });
        Assert.Equal(new[] { IPAddress.Parse("192.168.1.100") }, result);
        // nur ungültige Einträge: automatische Auswahl
        Assert.Equal(new[] { eth }, MdnsAdvertiser.SelectAdvertised(new[] { (eth, true) }, new[] { "kaputt" }));
    }

    [Fact]
    public void Mdns_response_roundtrip_and_matching()
    {
        var svc = new MdnsServiceInfo("CineBridge-HTPC", "_cinebridge._tcp.local.", "HTPC", 8765,
            new[] { IPAddress.Parse("192.168.1.20") }, new[] { "id=abc", "protocol=1" });
        var response = MdnsPacket.BuildResponse(svc, 120);
        Assert.Equal(0x84, response[2]);
        Assert.Equal(5, response[7]); // Meta-PTR, PTR, SRV, TXT, A
        Assert.Empty(MdnsPacket.ParseQuestions(response, response.Length)); // Antworten enthalten keine Fragen

        byte[] Query(string name, ushort type)
        {
            var ms = new MemoryStream();
            ms.Write(new byte[] { 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0 });
            ms.Write(MdnsPacket.Name(name));
            ms.Write(new byte[] { (byte)(type >> 8), (byte)type, 0, 1 });
            return ms.ToArray();
        }
        var q = Query("_cinebridge._tcp.local.", MdnsPacket.TypePtr);
        var qs = MdnsPacket.ParseQuestions(q, q.Length);
        Assert.Equal(new MdnsQuestion("_cinebridge._tcp.local.", MdnsPacket.TypePtr), qs.Single());
        Assert.True(MdnsPacket.Matches(svc, qs.Single()));
        Assert.False(MdnsPacket.Matches(svc, new MdnsQuestion("_other._tcp.local.", MdnsPacket.TypePtr)));
        Assert.Empty(MdnsPacket.ParseQuestions(new byte[] { 1, 2, 3 }, 3));
    }
}
