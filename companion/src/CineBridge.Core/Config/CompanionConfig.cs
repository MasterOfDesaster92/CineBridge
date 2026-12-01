using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Serialization;
using CineBridge.Core.Protocol;

namespace CineBridge.Core.Config;

/// <summary>Inhalt von <c>%APPDATA%\CineBridge\config.json</c> (Feldnamen in snake_case).</summary>
public sealed class CompanionConfig
{
    /// <summary>Stabile GUID, wird beim ersten Start erzeugt und danach nie geändert.</summary>
    public string CompanionId { get; set; } = "";

    /// <summary>TCP-Port des WebSocket-Servers (0 = beliebig, nur für Tests).</summary>
    public int Port { get; set; } = ProtocolConstants.DefaultPort;

    /// <summary>Adresse, an die gebunden wird (Standard: alle Schnittstellen).</summary>
    public string Bind { get; set; } = "0.0.0.0";

    /// <summary>Gemeinsames Geheimnis für HA; wird beim ersten Start zufällig erzeugt.</summary>
    public string Token { get; set; } = "";

    /// <summary>Name der Named Pipe für das Add-on.</summary>
    public string PipeName { get; set; } = ProtocolConstants.DefaultPipeName;

    /// <summary>madVR-Profilgruppe, die an HA gemeldet wird (Pfad oder letzter Pfadteil). Leer = alle.</summary>
    public string MadvrProfileGroup { get; set; } = "";

    /// <summary>
    /// Nur Parameter dieser ReShade-Kategorien an HA melden. Leer = alle
    /// (HA entscheidet selbst, welche Entitäten standardmäßig aktiv sind).
    /// </summary>
    public List<string> CategoryFilter { get; set; } = new();

    /// <summary>Nur Parameter und Techniken dieser Effektdateien an HA melden. Leer = alle.</summary>
    public List<string> EffectFilter { get; set; } = new();

    public int MpcHcWebPort { get; set; } = 13579;
    public string MpcHcProcess { get; set; } = "mpc-hc64";
    public bool MdnsEnabled { get; set; } = true;

    /// <summary>
    /// IPv4-Adressen, die per mDNS angekündigt werden (z. B. <c>["192.168.178.85"]</c>). Leer = automatisch:
    /// nur die Adresse(n) der Schnittstelle mit Standard-Gateway, damit HA keine Adresse eines
    /// Nebennetzes ohne Route übernimmt.
    /// </summary>
    public List<string> AdvertiseAddresses { get; set; } = new();

    [JsonIgnore]
    public bool NeedsSave { get; set; }
}

public static class ConfigStore
{
    private static readonly JsonSerializerOptions Options = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.SnakeCaseLower,
        WriteIndented = true,
        ReadCommentHandling = JsonCommentHandling.Skip,
        AllowTrailingCommas = true,
    };

    public static string DefaultDirectory =>
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "CineBridge");

    public static string DefaultPath => Path.Combine(DefaultDirectory, "config.json");

    /// <summary>Lädt die Konfiguration; fehlende Datei, Token oder ID werden erzeugt und gespeichert.</summary>
    public static CompanionConfig LoadOrCreate(string path)
    {
        CompanionConfig cfg;
        if (File.Exists(path))
            cfg = JsonSerializer.Deserialize<CompanionConfig>(File.ReadAllText(path), Options) ?? new CompanionConfig();
        else
            cfg = new CompanionConfig { NeedsSave = true };

        if (string.IsNullOrWhiteSpace(cfg.CompanionId)) { cfg.CompanionId = Guid.NewGuid().ToString(); cfg.NeedsSave = true; }
        if (string.IsNullOrWhiteSpace(cfg.Token)) { cfg.Token = GenerateToken(); cfg.NeedsSave = true; }
        if (cfg.NeedsSave) { Save(path, cfg); cfg.NeedsSave = false; }
        return cfg;
    }

    public static void Save(string path, CompanionConfig cfg)
    {
        var dir = Path.GetDirectoryName(path);
        if (!string.IsNullOrEmpty(dir)) Directory.CreateDirectory(dir);
        var tmp = path + ".tmp";
        File.WriteAllText(tmp, JsonSerializer.Serialize(cfg, Options));
        File.Move(tmp, path, overwrite: true);
    }

    public static string GenerateToken() =>
        Convert.ToBase64String(RandomNumberGenerator.GetBytes(24)).Replace('+', '-').Replace('/', '_').TrimEnd('=');
}
