using System.IO.Pipes;
using System.Text;
using System.Text.Json.Nodes;
using Microsoft.Extensions.Logging;

namespace CineBridge.Core.Pipe;

/// <summary>
/// Named-Pipe-Server für das Add-on (JSON-Zeilen). Es wartet immer eine freie Instanz; sobald ein Client
/// <c>hello</c> sendet, ersetzt er einen eventuell noch aktiven (siehe <see cref="AddonBridge"/>).
/// </summary>
public sealed class PipeServer
{
    private const int MaxLineBytes = 16 * 1024 * 1024;

    private readonly string _name;
    private readonly AddonBridge _bridge;
    private readonly ILogger _log;

    public PipeServer(string name, AddonBridge bridge, ILogger log)
    {
        _name = name; _bridge = bridge; _log = log;
    }

    public async Task RunAsync(CancellationToken ct)
    {
        _log.LogInformation("Pipe-Server lauscht auf \\\\.\\pipe\\{Name}", _name);
        while (!ct.IsCancellationRequested)
        {
            NamedPipeServerStream? server = null;
            try
            {
                server = new NamedPipeServerStream(_name, PipeDirection.InOut,
                    NamedPipeServerStream.MaxAllowedServerInstances, PipeTransmissionMode.Byte,
                    PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
                await server.WaitForConnectionAsync(ct).ConfigureAwait(false);
                var s = server;
                server = null;
                _ = Task.Run(() => HandleClientAsync(s, ct), ct);
            }
            catch (OperationCanceledException) { server?.Dispose(); return; }
            catch (Exception ex)
            {
                server?.Dispose();
                _log.LogError(ex, "Pipe-Server-Fehler, neuer Versuch in 1 s");
                try { await Task.Delay(1000, ct).ConfigureAwait(false); } catch (OperationCanceledException) { return; }
            }
        }
    }

    private async Task HandleClientAsync(NamedPipeServerStream stream, CancellationToken ct)
    {
        var session = new AddonSession(stream);
        _log.LogDebug("Pipe-Client verbunden");
        try
        {
            using var linked = CancellationTokenSource.CreateLinkedTokenSource(ct, session.Token);
            using var reader = new StreamReader(stream, new UTF8Encoding(false), false, 64 * 1024, leaveOpen: true);
            while (!linked.IsCancellationRequested)
            {
                var line = await reader.ReadLineAsync(linked.Token).ConfigureAwait(false);
                if (line is null) break;
                if (line.Length > MaxLineBytes) { _log.LogError("Pipe-Zeile zu lang, Verbindung wird getrennt"); break; }
                if (line.Length == 0) continue;
                try
                {
                    if (JsonNode.Parse(line) is JsonObject msg) _bridge.HandleMessage(session, msg);
                }
                catch (System.Text.Json.JsonException ex)
                {
                    _log.LogWarning("Ungültiges JSON vom Add-on ignoriert: {Message}", ex.Message);
                }
                catch (Exception ex)
                {
                    _log.LogError(ex, "Fehler bei der Verarbeitung einer Add-on-Nachricht");
                }
            }
        }
        catch (OperationCanceledException) { }
        catch (IOException) { }
        catch (Exception ex) { _log.LogError(ex, "Pipe-Verbindung abgebrochen"); }
        finally { _bridge.Detach(session); }
    }
}
