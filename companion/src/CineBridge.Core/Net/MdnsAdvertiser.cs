using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using Microsoft.Extensions.Logging;

namespace CineBridge.Core.Net;

/// <summary>
/// Kündigt <c>_cinebridge._tcp.local.</c> per mDNS an und beantwortet Anfragen. Fehler (z. B. belegter Port 5353)
/// sind nicht kritisch: HA kann den Companion dann weiterhin manuell konfigurieren.
/// </summary>
public sealed class MdnsAdvertiser
{
    private static readonly IPAddress Group = IPAddress.Parse("224.0.0.251");
    private const int MdnsPort = 5353;

    private readonly Func<MdnsServiceInfo> _info;
    private readonly ILogger _log;
    private readonly IReadOnlyList<string> _overrides;
    private Socket? _socket;
    private DateTime _lastReply = DateTime.MinValue;

    public MdnsAdvertiser(Func<MdnsServiceInfo> info, ILogger log, IReadOnlyList<string>? advertiseAddresses = null)
    { _info = info; _log = log; _overrides = advertiseAddresses ?? Array.Empty<string>(); }

    /// <summary>
    /// Wählt die anzukündigenden Adressen. Vorrang hat die Konfiguration (<paramref name="overrides"/>); sonst
    /// nur Schnittstellen mit Standard-Gateway; gibt es keine, alle (bisheriges Verhalten).
    /// </summary>
    public static IReadOnlyList<IPAddress> SelectAdvertised(
        IEnumerable<(IPAddress Address, bool HasDefaultGateway)> candidates, IEnumerable<string>? overrides)
    {
        var list = candidates.ToList();
        var configured = (overrides ?? Enumerable.Empty<string>())
            .Select(a => IPAddress.TryParse(a?.Trim(), out var ip) && ip.AddressFamily == AddressFamily.InterNetwork ? ip : null)
            .Where(ip => ip is not null).Select(ip => ip!).Distinct().ToList();
        if (configured.Count > 0) return configured;
        var routed = list.Where(c => c.HasDefaultGateway).Select(c => c.Address).ToList();
        return routed.Count > 0 ? routed : list.Select(c => c.Address).ToList();
    }

    public static IReadOnlyList<IPAddress> LocalIPv4Addresses(IEnumerable<string>? overrides = null) =>
        SelectAdvertised(
            NetworkInterface.GetAllNetworkInterfaces()
                .Where(n => n.OperationalStatus == OperationalStatus.Up && n.NetworkInterfaceType != NetworkInterfaceType.Loopback)
                .SelectMany(n =>
                {
                    var props = n.GetIPProperties();
                    var gateway = props.GatewayAddresses.Any(g =>
                        g.Address.AddressFamily == AddressFamily.InterNetwork && !g.Address.Equals(IPAddress.Any));
                    return props.UnicastAddresses.Select(a => (a.Address, gateway));
                })
                .Where(t => t.Address.AddressFamily == AddressFamily.InterNetwork && !t.Address.ToString().StartsWith("169.254.")),
            overrides);

    public async Task RunAsync(CancellationToken ct)
    {
        try
        {
            _socket = new Socket(AddressFamily.InterNetwork, SocketType.Dgram, ProtocolType.Udp);
            _socket.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.ReuseAddress, true);
            _socket.Bind(new IPEndPoint(IPAddress.Any, MdnsPort));
            foreach (var addr in LocalIPv4Addresses(_overrides))
            {
                try { _socket.SetSocketOption(SocketOptionLevel.IP, SocketOptionName.AddMembership, new MulticastOption(Group, addr)); }
                catch (SocketException) { /* Schnittstelle ohne Multicast */ }
            }
            _socket.SetSocketOption(SocketOptionLevel.IP, SocketOptionName.MulticastTimeToLive, 255);
            _socket.SetSocketOption(SocketOptionLevel.IP, SocketOptionName.MulticastLoopback, true);
        }
        catch (Exception ex)
        {
            _log.LogWarning(ex, "mDNS nicht verfügbar – Companion muss in HA manuell eingetragen werden");
            return;
        }

        _log.LogInformation("mDNS-Ankündigung: {Name} mit {Addresses}", _info().InstanceFqdn,
            string.Join(", ", LocalIPv4Addresses(_overrides)));
        var announce = Task.Run(() => AnnounceLoopAsync(ct), ct);
        var buffer = new byte[9000];
        try
        {
            while (!ct.IsCancellationRequested)
            {
                var r = await _socket.ReceiveFromAsync(buffer, SocketFlags.None, new IPEndPoint(IPAddress.Any, 0), ct).ConfigureAwait(false);
                var svc = _info();
                var qs = MdnsPacket.ParseQuestions(buffer, r.ReceivedBytes);
                if (qs.Any(q => MdnsPacket.Matches(svc, q)) && DateTime.UtcNow - _lastReply > TimeSpan.FromSeconds(1))
                {
                    _lastReply = DateTime.UtcNow;
                    Send(MdnsPacket.BuildResponse(svc, 120));
                }
            }
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) { _log.LogWarning(ex, "mDNS-Empfang beendet"); }
        finally
        {
            try { Send(MdnsPacket.BuildResponse(_info(), 0)); } catch { } // Goodbye
            _socket.Dispose();
            try { await announce.ConfigureAwait(false); } catch { }
        }
    }

    private async Task AnnounceLoopAsync(CancellationToken ct)
    {
        try
        {
            foreach (var delay in new[] { 0, 1, 2, 4 })
            {
                await Task.Delay(TimeSpan.FromSeconds(delay), ct).ConfigureAwait(false);
                Send(MdnsPacket.BuildResponse(_info(), 120));
            }
            while (!ct.IsCancellationRequested)
            {
                await Task.Delay(TimeSpan.FromMinutes(1), ct).ConfigureAwait(false);
                Send(MdnsPacket.BuildResponse(_info(), 120));
            }
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) { _log.LogDebug(ex, "mDNS-Ankündigung beendet"); }
    }

    private void Send(byte[] packet)
    {
        var s = _socket;
        if (s is null) return;
        var target = new IPEndPoint(Group, MdnsPort);
        foreach (var addr in LocalIPv4Addresses(_overrides).DefaultIfEmpty(IPAddress.Any))
        {
            try
            {
                s.SetSocketOption(SocketOptionLevel.IP, SocketOptionName.MulticastInterface, addr.GetAddressBytes());
                s.SendTo(packet, target);
            }
            catch (Exception ex) when (ex is SocketException or ObjectDisposedException) { }
        }
    }
}
