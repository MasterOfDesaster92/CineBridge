// CineBridge spike C: talk madVR's local network protocol (developers\net-protocol.txt).
// Read-only: sends "hello", optionally "confirm", and "GetSettings". Never sends SetSettings.
using System.Buffers.Binary;
using System.Diagnostics;
using System.Net.Sockets;
using System.Text;

int[] ports = args.Length > 2 ? args[2].Split(',').Select(int.Parse).ToArray() : new[] { 37612, 43219, 47815 };
string outDir = args.Length > 0 ? args[0] : ".";
int seconds = args.Length > 1 ? int.Parse(args[1]) : 8;

foreach (var port in ports)
{
    Console.WriteLine($"===== 127.0.0.1:{port} =====");
    try { Probe(port); }
    catch (Exception e) { Console.WriteLine($"error: {e.GetType().Name}: {e.Message}"); }
}

void Probe(int port)
{
    using var tcp = new TcpClient();
    if (!tcp.ConnectAsync("127.0.0.1", port).Wait(1500)) { Console.WriteLine("connect timeout"); return; }
    Console.WriteLine("connected");
    var s = tcp.GetStream();
    uint myPid = (uint)Environment.ProcessId;
    long myModule = 0x400000;
    uint commandNo = 0;

    void Send(string component, long instance, string command, byte[] pars)
    {
        var ms = new MemoryStream();
        var w = new BinaryWriter(ms);
        w.Write(myPid); w.Write(myModule); w.Write(++commandNo);
        var c = Encoding.ASCII.GetBytes(component); w.Write(c.Length); w.Write(c);
        w.Write(instance);
        var cm = Encoding.ASCII.GetBytes(command); w.Write(cm.Length); w.Write(cm);
        w.Write(pars.Length); w.Write(pars);
        var data = ms.ToArray();
        var head = new byte[12];
        BinaryPrimitives.WriteUInt32LittleEndian(head, 0x2E64616D);
        BinaryPrimitives.WriteInt32LittleEndian(head.AsSpan(4), data.Length);
        BinaryPrimitives.WriteUInt32LittleEndian(head.AsSpan(8), Crc32(head.AsSpan(0, 8)));
        s.Write(head); s.Write(data); s.Flush();
        Console.WriteLine($"-> #{commandNo} component='{component}' instance=0x{instance:X} command='{command}' params={pars.Length} bytes");
    }

    var hello = string.Join('\t', "computerName=" + Environment.MachineName, "userName=spike", "os=Windows",
        "exeFile=" + Environment.ProcessPath, "exeVersion=0.0.0.1", "exeDescr=CineBridge spike");
    Send("", 0, "hello", Encoding.Unicode.GetBytes(hello));

    var sw = Stopwatch.StartNew();
    long madvrInstance = 0;
    uint peerPid = 0, getSettingsNo = 0;
    bool confirmSent = false, confirmed = false, asked = false;
    s.ReadTimeout = 500;
    var buffer = new List<byte>();
    var chunk = new byte[65536];

    while (sw.Elapsed.TotalSeconds < seconds)
    {
        try
        {
            int n = s.Read(chunk, 0, chunk.Length);
            if (n == 0) { Console.WriteLine("connection closed by peer"); break; }
            buffer.AddRange(chunk.AsSpan(0, n).ToArray());
        }
        catch (IOException) { }

        while (buffer.Count >= 12)
        {
            var head = buffer.GetRange(0, 12).ToArray();
            uint magic = BinaryPrimitives.ReadUInt32LittleEndian(head);
            int len = BinaryPrimitives.ReadInt32LittleEndian(head.AsSpan(4));
            uint crc = BinaryPrimitives.ReadUInt32LittleEndian(head.AsSpan(8));
            if (magic != 0x2E64616D) { Console.WriteLine($"bad magic 0x{magic:X8}: {Convert.ToHexString(head)}"); return; }
            if (buffer.Count < 12 + len) break;
            var data = buffer.GetRange(12, len).ToArray();
            buffer.RemoveRange(0, 12 + len);

            var r = new BinaryReader(new MemoryStream(data));
            uint pid = r.ReadUInt32(); long module = r.ReadInt64(); uint no = r.ReadUInt32();
            string component = Encoding.ASCII.GetString(r.ReadBytes(r.ReadInt32()));
            long instance = r.ReadInt64();
            string command = Encoding.ASCII.GetString(r.ReadBytes(r.ReadInt32()));
            var pars = r.ReadBytes(r.ReadInt32());
            peerPid = pid;
            Console.WriteLine($"<- #{no} pid={pid} component='{component}' instance=0x{instance:X} command='{command}' params={pars.Length} bytes (crcOk={crc == Crc32(head.AsSpan(0, 8))})");

            if (command == "hello")
            {
                foreach (var prop in Encoding.Unicode.GetString(pars).Split('\t'))
                    Console.WriteLine("     " + (prop.StartsWith("exeIcon=") ? $"exeIcon=<{prop.Length} chars>" : prop));
                if (component.Equals("madVR", StringComparison.OrdinalIgnoreCase)) madvrInstance = instance;
                // the side with the higher process id (same IP) is master and confirms
                if (!confirmSent && myPid > pid) { Send("", 0, "confirm", Array.Empty<byte>()); confirmSent = true; confirmed = true; }
            }
            else if (command == "confirm") confirmed = true;
            else if (command == "reply")
            {
                Console.WriteLine($"     reply to #{no} (GetSettings was #{getSettingsNo})");
                if (pars.Length > 64)
                {
                    var path = Path.Combine(outDir, $"getsettings-{port}.bin");
                    File.WriteAllBytes(path, pars);
                    Console.WriteLine($"     saved {pars.Length} bytes to {path}; first bytes {Convert.ToHexString(pars.AsSpan(0, 32))}");
                }
                else Console.WriteLine("     " + Convert.ToHexString(pars));
            }
            else if (pars.Length <= 200) Console.WriteLine($"     hex={Convert.ToHexString(pars)}");
        }

        if (!asked && confirmed && (madvrInstance != 0 || sw.Elapsed.TotalSeconds > 2))
        {
            Send("madVR", madvrInstance, "GetSettings", Array.Empty<byte>());
            getSettingsNo = commandNo;
            asked = true;
        }
    }
    Console.WriteLine($"done: peerPid={peerPid} myPid={myPid} confirmed={confirmed} madVRinstance=0x{madvrInstance:X} askedGetSettings={asked}");
    if (confirmed) Send("", 0, "bye", Array.Empty<byte>());
}

static uint Crc32(ReadOnlySpan<byte> data)
{
    uint crc = 0xFFFFFFFF;
    foreach (var b in data)
    {
        crc ^= b;
        for (int i = 0; i < 8; i++) crc = (crc & 1) != 0 ? (crc >> 1) ^ 0xEDB88320 : crc >> 1;
    }
    return ~crc;
}
