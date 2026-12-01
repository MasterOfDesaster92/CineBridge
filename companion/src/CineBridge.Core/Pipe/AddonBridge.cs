using System.Text.Json.Nodes;
using CineBridge.Core.Config;
using CineBridge.Core.Protocol;
using CineBridge.Core.State;
using Microsoft.Extensions.Logging;

namespace CineBridge.Core.Pipe;

/// <summary>Ergebnis eines Add-on-Befehls (entspricht <c>ack</c>).</summary>
public sealed record AckResult(bool Ok, JsonNode? Value, string? Error)
{
    public static AckResult Fail(string error) => new(false, null, error);
}

/// <summary>
/// Verwaltet das (genau eine) aktive Add-on: Nachrichten → Zustand, Befehle → Pipe, <c>ack</c> → wartende Aufrufer.
/// Ein neuer Client ersetzt den alten.
/// </summary>
public sealed class AddonBridge
{
    private static readonly TimeSpan SnapshotGrace = TimeSpan.FromSeconds(2);

    private readonly StateStore _store;
    private readonly CompanionConfig _cfg;
    private readonly ILogger _log;
    private readonly object _gate = new();
    private readonly Dictionary<int, TaskCompletionSource<AckResult>> _pending = new();
    private AddonSession? _current;
    private int _nextReq;

    public AddonBridge(StateStore store, CompanionConfig cfg, ILogger log)
    {
        _store = store; _cfg = cfg; _log = log;
    }

    public bool IsConnected { get { lock (_gate) return _current is { HelloReceived: true }; } }

    /// <summary>Wird für jede Zeile einer Pipe-Verbindung aufgerufen.</summary>
    public void HandleMessage(AddonSession session, JsonObject msg)
    {
        var type = (string?)msg["type"];
        if (type == "hello") { OnHello(session, msg); return; }

        lock (_gate)
        {
            if (!ReferenceEquals(_current, session) || !session.HelloReceived)
            {
                _log.LogWarning("Pipe-Nachricht '{Type}' vor hello oder von ersetztem Client ignoriert", type);
                return;
            }
        }

        switch (type)
        {
            case "snapshot": OnSnapshot(session, msg); break;
            case "event": OnEvent(session, msg); break;
            case "ack": OnAck(msg); break;
            case "log": OnLog(msg); break;
            default: _log.LogDebug("Unbekannter Pipe-Nachrichtentyp '{Type}' ignoriert", type); break;
        }
    }

    private void OnHello(AddonSession session, JsonObject msg)
    {
        AddonSession? old;
        lock (_gate)
        {
            old = ReferenceEquals(_current, session) ? null : _current;
            _current = session;
            session.HelloReceived = true;
            session.AddonPid = (int?)msg["pid"];
        }
        var proto = (int?)msg["protocol"];
        if (proto != ProtocolConstants.Version)
            _log.LogWarning("Add-on meldet Protokoll {Proto}, erwartet {Expected}", proto, ProtocolConstants.Version);
        _log.LogInformation("Add-on verbunden: Version {Version}, PID {Pid}, {Exe}",
            (string?)msg["addon_version"], session.AddonPid, (string?)msg["exe"]);

        if (old is not null)
        {
            _log.LogInformation("Vorheriger Add-on-Client wird ersetzt");
            FailPending(ProtocolConstants.Errors.AddonNotConnected);
            old.Dispose();
        }
        _store.Apply(new PatchOp("addon_connected", true));
        _ = Task.Run(() => RequestSnapshotIfMissingAsync(session));
    }

    private async Task RequestSnapshotIfMissingAsync(AddonSession session)
    {
        try
        {
            await Task.Delay(SnapshotGrace, session.Token).ConfigureAwait(false);
            if (!session.SnapshotReceived)
            {
                _log.LogInformation("Kein Snapshot nach hello, fordere get_snapshot an");
                await RequestSnapshotAsync(session).ConfigureAwait(false);
            }
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) { _log.LogDebug(ex, "get_snapshot konnte nicht gesendet werden"); }
    }

    private Task RequestSnapshotAsync(AddonSession session) =>
        session.SendLineAsync(new JsonObject
            { ["type"] = "cmd", ["req"] = Interlocked.Increment(ref _nextReq), ["cmd"] = "get_snapshot" }.ToJsonString());

    private void OnEvent(AddonSession session, JsonObject msg)
    {
        _store.Apply(PipeEventTranslator.ToOps(msg));
        if ((string?)msg["topic"] == "madvr.available" && msg["available"] is JsonValue v && v.TryGetValue<bool>(out var up) && up)
        {
            session.MadvrGroupsReceived = false;
            _ = Task.Run(() => RefreshMadvrAsync(session));
        }
    }

