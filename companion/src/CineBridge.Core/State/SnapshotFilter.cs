using System.Text.Json.Nodes;
using CineBridge.Core.Config;

namespace CineBridge.Core.State;

/// <summary>Wendet die Filter aus config.json (Kategorien, Effekte, Profilgruppe) auf einen Add-on-Snapshot an.</summary>
public static class SnapshotFilter
{
    public static JsonObject FilterReshade(JsonObject reshade, CompanionConfig cfg)
    {
        var copy = (JsonObject)reshade.DeepClone();
        if (cfg.CategoryFilter.Count > 0 && copy["uniforms"] is JsonArray uniforms)
        {
            var keep = new JsonArray();
            foreach (var u in uniforms)
            {
                var cat = (string?)u?["category"] ?? "";
                if (cfg.CategoryFilter.Any(c => string.Equals(c, cat, StringComparison.OrdinalIgnoreCase)))
                    keep.Add(u!.DeepClone());
            }
            copy["uniforms"] = keep;
        }
        if (cfg.EffectFilter.Count > 0)
        {
            KeepEffects(copy, "uniforms", cfg);
            KeepEffects(copy, "techniques", cfg);
        }
        return copy;
    }

    private static void KeepEffects(JsonObject reshade, string list, CompanionConfig cfg)
    {
        if (reshade[list] is not JsonArray items) return;
        var keep = new JsonArray();
        foreach (var item in items)
        {
            var effect = (string?)item?["effect"] ?? "";
            if (cfg.EffectFilter.Any(e => string.Equals(e, effect, StringComparison.OrdinalIgnoreCase)))
                keep.Add(item!.DeepClone());
        }
        reshade[list] = keep;
    }

    public static JsonObject FilterMadvr(JsonObject madvr, CompanionConfig cfg)
    {
        var copy = (JsonObject)madvr.DeepClone();
        if (!string.IsNullOrWhiteSpace(cfg.MadvrProfileGroup) && copy["profile_groups"] is JsonArray groups)
        {
            var keep = new JsonArray();
            foreach (var g in groups)
            {
                var p = (string?)g?["path"] ?? "";
                var tail = p[(p.LastIndexOf('\\') + 1)..];
                if (string.Equals(p, cfg.MadvrProfileGroup, StringComparison.OrdinalIgnoreCase) ||
                    string.Equals(tail, cfg.MadvrProfileGroup, StringComparison.OrdinalIgnoreCase))
                    keep.Add(g!.DeepClone());
            }
            copy["profile_groups"] = keep;
        }
        return copy;
    }
}
