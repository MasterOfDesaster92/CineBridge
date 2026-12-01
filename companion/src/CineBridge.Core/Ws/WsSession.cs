using System.Net.WebSockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading.Channels;
using CineBridge.Core.Config;
using CineBridge.Core.Protocol;
using CineBridge.Core.State;
using Microsoft.Extensions.Logging;

namespace CineBridge.Core.Ws;

/// <summary>Eine WebSocket-Verbindung von HA: Auth, danach state/patch-Push und cmd/result.</summary>
internal sealed class WsSession : IPatchSink
{
    private const int MaxMessageBytes = 1024 * 1024;
    private static readonly TimeSpan AuthTimeout = TimeSpan.FromSeconds(10);
    private static readonly TimeSpan IdleTimeout = TimeSpan.FromSeconds(90); // HA pingt alle 30 s

    private readonly WebSocket _ws;
    private readonly CompanionConfig _cfg;
    private readonly StateStore _store;
    private readonly CommandRouter _router;
    private readonly ILogger _log;
    private readonly string _remote;
    private readonly Channel<string> _outbox = Channel.CreateBounded<string>(
        new BoundedChannelOptions(1024) { SingleReader = true, FullMode = BoundedChannelFullMode.Wait });
    private readonly CancellationTokenSource _cts = new();

    public WsSession(WebSocket ws, CompanionConfig cfg, StateStore store, CommandRouter router, ILogger log, string remote)
    {
        _ws = ws; _cfg = cfg; _store = store; _router = router; _log = log; _remote = remote;
    }

    public bool TryEnqueue(string message)
    {
        if (_outbox.Writer.TryWrite(message)) return true;
        _log.LogWarning("HA-Client {Remote} zu langsam, Verbindung wird getrennt", _remote);
        _cts.Cancel();
        return false;
    }

    public async Task RunAsync(CancellationToken appStopping)
    {
        using var linked = CancellationTokenSource.CreateLinkedTokenSource(appStopping, _cts.Token);
        var ct = linked.Token;
        Task? writer = null;
        var subscribed = false;
        try
        {
            if (!await AuthenticateAsync(ct).ConfigureAwait(false)) return;

            writer = Task.Run(() => WriteLoopAsync(ct));
            subscribed = _store.Subscribe(this); // state ist damit die erste Nachricht im Postausgang
            if (!subscribed) return;
            _log.LogInformation("HA-Client {Remote} verbunden", _remote);

            await ReadLoopAsync(ct).ConfigureAwait(false);
        }
        catch (OperationCanceledException) { }
        catch (WebSocketException) { }
        catch (Exception ex) { _log.LogError(ex, "Fehler in WebSocket-Sitzung {Remote}", _remote); }
        finally
        {
            _store.Unsubscribe(this);
            _outbox.Writer.TryComplete();
            linked.Cancel();
            if (writer is not null) { try { await writer.ConfigureAwait(false); } catch { } }
            try
            {
                if (_ws.State is WebSocketState.Open or WebSocketState.CloseReceived)
                    await _ws.CloseAsync(WebSocketCloseStatus.NormalClosure, null, CancellationToken.None)
                        .WaitAsync(TimeSpan.FromSeconds(2)).ConfigureAwait(false);
            }
            catch { }
            if (subscribed) _log.LogInformation("HA-Client {Remote} getrennt", _remote);
        }
    }