    /// <summary>
    /// Findet das Add-on madVR erst nach seinem Snapshot, fehlen Profilgruppen, Version und Zoom: das Ereignis
    /// <c>madvr.available</c> bringt sie nicht mit. Deshalb nachfordern, bis ein Snapshot mit Profilgruppen kommt
    /// (kurz warten, weil das Add-on seinen Zwischenspeicher erst nach dem Ereignis füllt).
    /// </summary>
    private async Task RefreshMadvrAsync(AddonSession session)
    {
        try
        {
            for (var attempt = 1; attempt <= 5; attempt++)
            {
                await Task.Delay(TimeSpan.FromMilliseconds(500 * attempt), session.Token).ConfigureAwait(false);
                if (session.MadvrGroupsReceived) return;
                await RequestSnapshotAsync(session).ConfigureAwait(false);
            }
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) { _log.LogDebug(ex, "get_snapshot konnte nicht gesendet werden"); }
    }

    private void OnSnapshot(AddonSession session, JsonObject msg)
    {
        session.SnapshotReceived = true;
        if (msg["madvr"]?["profile_groups"] is JsonArray) session.MadvrGroupsReceived = true;
        var ops = new List<PatchOp>();
        if (msg["reshade"] is JsonObject r) ops.Add(new PatchOp("reshade", SnapshotFilter.FilterReshade(r, _cfg)));
        if (msg["madvr"] is JsonObject m) ops.Add(new PatchOp("madvr", SnapshotFilter.FilterMadvr(m, _cfg)));
        _store.Apply(ops);
    }

    private void OnAck(JsonObject msg)
    {
        if (msg["req"] is not JsonValue rv || !rv.TryGetValue<int>(out var req)) return;
        TaskCompletionSource<AckResult>? tcs;
        lock (_gate) { _pending.Remove(req, out tcs); }
        // ack zu get_snapshot (oder abgelaufene Anfrage): nichts zu tun
        tcs?.TrySetResult(new AckResult(
            msg["ok"] is JsonValue ok && ok.TryGetValue<bool>(out var b) && b,
            msg["value"]?.DeepClone(),
            (string?)msg["error"]));
    }

    private void OnLog(JsonObject msg)
    {
        var level = ((string?)msg["level"])?.ToLowerInvariant() switch
        {
            "error" => LogLevel.Error, "warn" or "warning" => LogLevel.Warning, "debug" => LogLevel.Debug, _ => LogLevel.Information,
        };
        _log.Log(level, "[Add-on] {Message}", (string?)msg["message"]);
    }

    /// <summary>Verbindung beendet: Zustand zurücksetzen, wartende Befehle abbrechen.</summary>
    public void Detach(AddonSession session)
    {
        bool wasCurrent;
        lock (_gate)
        {
            wasCurrent = ReferenceEquals(_current, session);
            if (wasCurrent) _current = null;
        }
        session.Dispose();
        if (!wasCurrent) return;

        _log.LogInformation("Add-on getrennt");
        FailPending(ProtocolConstants.Errors.AddonNotConnected);
        _store.Apply(
            new PatchOp("addon_connected", false),
            new PatchOp("reshade", new JsonObject { ["available"] = false }),
            new PatchOp("madvr", new JsonObject { ["available"] = false }));
    }

    private void FailPending(string error)
    {
        List<TaskCompletionSource<AckResult>> list;
        lock (_gate) { list = _pending.Values.ToList(); _pending.Clear(); }
        foreach (var t in list) t.TrySetResult(AckResult.Fail(error));
    }

    /// <summary>Sendet einen Befehl an das Add-on und wartet auf dessen <c>ack</c>.</summary>
    public async Task<AckResult> SendCommandAsync(string cmd, JsonObject parameters, TimeSpan timeout)
    {
        AddonSession? session;
        int req;
        var tcs = new TaskCompletionSource<AckResult>(TaskCreationOptions.RunContinuationsAsynchronously);
        lock (_gate)
        {
            session = _current;
            if (session is not { HelloReceived: true }) return AckResult.Fail(ProtocolConstants.Errors.AddonNotConnected);
            req = Interlocked.Increment(ref _nextReq);
            _pending[req] = tcs;
        }

        var msg = (JsonObject)parameters.DeepClone();
        msg["type"] = "cmd"; msg["req"] = req; msg["cmd"] = cmd;
        try
        {
            await session.SendLineAsync(msg.ToJsonString()).ConfigureAwait(false);
        }
        catch (Exception ex)
        {
            _log.LogWarning(ex, "Befehl {Cmd} konnte nicht an das Add-on gesendet werden", cmd);
            lock (_gate) _pending.Remove(req);
            return AckResult.Fail(ProtocolConstants.Errors.AddonNotConnected);
        }

        using var cts = new CancellationTokenSource(timeout);
        await using var reg = cts.Token.Register(() => tcs.TrySetResult(AckResult.Fail(ProtocolConstants.Errors.Timeout)));
        var result = await tcs.Task.ConfigureAwait(false);
        lock (_gate) _pending.Remove(req);
        return result;
    }
}
