using System.IO.Pipes;
using System.Text;
using System.Text.Json.Nodes;

namespace CineBridge.AddonSimulator;

/// <summary>
/// Bildet die Pipe-Seite des ReShade-/madVR-Add-ons nach (PROTOCOL.md §2): hello, snapshot, Events,
/// ack für alle Befehle. Verbindet sich alle 2 s neu, wie das echte Add-on.
/// </summary>
public sealed class SimulatedAddon
{
    private readonly string _pipe;
    private readonly Action<string> _log;
    private readonly object _gate = new();
    private readonly List<JsonObject> _uniforms;
    private readonly Dictionary<string, JsonObject> _defaults = new();
    private readonly JsonObject _madvr;
    private StreamWriter? _writer;
    private string _preset = @"C:\Program Files\MPC-HC\JVC NZ9.ini";
    private bool _effects = true;
    private bool _technique = true;
    private bool _madvrAvailable = true;

    public static readonly string[] Presets =
    {
        @"C:\Program Files\MPC-HC\JVC NZ9.ini", @"C:\Program Files\MPC-HC\NZ9 Rauschen.ini",
    };

    public SimulatedAddon(string pipeName, string sampleFile, Action<string>? log = null)
    {
        _pipe = pipeName; _log = log ?? (_ => { });
        _uniforms = SampleUniforms.Load(sampleFile);
        foreach (var u in _uniforms) _defaults[(string)u["id"]!] = (JsonObject)u.DeepClone();
        _madvr = BuildMadvr();
    }

    public int ConnectCount { get; private set; }
    public bool Connected { get { lock (_gate) return _writer is not null; } }
    public int UniformCount => _uniforms.Count;
    public const string TechniqueId = SampleUniforms.Effect + "::nnDYKOREL_20251112";

    public JsonNode? UniformValue(string name)
    {
        lock (_gate) return _uniforms.First(u => (string)u["name"]! == name || (string)u["id"]! == name)["value"]?.DeepClone();
    }

    private static JsonObject BuildMadvr() => new()
    {
        ["available"] = true, ["version"] = "0.92.17.0",
        ["profile_groups"] = new JsonArray(new JsonObject
        {
            ["path"] = @"processing\Profile Group 1",
            ["profiles"] = new JsonArray("Format Wechsel", "Zoom"),
            ["active"] = "Format Wechsel", ["autoselect"] = false,
        }),
        ["info"] = Info(),
        ["zoom"] = new JsonObject { ["mode"] = null, ["factor_x"] = 1.0, ["factor_y"] = 1.0 },
    };

    private static JsonObject Info() => new()
    {
        ["original_video_size"] = new JsonArray(1920, 1080), ["ar_adjusted_video_size"] = new JsonArray(1920, 1080),
        ["video_crop_rect"] = new JsonArray(0, 140, 1919, 939), ["video_output_rect"] = new JsonArray(0, 0, 2855, 1606),
        ["cropped_video_output_rect"] = new JsonArray(0, 3, 3840, 1603), ["frame_rate"] = 23.976, ["refresh_rate"] = 60.0,
        ["display_mode_size"] = new JsonArray(3840, 1606), ["yuv_matrix"] = "TV.709", ["hdr_output"] = false,
        ["exclusive_mode_active"] = false, ["rotation"] = 0,
    };

    private JsonObject Reshade() => new()
    {
        ["available"] = true, ["version"] = "6.3.3.1921", ["api_version"] = 14,
        ["preset"] = _preset, ["presets"] = new JsonArray(Presets.Select(p => (JsonNode)p).ToArray()),
        ["effects_enabled"] = _effects,
        ["techniques"] = new JsonArray(new JsonObject
            { ["id"] = TechniqueId, ["effect"] = SampleUniforms.Effect, ["name"] = "nnDYKOREL_20251112", ["enabled"] = _technique }),
        ["uniforms"] = new JsonArray(_uniforms.Select(u => u.DeepClone()).ToArray()),
    };

    public async Task RunAsync(CancellationToken ct)
    {
        while (!ct.IsCancellationRequested)
        {
            try { await RunConnectionAsync(ct).ConfigureAwait(false); }
            catch (OperationCanceledException) { return; }
            catch (Exception ex) when (ex is IOException or TimeoutException or UnauthorizedAccessException) { }
            catch (Exception ex) { _log("Fehler: " + ex.Message); }
            lock (_gate) _writer = null;
            try { await Task.Delay(2000, ct).ConfigureAwait(false); } catch (OperationCanceledException) { return; }
        }
    }

