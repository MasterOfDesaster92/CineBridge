using System.Diagnostics;
using System.Runtime.InteropServices;
using CineBridge.Core.Input;
using CineBridge.Core.Protocol;

namespace CineBridge.Companion;

/// <summary>Notfall-Dienst <c>send_key</c>: SendInput nur, wenn MPC-HC den Fokus hat (Spike D).</summary>
internal sealed class WindowsKeySender(string processName) : IKeySender
{
    [StructLayout(LayoutKind.Sequential)]
    private struct MOUSEINPUT { public int dx, dy; public uint mouseData, flags, time; public IntPtr extra; }
    [StructLayout(LayoutKind.Sequential)]
    private struct KEYBDINPUT { public ushort vk, scan; public uint flags, time; public IntPtr extra; }
    [StructLayout(LayoutKind.Explicit)]
    private struct InputUnion { [FieldOffset(0)] public MOUSEINPUT mi; [FieldOffset(0)] public KEYBDINPUT ki; }
    [StructLayout(LayoutKind.Sequential)] private struct INPUT { public uint type; public InputUnion u; }

    [DllImport("user32.dll")] private static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll", SetLastError = true)] private static extern uint SendInput(uint n, INPUT[] inputs, int size);

    private const uint KeyUp = 0x2;

    public string? Send(KeyChord c)
    {
        try
        {
            GetWindowThreadProcessId(GetForegroundWindow(), out var pid);
            if (pid == 0) return ProtocolConstants.Errors.NotFocused;
            using var proc = Process.GetProcessById((int)pid);
            if (!proc.ProcessName.Equals(processName, StringComparison.OrdinalIgnoreCase)) return ProtocolConstants.Errors.NotFocused;

            var mods = new List<ushort>();
            if (c.Ctrl) mods.Add(0x11);
            if (c.Alt) mods.Add(0x12);
            if (c.Shift) mods.Add(0x10);
            if (c.Win) mods.Add(0x5B);
            var seq = new List<INPUT>();
            foreach (var m in mods) seq.Add(Key(m, false));
            seq.Add(Key((ushort)c.VirtualKey, false));
            seq.Add(Key((ushort)c.VirtualKey, true));
            for (var i = mods.Count - 1; i >= 0; i--) seq.Add(Key(mods[i], true));
            var arr = seq.ToArray();
            return SendInput((uint)arr.Length, arr, Marshal.SizeOf<INPUT>()) == arr.Length ? null : ProtocolConstants.Errors.Failed;
        }
        catch { return ProtocolConstants.Errors.Failed; }
    }

    private static INPUT Key(ushort vk, bool up) => new()
    {
        type = 1, // INPUT_KEYBOARD
        u = new InputUnion { ki = new KEYBDINPUT { vk = vk, flags = up ? KeyUp : 0 } },
    };
}
