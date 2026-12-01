using System.Text.Json.Nodes;
using CineBridge.Core.Input;
using CineBridge.Core.Pipe;
using CineBridge.Core.Protocol;
using CineBridge.Core.State;
using static CineBridge.Core.Protocol.ProtocolConstants;

namespace CineBridge.Core;

/// <summary>
/// Validiert <c>cmd</c>-Nachrichten von HA, leitet sie ans Add-on weiter (oder führt sie lokal aus)
/// und baut die <c>result</c>-Antwort. Nach erfolgreichem <c>ack</c> wird der Zustand sofort nachgezogen.
/// </summary>
public sealed class CommandRouter
{
    public static readonly TimeSpan AddonTimeout = TimeSpan.FromSeconds(5);

    private readonly AddonBridge _bridge;
    private readonly StateStore _store;
    private readonly IKeySender _keys;

    public CommandRouter(AddonBridge bridge, StateStore store, IKeySender keys)
    {
        _bridge = bridge; _store = store; _keys = keys;
    }

    /// <summary>Gibt die Antwort zurück; <c>get_state</c> liefert dagegen <c>null</c> (Aufrufer sendet <c>state</c>).</summary>
    public async Task<JsonObject?> ExecuteAsync(JsonObject msg)
    {
        JsonNode? req = msg["req"] is JsonValue iv && iv.TryGetValue<long>(out var l) ? JsonValue.Create(l) : null;
        string cmd = msg["cmd"] is JsonValue cv && cv.TryGetValue<string>(out var s) ? s : "";

        if (req is null) return Result(null, AckResult.Fail(Errors.BadRequest));
        if (cmd == Cmd.GetState) return null;

        if (cmd == Cmd.SendKey)
        {
            if (!KeyChord.TryParse(msg["keys"] is JsonValue kv && kv.TryGetValue<string>(out var k) ? k : null, out var chord))
                return Result(req, AckResult.Fail(Errors.BadRequest));
            var err = _keys.Send(chord!);
            return Result(req, err is null ? new AckResult(true, null, null) : AckResult.Fail(err));
        }

        var (known, valid) = Validate(cmd, msg);
        if (!known) return Result(req, AckResult.Fail(Errors.UnknownCmd));
        if (!valid) return Result(req, AckResult.Fail(Errors.BadRequest));

        var parameters = new JsonObject();
        foreach (var (key, value) in msg)
            if (key is not ("type" or "req" or "cmd")) parameters[key] = value?.DeepClone();
        if (cmd == Cmd.OsdMessage && !parameters.ContainsKey("ms")) parameters["ms"] = 3000;

        var ack = await _bridge.SendCommandAsync(cmd, parameters, AddonTimeout).ConfigureAwait(false);
        if (ack.Ok) SyncState(cmd, parameters, ack);
        return Result(req, ack);
    }

    private static JsonObject Result(JsonNode? req, AckResult r)
    {
        var o = new JsonObject { ["type"] = "result", ["req"] = req, ["ok"] = r.Ok };
        if (r.Value is not null) o["value"] = r.Value.DeepClone();
        if (r.Error is not null) o["error"] = r.Error;
        return o;
    }

    /// <summary>Bekannt? Und Pflichtparameter vorhanden und vom richtigen Typ?</summary>
    internal static (bool Known, bool Valid) Validate(string cmd, JsonObject m)
    {
        bool Str(string key) => m[key] is JsonValue v && v.TryGetValue<string>(out var s) && s.Length > 0;
        bool Bool(string key) => m[key] is JsonValue v && v.TryGetValue<bool>(out _);
        bool Num(string key) => m[key] is JsonValue v && (v.TryGetValue<double>(out _) || v.TryGetValue<long>(out _));
        bool OptNum(string key) => !m.ContainsKey(key) || m[key] is null || Num(key);

        switch (cmd)
        {
            case Cmd.SetUniform:
                var val = m["value"];
                var ok = val is JsonValue jv && (jv.TryGetValue<bool>(out _) || Num("value"))
                      || val is JsonArray { Count: > 0 } arr && arr.All(e => e is JsonValue ev && (ev.TryGetValue<double>(out _) || ev.TryGetValue<bool>(out _)));
                return (true, Str("id") && ok);
            case Cmd.ResetUniform: return (true, Str("id"));
            case Cmd.SetTechnique: return (true, Str("id") && Bool("enabled"));
            case Cmd.SetEffects: return (true, Bool("enabled"));
            case Cmd.SetPreset: return (true, Str("preset"));
            case Cmd.SavePreset: return (true, true);
            case Cmd.ActivateProfile: return (true, Str("group") && Str("profile"));
            case Cmd.AutoselectProfile: return (true, Str("group"));
            case Cmd.SetZoom:
                return (true, OptNum("factor_x") && OptNum("factor_y") && OptNum("align_x") && OptNum("align_y")
                              && OptNum("offset_x") && OptNum("offset_y"));
            case Cmd.OsdMessage: return (true, Str("text") && (!m.ContainsKey("ms") || Num("ms")));
            default: return (false, false);
        }
    }

    /// <summary>Zieht den Zustand nach, ohne auf das Event des Add-ons zu warten (Doppeltes erzeugt keinen Patch).</summary>
    private void SyncState(string cmd, JsonObject p, AckResult ack)
    {
        switch (cmd)
        {
            case Cmd.SetUniform when (string?)p["id"] is { } id && ack.Value is not null:
                _store.Apply(new PatchOp($"reshade.uniform:{id}", ack.Value));
                break;
            case Cmd.SetTechnique when (string?)p["id"] is { } tid:
                _store.Apply(new PatchOp($"reshade.technique:{tid}", p["enabled"]));
                break;
            case Cmd.SetEffects:
                _store.Apply(new PatchOp("reshade.effects_enabled", p["enabled"]));
                break;
            case Cmd.SetZoom:
                var zoom = _store.Get("madvr.zoom") as JsonObject ?? new JsonObject();
                foreach (var key in new[] { "mode", "factor_x", "factor_y" })
                    if (p.ContainsKey(key)) zoom[key] = p[key]?.DeepClone();
                _store.Apply(new PatchOp("madvr.zoom", zoom));
                break;
        }
    }
}
