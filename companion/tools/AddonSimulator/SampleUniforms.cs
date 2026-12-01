using System.Globalization;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace CineBridge.AddonSimulator;

/// <summary>Liest <c>uniforms_runtime.txt</c> (Spike-Log) und baut daraus Uniform-Objekte nach PROTOCOL.md §1.</summary>
public static partial class SampleUniforms
{
    public const string Effect = "nnDYKOREL_reworked_no_logo.fx";

    [GeneratedRegex(@"^#\d+ name=(?<name>\S+) type=(?<type>\w+)\[(?<c>\d+)x\d+\] value=(?<value>\S+) ui_type='(?<ui>[^']*)' ui_label='(?<label>[^']*)' ui_category='(?<cat>[^']*)' ui_items='(?<items>[^']*)' source='[^']*' min=(?<min>\S+) max=(?<max>\S+)")]
    private static partial Regex Line();

    public static List<JsonObject> Load(string path)
    {
        var list = new List<JsonObject>();
        foreach (var line in File.ReadLines(path))
        {
            var m = Line().Match(line);
            if (!m.Success) continue;
            var type = m.Groups["type"].Value;
            var raw = m.Groups["value"].Value;
            JsonNode value = type switch
            {
                "bool" => raw is "1" or "true",
                "float" => double.Parse(raw, CultureInfo.InvariantCulture),
                _ => (long)double.Parse(raw, CultureInfo.InvariantCulture),
            };
            var items = new JsonArray();
            if (m.Groups["items"].Value.Length > 0)
                foreach (var it in m.Groups["items"].Value.Split('|')) items.Add(it);
            var name = m.Groups["name"].Value;
            list.Add(new JsonObject
            {
                ["id"] = $"{Effect}::{name}", ["effect"] = Effect, ["name"] = name, ["type"] = type,
                ["components"] = int.Parse(m.Groups["c"].Value), ["value"] = value,
                ["ui_type"] = m.Groups["ui"].Value, ["label"] = m.Groups["label"].Value.Trim(),
                ["category"] = m.Groups["cat"].Value, ["items"] = items,
                ["min"] = Num(m.Groups["min"].Value), ["max"] = Num(m.Groups["max"].Value), ["step"] = null,
                ["tooltip"] = "",
            });
        }
        return list;
    }

    private static JsonNode? Num(string s) =>
        double.TryParse(s, NumberStyles.Float, CultureInfo.InvariantCulture, out var d) ? d : null;
}
