using System.Text.Json.Nodes;
using CineBridge.Core.State;
using Microsoft.Extensions.Logging;

namespace CineBridge.Core.Sources;

public sealed record DisplayInfo(int Width, int Height, double RefreshRate, bool Hdr)
{
    public JsonObject ToJson() => new()
    {
        ["width"] = Width, ["height"] = Height, ["refresh_rate"] = Math.Round(RefreshRate, 3), ["hdr"] = Hdr,
    };
}

/// <summary>Quelle für den aktuellen Windows-Anzeigemodus (Windows-Implementierung in der Tray-App).</summary>
public interface IDisplayInfoProvider
{
    DisplayInfo? TryGet();
}

public sealed class DisplayPoller
{
    private readonly StateStore _store;
    private readonly IDisplayInfoProvider _provider;
    private readonly ILogger _log;
    private readonly TimeSpan _interval;

    public DisplayPoller(StateStore store, IDisplayInfoProvider provider, ILogger log, TimeSpan? interval = null)
    {
        _store = store; _provider = provider; _log = log; _interval = interval ?? TimeSpan.FromSeconds(2);
    }

    public async Task RunAsync(CancellationToken ct)
    {
        while (!ct.IsCancellationRequested)
        {
            try
            {
                if (_provider.TryGet() is { } info) _store.Apply(new PatchOp("display", info.ToJson()));
            }
            catch (Exception ex) { _log.LogWarning(ex, "Anzeige-Abfrage fehlgeschlagen"); }
            try { await Task.Delay(_interval, ct).ConfigureAwait(false); } catch (OperationCanceledException) { return; }
        }
    }
}
