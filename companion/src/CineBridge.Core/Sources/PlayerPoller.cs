using System.Diagnostics;
using System.Globalization;
using System.Net;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using CineBridge.Core.State;
using Microsoft.Extensions.Logging;

namespace CineBridge.Core.Sources;

/// <summary>Momentaufnahme des Players (<c>player</c> im Zustand).</summary>
public sealed record PlayerInfo(bool Running, string State, string File, double Position, double Duration)
{
    public static readonly PlayerInfo NotRunning = new(false, "stopped", "", 0, 0);

    public JsonObject ToJson() => new()
    {
        ["running"] = Running, ["state"] = State, ["file"] = File,
        ["position"] = Math.Round(Position, 1), ["duration"] = Math.Round(Duration, 1),
    };
}

/// <summary>Parser für die MPC-HC-Seite <c>/variables.html</c>.</summary>
public static partial class MpcHcVariables
{
    [GeneratedRegex("<p id=\"(?<k>[A-Za-z]+)\">(?<v>.*?)</p>", RegexOptions.Singleline)]
    private static partial Regex Paragraph();

    public static PlayerInfo Parse(string html)
    {
        var vars = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (Match m in Paragraph().Matches(html))
            vars[m.Groups["k"].Value] = WebUtility.HtmlDecode(m.Groups["v"].Value).Trim();

        // Zuerst die Zahl: "statestring" ist übersetzt (deutsches MPC-HC meldet "Wiedergabe").
        string state = "stopped";
        if (vars.TryGetValue("state", out var sc))
            state = sc switch { "2" => "playing", "1" => "paused", _ => "stopped" };
        else if (vars.TryGetValue("statestring", out var ss))
            state = ss.ToLowerInvariant() switch { "playing" => "playing", "paused" => "paused", _ => "stopped" };

        var file = vars.GetValueOrDefault("filepath") ?? vars.GetValueOrDefault("file") ?? "";
        return new PlayerInfo(true, state, file, Ms(vars, "position"), Ms(vars, "duration"));
    }

    private static double Ms(Dictionary<string, string> v, string key) =>
        v.TryGetValue(key, out var s) && double.TryParse(s, NumberStyles.Float, CultureInfo.InvariantCulture, out var ms) ? ms / 1000.0 : 0;
}

/// <summary>
/// Fragt Prozess und MPC-HC-Web-Interface ab. Reine Positionsänderungen werden gedrosselt, damit HA nicht
/// jede Sekunde einen Patch bekommt.
/// </summary>
public sealed class PlayerPoller
{
    private readonly StateStore _store;
    private readonly string _processName;
    private readonly Uri _variablesUri;
    private readonly HttpClient _http;
    private readonly Func<bool> _isRunning;
    private readonly ILogger _log;
    private readonly TimeSpan _interval;
    private readonly TimeSpan _positionInterval;
    private PlayerInfo? _published;
    private DateTime _publishedAt;
    private bool _webWarned;

    public PlayerPoller(StateStore store, string processName, int webPort, HttpClient http, ILogger log,
        Func<bool>? isRunning = null, TimeSpan? interval = null, TimeSpan? positionInterval = null)
    {
        _store = store; _processName = processName; _http = http; _log = log;
        _variablesUri = new Uri($"http://127.0.0.1:{webPort}/variables.html");
        _isRunning = isRunning ?? DefaultIsRunning;
        _interval = interval ?? TimeSpan.FromSeconds(1);
        _positionInterval = positionInterval ?? TimeSpan.FromSeconds(5);
    }

    private bool DefaultIsRunning()
    {
        var procs = Process.GetProcessesByName(_processName);
        try { return procs.Length > 0; }
        finally { foreach (var p in procs) p.Dispose(); }
    }

    public async Task RunAsync(CancellationToken ct)
    {
        while (!ct.IsCancellationRequested)
        {
            try { await PollOnceAsync(ct).ConfigureAwait(false); }
            catch (OperationCanceledException) { return; }
            catch (Exception ex) { _log.LogWarning(ex, "Player-Abfrage fehlgeschlagen"); }
            try { await Task.Delay(_interval, ct).ConfigureAwait(false); } catch (OperationCanceledException) { return; }
        }
    }

    public async Task PollOnceAsync(CancellationToken ct)
    {
        PlayerInfo info;
        if (!_isRunning()) { info = PlayerInfo.NotRunning; _webWarned = false; }
        else
        {
            try
            {
                using var cts = CancellationTokenSource.CreateLinkedTokenSource(ct);
                cts.CancelAfter(TimeSpan.FromSeconds(2));
                var html = await _http.GetStringAsync(_variablesUri, cts.Token).ConfigureAwait(false);
                info = MpcHcVariables.Parse(html);
                _webWarned = false;
            }
            catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException && !ct.IsCancellationRequested)
            {
                if (!_webWarned) _log.LogWarning("MPC-HC-Web-Interface unter {Uri} nicht erreichbar (in MPC-HC aktivieren?)", _variablesUri);
                _webWarned = true;
                info = new PlayerInfo(true, "stopped", "", 0, 0);
            }
        }
        Publish(info);
    }

    private void Publish(PlayerInfo info)
    {
        var now = DateTime.UtcNow;
        if (_published is { } p && p.Running == info.Running && p.State == info.State && p.File == info.File &&
            Math.Abs(p.Duration - info.Duration) < 0.5)
        {
            // Nur die Position hat sich geändert: gedrosselt melden (Sprünge > 3 s sofort, z. B. Spulen)
            var moved = Math.Abs(p.Position - info.Position);
            var expected = info.State == "playing" ? (now - _publishedAt).TotalSeconds : 0;
            if (Math.Abs(moved - expected) < 3 && now - _publishedAt < _positionInterval) return;
            if (moved < 0.5 && info.State != "playing") return;
        }
        _published = info; _publishedAt = now;
        _store.Apply(new PatchOp("player", info.ToJson()));
    }
}
