using System.Text.Json.Nodes;

namespace CineBridge.Core.State;

/// <summary>Empfänger von Patch-/State-Nachrichten (ein verbundener HA-Client).</summary>
public interface IPatchSink
{
    /// <summary>Darf nicht blockieren. <c>false</c> = Client zu langsam/tot, wird abgemeldet.</summary>
    bool TryEnqueue(string message);
}

/// <summary>Eine Änderung nach dem Pfadschema aus PROTOCOL.md §3 (Patch-Pfade).</summary>
public readonly record struct PatchOp(string Path, JsonNode? Value);

/// <summary>
/// Zentraler Status-Cache. Jede Änderung läuft über <see cref="Apply"/>, erzeugt Patch-Operationen
/// nur bei echter Änderung und verteilt sie in Reihenfolge an alle Abonnenten.
/// </summary>
public sealed class StateStore
{
    private readonly object _gate = new();
    private readonly List<IPatchSink> _sinks = new();
    private readonly JsonObject _root = CreateInitial();

    public static JsonObject CreateInitial() => new()
    {
        ["addon_connected"] = false,
        ["player"] = new JsonObject
        {
            ["running"] = false, ["state"] = "stopped", ["file"] = "", ["position"] = 0, ["duration"] = 0,
        },
        ["display"] = new JsonObject { ["width"] = 0, ["height"] = 0, ["refresh_rate"] = 0.0, ["hdr"] = false },
        ["reshade"] = new JsonObject { ["available"] = false },
        ["madvr"] = new JsonObject { ["available"] = false },
    };

    public int SubscriberCount { get { lock (_gate) return _sinks.Count; } }

    /// <summary>Kopie des kompletten Zustands.</summary>
    public JsonObject Snapshot() { lock (_gate) return (JsonObject)_root.DeepClone(); }

    public static string StateMessage(JsonObject state) =>
        new JsonObject { ["type"] = "state", ["state"] = state.DeepClone() }.ToJsonString();

    /// <summary>
    /// Meldet einen Client an und stellt ihm <c>state</c> als erste Nachricht zu; alle späteren Patches
    /// folgen lückenlos danach.
    /// </summary>
    public bool Subscribe(IPatchSink sink)
    {
        lock (_gate)
        {
            if (!sink.TryEnqueue(StateMessage(_root))) return false;
            _sinks.Add(sink);
            return true;
        }
    }

    public void Unsubscribe(IPatchSink sink) { lock (_gate) _sinks.Remove(sink); }

    /// <summary>Wendet Operationen an und gibt die tatsächlich geänderten zurück (ein <c>patch</c> an alle).</summary>
    public IReadOnlyList<PatchOp> Apply(IEnumerable<PatchOp> ops)
    {
        var changed = new List<PatchOp>();
        lock (_gate)
        {
            foreach (var op in ops)
                if (StatePath.TryApply(_root, op.Path, op.Value))
                    changed.Add(new PatchOp(op.Path, op.Value?.DeepClone()));
            if (changed.Count == 0) return changed;

            var arr = new JsonArray();
            foreach (var c in changed)
                arr.Add(new JsonObject { ["path"] = c.Path, ["value"] = c.Value?.DeepClone() });
            var msg = new JsonObject { ["type"] = "patch", ["ops"] = arr }.ToJsonString();
            foreach (var sink in _sinks.ToArray())
                if (!sink.TryEnqueue(msg)) _sinks.Remove(sink);
        }
        return changed;
    }

    public IReadOnlyList<PatchOp> Apply(params PatchOp[] ops) => Apply((IEnumerable<PatchOp>)ops);

    public JsonNode? Get(string path) { lock (_gate) return StatePath.Read(_root, path)?.DeepClone(); }
}
