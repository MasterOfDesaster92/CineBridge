using System.Net.Http;
using CineBridge.Core.Config;
using CineBridge.Core.Input;
using CineBridge.Core.Net;
using CineBridge.Core.Pipe;
using CineBridge.Core.Protocol;
using CineBridge.Core.Sources;
using CineBridge.Core.State;
using CineBridge.Core.Ws;
using Microsoft.Extensions.Logging;

namespace CineBridge.Core;

/// <summary>Setzt alle Bausteine des Companions zusammen (ohne Oberfläche; Tray-App und Tests nutzen diese Klasse).</summary>
public sealed class CompanionHost : IAsyncDisposable
{
    private readonly CompanionConfig _cfg;
    private readonly ILoggerFactory _logs;
    private readonly ILogger _log;
    private readonly IDisplayInfoProvider? _display;
    private readonly IKeySender _keys;
    private readonly Func<bool>? _isPlayerRunning;
    private readonly CancellationTokenSource _cts = new();
    private readonly List<Task> _tasks = new();
    private readonly HttpClient _http = new();
    private WebSocketServer? _ws;

    public CompanionHost(CompanionConfig cfg, ILoggerFactory logs, IDisplayInfoProvider? display = null,
        IKeySender? keys = null, Func<bool>? isPlayerRunning = null)
    {
        _cfg = cfg; _logs = logs; _log = logs.CreateLogger("Companion");
        _display = display; _keys = keys ?? new NoKeySender(); _isPlayerRunning = isPlayerRunning;
        Store = new StateStore();
        Bridge = new AddonBridge(Store, cfg, logs.CreateLogger("Addon"));
    }

    public StateStore Store { get; }
    public AddonBridge Bridge { get; }
    public int Port => _ws?.Port ?? _cfg.Port;

    public async Task StartAsync()
    {
        _log.LogInformation("CineBridge Companion {Version} startet (Protokoll {Proto})", CompanionInfo.Version, ProtocolConstants.Version);
        var router = new CommandRouter(Bridge, Store, _keys);
        _ws = new WebSocketServer(_cfg, Store, router, _logs);
        await _ws.StartAsync(_cts.Token).ConfigureAwait(false); // schlägt bei belegtem Port fehl → Aufrufer meldet es

        var ct = _cts.Token;
        _tasks.Add(Supervise("Pipe-Server", new PipeServer(_cfg.PipeName, Bridge, _logs.CreateLogger("Pipe")).RunAsync, ct));
        _tasks.Add(Supervise("Player-Abfrage",
            new PlayerPoller(Store, _cfg.MpcHcProcess, _cfg.MpcHcWebPort, _http, _logs.CreateLogger("Player"), _isPlayerRunning).RunAsync, ct));
        if (_display is not null)
            _tasks.Add(Supervise("Anzeige-Abfrage", new DisplayPoller(Store, _display, _logs.CreateLogger("Display")).RunAsync, ct));
        if (_cfg.MdnsEnabled)
            _tasks.Add(Supervise("mDNS", new MdnsAdvertiser(BuildMdnsInfo, _logs.CreateLogger("mDNS"), _cfg.AdvertiseAddresses).RunAsync, ct));
    }

    private MdnsServiceInfo BuildMdnsInfo() => new(
        $"CineBridge-{Environment.MachineName}", ProtocolConstants.ServiceType, Environment.MachineName, Port,
        MdnsAdvertiser.LocalIPv4Addresses(_cfg.AdvertiseAddresses),
        new[] { $"id={_cfg.CompanionId}", $"version={CompanionInfo.Version}", $"protocol={ProtocolConstants.Version}", "path=/ws" });

    /// <summary>Startet eine Hintergrundaufgabe neu, falls sie unerwartet endet oder abstürzt.</summary>
    private Task Supervise(string name, Func<CancellationToken, Task> run, CancellationToken ct) => Task.Run(async () =>
    {
        while (!ct.IsCancellationRequested)
        {
            try { await run(ct).ConfigureAwait(false); if (ct.IsCancellationRequested) return; _log.LogWarning("{Name} beendet, Neustart", name); }
            catch (OperationCanceledException) { return; }
            catch (Exception ex) { _log.LogError(ex, "{Name} abgestürzt, Neustart in 2 s", name); }
            try { await Task.Delay(2000, ct).ConfigureAwait(false); } catch (OperationCanceledException) { return; }
        }
    }, ct);

    public async ValueTask DisposeAsync()
    {
        _cts.Cancel();
        if (_ws is not null) await _ws.DisposeAsync().ConfigureAwait(false);
        try { await Task.WhenAll(_tasks).WaitAsync(TimeSpan.FromSeconds(3)).ConfigureAwait(false); } catch { }
        _http.Dispose();
        _cts.Dispose();
        _log.LogInformation("Companion beendet");
    }
}
