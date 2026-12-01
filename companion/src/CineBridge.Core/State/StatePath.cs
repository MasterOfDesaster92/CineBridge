using System.Text.Json.Nodes;

namespace CineBridge.Core.State;

/// <summary>Interpretation der Patch-Pfade aus PROTOCOL.md §3.</summary>
public static class StatePath
{
    private static readonly HashSet<string> TopLevel = new() { "addon_connected", "player", "display", "reshade", "madvr" };
    private static readonly HashSet<string> ReshadeKeys = new() { "preset", "effects_enabled" };
    private static readonly HashSet<string> MadvrKeys = new() { "available", "info", "zoom" };

    /// <summary>Setzt den Wert; <c>false</c>, wenn der Pfad unbekannt/unauflösbar ist oder sich nichts ändert.</summary>
    public static bool TryApply(JsonObject root, string path, JsonNode? value)
    {
        if (TopLevel.Contains(path)) return Set(root, path, value);

        var colon = path.IndexOf(':');
        if (colon > 0)
        {
            var kind = path[..colon];
            var key = path[(colon + 1)..];
            switch (kind)
            {
                case "reshade.uniform":
                    return SetListEntry(root, "reshade", "uniforms", "id", key, "value", value);
                case "reshade.technique":
                    return SetListEntry(root, "reshade", "techniques", "id", key, "enabled", value);
                case "madvr.profile":
                    return ApplyProfile(root, key, value);
            }
            return false;
        }

        var dot = path.IndexOf('.');
        if (dot <= 0) return false;
        var section = path[..dot];
        var prop = path[(dot + 1)..];
        if (section == "reshade" && ReshadeKeys.Contains(prop) && root["reshade"] is JsonObject r) return Set(r, prop, value);
        if (section == "madvr" && MadvrKeys.Contains(prop) && root["madvr"] is JsonObject m) return Set(m, prop, value);
        return false;
    }

    public static JsonNode? Read(JsonObject root, string path)
    {
        JsonNode? cur = root;
        foreach (var part in path.Split('.'))
        {
            if (cur is not JsonObject o) return null;
            cur = o[part];
        }
        return cur;
    }

    private static bool Set(JsonObject obj, string key, JsonNode? value)
    {
        if (obj.TryGetPropertyValue(key, out var old) && JsonNode.DeepEquals(old, value)) return false;
        obj[key] = value?.DeepClone();
        return true;
    }

    private static bool SetListEntry(JsonObject root, string section, string list, string idField, string id,
        string field, JsonNode? value)
    {
        if (root[section] is not JsonObject s || s[list] is not JsonArray arr) return false;
        foreach (var item in arr)
            if (item is JsonObject o && (string?)o[idField] == id)
                return Set(o, field, value);
        return false;
    }

    /// <summary>Gruppe wird über den vollen Pfad gefunden, ersatzweise über den letzten Pfadteil.</summary>
    public static JsonObject? FindProfileGroup(JsonObject root, string group)
    {
        if (root["madvr"] is not JsonObject m || m["profile_groups"] is not JsonArray arr) return null;
        JsonObject? byTail = null;
        foreach (var item in arr)
        {
            if (item is not JsonObject g) continue;
            var p = (string?)g["path"] ?? "";
            if (string.Equals(p, group, StringComparison.OrdinalIgnoreCase)) return g;
            if (string.Equals(p[(p.LastIndexOf('\\') + 1)..], group, StringComparison.OrdinalIgnoreCase)) byTail ??= g;
        }
        return byTail;
    }

    private static bool ApplyProfile(JsonObject root, string group, JsonNode? value)
    {
        if (value is not JsonObject v) return false;
        var g = FindProfileGroup(root, group);
        if (g is null) return false;
        var changed = false;
        if (v.TryGetPropertyValue("active", out var a)) changed |= Set(g, "active", a);
        if (v.TryGetPropertyValue("autoselect", out var s)) changed |= Set(g, "autoselect", s);
        return changed;
    }
}
