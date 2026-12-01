using System.Diagnostics;
using System.Runtime.InteropServices;
using CineBridge.Core;
using CineBridge.Core.Config;
using CineBridge.Core.Logging;
using Microsoft.Extensions.Logging;

namespace CineBridge.Companion;

internal static class Program
{
    private const int CmdCopyToken = 1, CmdCopyAddress = 2, CmdOpenConfig = 3, CmdOpenLog = 4, CmdExit = 5;

    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int MessageBoxW(IntPtr h, string text, string caption, uint type);
    [DllImport("user32.dll")] private static extern bool OpenClipboard(IntPtr h);
    [DllImport("user32.dll")] private static extern bool CloseClipboard();
    [DllImport("user32.dll")] private static extern bool EmptyClipboard();
    [DllImport("user32.dll")] private static extern IntPtr SetClipboardData(uint fmt, IntPtr mem);
    [DllImport("kernel32.dll")] private static extern IntPtr GlobalAlloc(uint flags, UIntPtr bytes);
    [DllImport("kernel32.dll")] private static extern IntPtr GlobalLock(IntPtr h);
    [DllImport("kernel32.dll")] private static extern bool GlobalUnlock(IntPtr h);

    [STAThread]
    private static int Main(string[] args)
    {
        // Optionen: --config <Pfad>
        var cfgPath = ConfigStore.DefaultPath;
        for (var i = 0; i < args.Length - 1; i++) if (args[i] == "--config") cfgPath = args[i + 1];
        var dir = Path.GetDirectoryName(cfgPath)!;
        var logPath = Path.Combine(dir, "companion.log");

        using var mutex = new Mutex(true, @"Local\CineBridgeCompanion", out var first);
        if (!first) return 0; // läuft bereits

        using var logs = LoggerFactory.Create(b => b.AddProvider(new RollingFileLoggerProvider(logPath)));
        var log = logs.CreateLogger("Program");
        AppDomain.CurrentDomain.UnhandledException += (_, e) =>
        {
            log.LogCritical(e.ExceptionObject as Exception, "Unbehandelte Ausnahme");
            Environment.Exit(1); // Aufgabenplanung startet den Companion neu
        };
        TaskScheduler.UnobservedTaskException += (_, e) => { log.LogError(e.Exception, "Unbeobachtete Task-Ausnahme"); e.SetObserved(); };

        CompanionHost host;
        CompanionConfig cfg;
        try
        {
            cfg = ConfigStore.LoadOrCreate(cfgPath);
            host = new CompanionHost(cfg, logs, new WindowsDisplayInfoProvider(), new WindowsKeySender(cfg.MpcHcProcess));
            host.StartAsync().GetAwaiter().GetResult();
        }
        catch (Exception ex)
        {
            log.LogCritical(ex, "Start fehlgeschlagen");
            MessageBoxW(IntPtr.Zero, $"CineBridge Companion konnte nicht starten:\n{ex.Message}\n\nDetails: {logPath}", "CineBridge", 0x10);
            return 1;
        }

        TrayIcon? tray = null;
        string Address() => $"ws://{Environment.MachineName}:{host.Port}/ws";
        tray = new TrayIcon(
            () => new TrayIcon.MenuItem[]
            {
                new(100, Status(host), false), new(0, ""),
                new(CmdCopyAddress, "Adresse kopieren (" + Address() + ")"),
                new(CmdCopyToken, "Token kopieren"),
                new(CmdOpenConfig, "Konfiguration öffnen"), new(CmdOpenLog, "Log öffnen"), new(0, ""),
                new(CmdExit, "Beenden"),
            },
            cmd =>
            {
                switch (cmd)
                {
                    case CmdCopyToken: CopyToClipboard(cfg.Token); tray!.Balloon("CineBridge", "Token in die Zwischenablage kopiert."); break;
                    case CmdCopyAddress: CopyToClipboard(Address()); break;
                    case CmdOpenConfig: Shell(cfgPath); break;
                    case CmdOpenLog: Shell(logPath); break;
                    case CmdExit: tray!.Quit(); break;
                }
            });

        using var timer = new Timer(_ => tray.SetTooltip(Status(host)), null, TimeSpan.FromSeconds(2), TimeSpan.FromSeconds(5));
        log.LogInformation("Konfiguration: {Path}", cfgPath);
        tray.Run(Status(host));

        host.DisposeAsync().AsTask().GetAwaiter().GetResult();
        return 0;
    }

    private static string Status(CompanionHost h) =>
        $"CineBridge – Add-on: {(h.Bridge.IsConnected ? "verbunden" : "getrennt")}, HA-Clients: {h.Store.SubscriberCount}";

    private static void Shell(string path)
    {
        try { Process.Start(new ProcessStartInfo(path) { UseShellExecute = true }); } catch { }
    }

    private static void CopyToClipboard(string text)
    {
        if (!OpenClipboard(IntPtr.Zero)) return;
        try
        {
            EmptyClipboard();
            var bytes = (text.Length + 1) * 2;
            var mem = GlobalAlloc(0x2, (UIntPtr)bytes); // GMEM_MOVEABLE
            var ptr = GlobalLock(mem);
            Marshal.Copy((text + "\0").ToCharArray(), 0, ptr, text.Length + 1);
            GlobalUnlock(mem);
            SetClipboardData(13, mem); // CF_UNICODETEXT
        }
        finally { CloseClipboard(); }
    }
}
