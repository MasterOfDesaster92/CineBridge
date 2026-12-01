using System.Net;
using System.Text;

namespace CineBridge.Core.Net;

public sealed record MdnsServiceInfo(string Instance, string ServiceType, string Host, int Port,
    IReadOnlyList<IPAddress> Addresses, IReadOnlyList<string> Txt)
{
    public string InstanceFqdn => $"{Instance}.{ServiceType}";
    public string HostFqdn => $"{Host}.local.";
}

public readonly record struct MdnsQuestion(string Name, ushort Type);

/// <summary>Minimaler DNS-Paketbau/-Parser für die mDNS-Ankündigung (RFC 6762/6763).</summary>
public static class MdnsPacket
{
    public const ushort TypeA = 1, TypePtr = 12, TypeTxt = 16, TypeSrv = 33, TypeAny = 255;
    public const string MetaQuery = "_services._dns-sd._udp.local.";

    public static byte[] BuildResponse(MdnsServiceInfo svc, uint ttl)
    {
        var ms = new MemoryStream();
        var records = new List<byte[]>();

        records.Add(Record(MetaQuery, TypePtr, false, ttl, Name(svc.ServiceType)));
        records.Add(Record(svc.ServiceType, TypePtr, false, ttl, Name(svc.InstanceFqdn)));

        var srv = new MemoryStream();
        WriteU16(srv, 0); WriteU16(srv, 0); WriteU16(srv, (ushort)svc.Port);
        srv.Write(Name(svc.HostFqdn));
        records.Add(Record(svc.InstanceFqdn, TypeSrv, true, ttl, srv.ToArray()));

        var txt = new MemoryStream();
        foreach (var t in svc.Txt.DefaultIfEmpty(""))
        {
            var b = Encoding.UTF8.GetBytes(t);
            txt.WriteByte((byte)Math.Min(b.Length, 255));
            txt.Write(b, 0, Math.Min(b.Length, 255));
        }
        records.Add(Record(svc.InstanceFqdn, TypeTxt, true, ttl, txt.ToArray()));

        foreach (var a in svc.Addresses.Where(a => a.AddressFamily == System.Net.Sockets.AddressFamily.InterNetwork))
            records.Add(Record(svc.HostFqdn, TypeA, true, ttl, a.GetAddressBytes()));

        WriteU16(ms, 0); WriteU16(ms, 0x8400); WriteU16(ms, 0); WriteU16(ms, (ushort)records.Count); WriteU16(ms, 0); WriteU16(ms, 0);
        foreach (var r in records) ms.Write(r);
        return ms.ToArray();
    }

    /// <summary>Liest die Fragen eines Pakets; Antworten (QR-Bit) liefern eine leere Liste.</summary>
    public static IReadOnlyList<MdnsQuestion> ParseQuestions(byte[] data, int length)
    {
        var list = new List<MdnsQuestion>();
        try
        {
            if (length < 12 || (data[2] & 0x80) != 0) return list;
            int qd = (data[4] << 8) | data[5];
            var pos = 12;
            for (var i = 0; i < qd; i++)
            {
                var name = ReadName(data, length, ref pos);
                if (pos + 4 > length) break;
                var type = (ushort)((data[pos] << 8) | data[pos + 1]);
                pos += 4;
                list.Add(new MdnsQuestion(name, type));
            }
        }
        catch (IndexOutOfRangeException) { }
        catch (FormatException) { }
        return list;
    }

    public static bool Matches(MdnsServiceInfo svc, MdnsQuestion q)
    {
        bool Eq(string a, string b) => string.Equals(a, b, StringComparison.OrdinalIgnoreCase);
        var any = q.Type == TypeAny;
        if (Eq(q.Name, svc.ServiceType) && (any || q.Type == TypePtr)) return true;
        if (Eq(q.Name, MetaQuery) && (any || q.Type == TypePtr)) return true;
        if (Eq(q.Name, svc.InstanceFqdn) && (any || q.Type is TypeSrv or TypeTxt)) return true;
        if (Eq(q.Name, svc.HostFqdn) && (any || q.Type == TypeA)) return true;
        return false;
    }

    private static string ReadName(byte[] d, int len, ref int pos)
    {
        var sb = new StringBuilder();
        var p = pos;
        var jumped = false;
        for (var guard = 0; guard < 64; guard++)
        {
            if (p >= len) throw new FormatException();
            int l = d[p];
            if (l == 0) { p++; if (!jumped) pos = p; return sb.Length == 0 ? "." : sb.ToString(); }
            if ((l & 0xC0) == 0xC0)
            {
                var target = ((l & 0x3F) << 8) | d[p + 1];
                if (!jumped) pos = p + 2;
                jumped = true; p = target; continue;
            }
            sb.Append(Encoding.UTF8.GetString(d, p + 1, l)).Append('.');
            p += 1 + l;
        }
        throw new FormatException();
    }

    private static byte[] Record(string name, ushort type, bool cacheFlush, uint ttl, byte[] rdata)
    {
        var ms = new MemoryStream();
        ms.Write(Name(name));
        WriteU16(ms, type);
        WriteU16(ms, (ushort)(1 | (cacheFlush ? 0x8000 : 0)));
        WriteU16(ms, (ushort)(ttl >> 16)); WriteU16(ms, (ushort)(ttl & 0xFFFF));
        WriteU16(ms, (ushort)rdata.Length);
        ms.Write(rdata);
        return ms.ToArray();
    }

    internal static byte[] Name(string fqdn)
    {
        var ms = new MemoryStream();
        foreach (var label in fqdn.TrimEnd('.').Split('.', StringSplitOptions.RemoveEmptyEntries))
        {
            var b = Encoding.UTF8.GetBytes(label);
            ms.WriteByte((byte)b.Length); ms.Write(b);
        }
        ms.WriteByte(0);
        return ms.ToArray();
    }

    private static void WriteU16(Stream s, ushort v) { s.WriteByte((byte)(v >> 8)); s.WriteByte((byte)v); }
}
