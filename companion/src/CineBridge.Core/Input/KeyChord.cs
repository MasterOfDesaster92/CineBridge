namespace CineBridge.Core.Input;

/// <summary>Tastenkombination wie <c>"ctrl+j"</c> (Notfall-Dienst <c>send_key</c>).</summary>
public sealed record KeyChord(bool Ctrl, bool Alt, bool Shift, bool Win, int VirtualKey)
{
    private static readonly Dictionary<string, int> Named = new(StringComparer.OrdinalIgnoreCase)
    {
        ["enter"] = 0x0D, ["return"] = 0x0D, ["space"] = 0x20, ["esc"] = 0x1B, ["escape"] = 0x1B, ["tab"] = 0x09,
        ["backspace"] = 0x08, ["delete"] = 0x2E, ["insert"] = 0x2D, ["home"] = 0x24, ["end"] = 0x23,
        ["pageup"] = 0x21, ["pagedown"] = 0x22, ["left"] = 0x25, ["up"] = 0x26, ["right"] = 0x27, ["down"] = 0x28,
    };

    public static bool TryParse(string? text, out KeyChord? chord)
    {
        chord = null;
        if (string.IsNullOrWhiteSpace(text)) return false;
        bool ctrl = false, alt = false, shift = false, win = false;
        int vk = 0;
        foreach (var raw in text.Split('+', StringSplitOptions.TrimEntries))
        {
            var p = raw.ToLowerInvariant();
            switch (p)
            {
                case "ctrl" or "strg" or "control": ctrl = true; continue;
                case "alt": alt = true; continue;
                case "shift": shift = true; continue;
                case "win" or "meta": win = true; continue;
            }
            if (vk != 0) return false; // nur eine Haupttaste
            if (p.Length == 1 && char.IsAsciiLetter(p[0])) vk = char.ToUpperInvariant(p[0]);
            else if (p.Length == 1 && char.IsAsciiDigit(p[0])) vk = p[0];
            else if (p.Length is 2 or 3 && p[0] == 'f' && int.TryParse(p[1..], out var f) && f is >= 1 and <= 24) vk = 0x70 + f - 1;
            else if (Named.TryGetValue(p, out var n)) vk = n;
            else return false;
        }
        if (vk == 0) return false;
        chord = new KeyChord(ctrl, alt, shift, win, vk);
        return true;
    }
}

/// <summary>Sendet Tasten an den Player; Windows-Implementierung liegt in der Tray-App.</summary>
public interface IKeySender
{
    /// <returns><c>null</c> bei Erfolg, sonst ein Fehlercode (<c>not_focused</c>, <c>failed</c>).</returns>
    string? Send(KeyChord chord);
}

public sealed class NoKeySender : IKeySender
{
    public string? Send(KeyChord chord) => Protocol.ProtocolConstants.Errors.Failed;
}