    private async Task RunConnectionAsync(CancellationToken ct)
    {
        using var client = new NamedPipeClientStream(".", _pipe, PipeDirection.InOut, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
        await client.ConnectAsync(1000, ct).ConfigureAwait(false);
        ConnectCount++;
        var writer = new StreamWriter(client, new UTF8Encoding(false)) { AutoFlush = true, NewLine = "\n" };
        lock (_gate)
        {
            _writer = writer;
            Send(new JsonObject { ["type"] = "hello", ["protocol"] = 1, ["addon_version"] = "sim-0.1", ["pid"] = Environment.ProcessId, ["exe"] = "simulator.exe" });
            SendSnapshot();
        }
        _log("verbunden");
        using var reader = new StreamReader(client, new UTF8Encoding(false));
        while (!ct.IsCancellationRequested)
        {
            var line = await reader.ReadLineAsync(ct).ConfigureAwait(false);
            if (line is null) break;
            if (JsonNode.Parse(line) is JsonObject msg && (string?)msg["type"] == "cmd") HandleCmd(msg);
        }
        lock (_gate) _writer = null;
    }

    private void Send(JsonObject o)
    {
        try { _writer?.WriteLine(o.ToJsonString()); } catch (IOException) { }
    }

    private void SendSnapshot() =>
        Send(new JsonObject { ["type"] = "snapshot", ["reshade"] = Reshade(), ["madvr"] = _madvr.DeepClone() });

    private void Ack(JsonObject cmd, bool ok, JsonNode? value = null, string? error = null)
    {
        var a = new JsonObject { ["type"] = "ack", ["req"] = cmd["req"]?.DeepClone(), ["ok"] = ok };
        if (value is not null) a["value"] = value.DeepClone();
        if (error is not null) a["error"] = error;
        Send(a);
    }

    private JsonObject? Find(string id) => _uniforms.FirstOrDefault(u => (string)u["id"]! == id);

    private void HandleCmd(JsonObject c)
    {
        lock (_gate)
        {
            var name = (string?)c["cmd"];
            if (name is null) { Ack(c, false, error: "unknown_cmd"); return; }
            if (name is "get_snapshot") { SendSnapshot(); return; }
            if (name.StartsWith("madvr.") && !_madvrAvailable) { Ack(c, false, error: "not_available"); return; }
            switch (name)
            {
                case "reshade.set_uniform":
                {
                    var u = Find((string?)c["id"] ?? "");
                    if (u is null) { Ack(c, false, error: "unknown_id"); return; }
                    if (!TryCoerce(u, c["value"], out var v)) { Ack(c, false, error: "invalid_value"); return; }
                    SetUniform(u, v!);
                    Ack(c, true, u["value"]);
                    break;
                }
                case "reshade.reset_uniform":
                {
                    var u = Find((string?)c["id"] ?? "");
                    if (u is null) { Ack(c, false, error: "unknown_id"); return; }
                    SetUniform(u, _defaults[(string)u["id"]!]["value"]!.DeepClone());
                    Ack(c, true, u["value"]);
                    break;
                }
                case "reshade.set_technique":
                    if ((string?)c["id"] != TechniqueId) { Ack(c, false, error: "unknown_id"); return; }
                    _technique = c["enabled"]!.GetValue<bool>();
                    Send(Event("reshade.technique", ("id", TechniqueId), ("enabled", _technique)));
                    Ack(c, true, _technique);
                    break;
                case "reshade.set_effects":
                    _effects = c["enabled"]!.GetValue<bool>();
                    Send(Event("reshade.effects", ("enabled", _effects)));
                    Ack(c, true, _effects);
                    break;
                case "reshade.set_preset":
                {
                    var want = (string?)c["preset"] ?? "";
                    var match = Presets.FirstOrDefault(p => string.Equals(p, want, StringComparison.OrdinalIgnoreCase)
                        || string.Equals(Path.GetFileNameWithoutExtension(p.Replace('\\', '/')), want, StringComparison.OrdinalIgnoreCase));
                    if (match is null) { Ack(c, false, error: "unknown_id"); return; }
                    _preset = match;
                    // Preset-Wechsel ändert Werte: Rauschfilter je Preset anders
                    var noise = Find(SampleUniforms.Effect + "::a6DF");
                    if (noise is not null) noise["value"] = match.Contains("Rauschen") ? 3 : 2;
                    Send(Event("reshade.preset", ("preset", _preset)));
                    SendSnapshot();
                    Ack(c, true, _preset);
                    break;
                }
                case "reshade.save_preset": Ack(c, true); break;
                case "madvr.activate_profile":
                case "madvr.autoselect_profile":
                {
                    var g = (JsonObject)((JsonArray)_madvr["profile_groups"]!)[0]!;
                    var group = (string?)c["group"];
                    if (group != (string?)g["path"]) { Ack(c, false, error: "unknown_id"); return; }
                    if (name == "madvr.activate_profile")
                    {
                        var profile = (string?)c["profile"];
                        if (!((JsonArray)g["profiles"]!).Any(p => (string?)p == profile)) { Ack(c, false, error: "unknown_id"); return; }
                        g["active"] = profile; g["autoselect"] = false;
                    }
                    else g["autoselect"] = true;
                    Send(Event("madvr.profile", ("group", group), ("active", (string?)g["active"]), ("autoselect", (bool)g["autoselect"]!)));
                    Ack(c, true);
                    break;
                }
                case "madvr.set_zoom":
                {
                    var z = (JsonObject)_madvr["zoom"]!;
                    foreach (var k in new[] { "mode", "factor_x", "factor_y" }) if (c.ContainsKey(k)) z[k] = c[k]?.DeepClone();
                    Ack(c, true);
                    break;
                }
                case "madvr.osd_message": Ack(c, true); break;
                default: Ack(c, false, error: "unknown_cmd"); break;
            }
        }
    }

    private static double D(JsonNode n) =>
        double.Parse(n.ToJsonString(), System.Globalization.CultureInfo.InvariantCulture);

    private static bool TryCoerce(JsonObject u, JsonNode? v, out JsonNode? result)
    {
        result = null;
        var type = (string)u["type"]!;
        try
        {
            switch (type)
            {
                case "bool":
                    result = v is JsonValue bv && bv.TryGetValue<bool>(out var b) ? b : D(v!) != 0;
                    return true;
                case "float":
                    result = D(v!);
                    break;
                default:
                    result = (long)Math.Round(D(v!));
                    break;
            }
        }
        catch (Exception) { return false; }

        var d = D(result!);
        if (u["min"] is not null && d < D(u["min"]!)) return false;
        if (u["max"] is not null && d > D(u["max"]!)) return false;
        var items = ((JsonArray)u["items"]!).Count;
        if (items > 0 && (d < 0 || d >= items)) return false;
        return true;
    }

    private void SetUniform(JsonObject u, JsonNode value)
    {
        u["value"] = value.DeepClone();
        Send(new JsonObject { ["type"] = "event", ["topic"] = "reshade.uniform", ["id"] = (string?)u["id"], ["value"] = value.DeepClone() });
    }

    private static JsonObject Event(string topic, params (string Key, object? Value)[] fields)
    {
        var o = new JsonObject { ["type"] = "event", ["topic"] = topic };
        foreach (var (k, v) in fields) o[k] = v is null ? null : JsonValue.Create(v);
        return o;
    }

    // ---- Simulation von Änderungen an der Add-on-Seite (z. B. in der ReShade-Oberfläche) ----

    /// <summary>Wert ändert sich in der ReShade-Oberfläche → Event ohne Befehl.</summary>
    public void ChangeUniformLocally(string name, JsonNode value)
    {
        lock (_gate)
        {
            var u = _uniforms.First(x => (string)x["name"]! == name || (string)x["id"]! == name);
            SetUniform(u, value);
        }
    }

    public void ChangeInfo(double frameRate)
    {
        lock (_gate)
        {
            var info = (JsonObject)_madvr["info"]!;
            info["frame_rate"] = frameRate;
            Send(new JsonObject { ["type"] = "event", ["topic"] = "madvr.info", ["info"] = info.DeepClone() });
        }
    }

    public void SetMadvrAvailable(bool available)
    {
        lock (_gate)
        {
            _madvrAvailable = available;
            _madvr["available"] = available;
            Send(Event("madvr.available", ("available", available)));
        }
    }

    /// <summary>Verbindung kappen (Add-on-Absturz); Reconnect folgt automatisch.</summary>
    public void DropConnection()
    {
        lock (_gate) { try { _writer?.BaseStream.Dispose(); } catch { } _writer = null; }
    }
}