    private async Task<bool> AuthenticateAsync(CancellationToken ct)
    {
        using var authCts = CancellationTokenSource.CreateLinkedTokenSource(ct);
        authCts.CancelAfter(AuthTimeout);
        JsonObject? msg;
        try { msg = await ReceiveJsonAsync(authCts.Token).ConfigureAwait(false); }
        catch (OperationCanceledException) when (!ct.IsCancellationRequested) { return false; }

        var ok = false;
        if (msg is not null && (string?)msg["type"] == "auth" && msg["token"] is JsonValue tv && tv.TryGetValue<string>(out var token))
        {
            var expected = SHA256.HashData(Encoding.UTF8.GetBytes(_cfg.Token));
            var given = SHA256.HashData(Encoding.UTF8.GetBytes(token));
            ok = CryptographicOperations.FixedTimeEquals(expected, given);
        }

        if (!ok)
        {
            _log.LogWarning("Anmeldung von {Remote} abgelehnt", _remote);
            await Task.Delay(1000, ct).ConfigureAwait(false); // bremst Raten
            await SendNowAsync("{\"type\":\"auth_failed\"}", ct).ConfigureAwait(false);
            try { await _ws.CloseAsync(WebSocketCloseStatus.PolicyViolation, "auth_failed", CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(2)); }
            catch { }
            return false;
        }

        await SendNowAsync(new JsonObject
        {
            ["type"] = "auth_ok", ["companion_id"] = _cfg.CompanionId,
            ["companion_version"] = CompanionInfo.Version, ["protocol"] = ProtocolConstants.Version,
        }.ToJsonString(), ct).ConfigureAwait(false);
        return true;
    }

    private async Task ReadLoopAsync(CancellationToken ct)
    {
        while (!ct.IsCancellationRequested)
        {
            using var idle = CancellationTokenSource.CreateLinkedTokenSource(ct);
            idle.CancelAfter(IdleTimeout);
            JsonObject? msg;
            try { msg = await ReceiveJsonAsync(idle.Token).ConfigureAwait(false); }
            catch (OperationCanceledException) when (!ct.IsCancellationRequested)
            {
                _log.LogWarning("HA-Client {Remote}: keine Nachricht seit {Sec} s, getrennt", _remote, IdleTimeout.TotalSeconds);
                return;
            }
            if (msg is null) return; // Close oder ungültig/zu groß

            switch ((string?)msg["type"])
            {
                case "ping": TryEnqueue("{\"type\":\"pong\"}"); break;
                case "cmd": _ = Task.Run(() => HandleCmdAsync(msg), ct); break;
                default: _log.LogDebug("Unbekannte WS-Nachricht ignoriert"); break;
            }
        }
    }

    private async Task HandleCmdAsync(JsonObject msg)
    {
        try
        {
            var result = await _router.ExecuteAsync(msg).ConfigureAwait(false);
            if (result is null) TryEnqueue(StateStore.StateMessage(_store.Snapshot())); // get_state
            else TryEnqueue(result.ToJsonString());
        }
        catch (Exception ex)
        {
            _log.LogError(ex, "Befehl fehlgeschlagen");
            TryEnqueue(new JsonObject
            {
                ["type"] = "result", ["req"] = msg["req"]?.DeepClone(), ["ok"] = false, ["error"] = ProtocolConstants.Errors.Failed,
            }.ToJsonString());
        }
    }

    private async Task WriteLoopAsync(CancellationToken ct)
    {
        try
        {
            await foreach (var m in _outbox.Reader.ReadAllAsync(ct).ConfigureAwait(false))
                await SendNowAsync(m, ct).ConfigureAwait(false);
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) { _log.LogDebug(ex, "Schreibschleife beendet"); }
        finally { _cts.Cancel(); }
    }

    private Task SendNowAsync(string json, CancellationToken ct) =>
        _ws.SendAsync(Encoding.UTF8.GetBytes(json), WebSocketMessageType.Text, true, ct);

    /// <summary>Liest eine Textnachricht; <c>null</c> bei Close, Binärdaten, Überlänge oder ungültigem JSON.</summary>
    private async Task<JsonObject?> ReceiveJsonAsync(CancellationToken ct)
    {
        var buffer = new byte[8192];
        using var ms = new MemoryStream();
        while (true)
        {
            var r = await _ws.ReceiveAsync(buffer, ct).ConfigureAwait(false);
            if (r.MessageType == WebSocketMessageType.Close) return null;
            if (r.MessageType != WebSocketMessageType.Text) return null;
            ms.Write(buffer, 0, r.Count);
            if (ms.Length > MaxMessageBytes) return null;
            if (r.EndOfMessage) break;
        }
        try { return JsonNode.Parse(ms.ToArray()) as JsonObject; }
        catch (JsonException) { return null; }
    }
}
