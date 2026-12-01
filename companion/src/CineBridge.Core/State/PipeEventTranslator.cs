using System.Text.Json.Nodes;

namespace CineBridge.Core.State;

/// <summary>Übersetzt Pipe-<c>event</c>-Nachrichten (PROTOCOL.md §2) in Patch-Operationen (§3).</summary>
public static class PipeEventTranslator
{
    public static IReadOnlyList<PatchOp> ToOps(JsonObject evt)
    {
        var topic = (string?)evt["topic"];
        switch (topic)
        {
            case "reshade.uniform" when Str(evt, "id") is { } id && evt.ContainsKey("value"):
                return One($"reshade.uniform:{id}", evt["value"]);
            case "reshade.technique" when Str(evt, "id") is { } tid && evt.ContainsKey("enabled"):
                return One($"reshade.technique:{tid}", evt["enabled"]);
            case "reshade.preset" when evt.ContainsKey("preset"):
                return One("reshade.preset", evt["preset"]);
            case "reshade.effects" when evt.ContainsKey("enabled"):
                return One("reshade.effects_enabled", evt["enabled"]);
            case "madvr.available" when evt.ContainsKey("available"):
                return One("madvr.available", evt["available"]);
            case "madvr.profile" when Str(evt, "group") is { } group:
                return One($"madvr.profile:{group}", new JsonObject
                {
                    ["active"] = evt["active"]?.DeepClone(),
                    ["autoselect"] = evt["autoselect"]?.DeepClone(),
                });
            case "madvr.info" when evt["info"] is JsonObject info:
                return One("madvr.info", info);
            default:
                return Array.Empty<PatchOp>();
        }
    }

    private static string? Str(JsonObject o, string key) => o[key] is JsonValue v && v.TryGetValue<string>(out var s) ? s : null;
    private static IReadOnlyList<PatchOp> One(string path, JsonNode? value) => new[] { new PatchOp(path, value) };
}
