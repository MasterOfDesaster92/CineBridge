using System.Runtime.InteropServices;

namespace CineBridge.Companion;

/// <summary>
/// Tray-Symbol per reinem Win32 (verstecktes Nachrichtenfenster, Shell_NotifyIcon, Kontextmenü).
/// Läuft auf dem aufrufenden Thread (<see cref="Run"/> enthält die Nachrichtenschleife).
/// </summary>
internal sealed class TrayIcon
{
    public sealed record MenuItem(int Id, string Text, bool Enabled = true);

    private delegate IntPtr WndProc(IntPtr h, uint msg, IntPtr w, IntPtr l);

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct WNDCLASS
    {
        public uint style; public WndProc lpfnWndProc; public int cbClsExtra, cbWndExtra; public IntPtr hInstance, hIcon, hCursor, hbrBackground;
        public string? lpszMenuName; public string lpszClassName;
    }
    [StructLayout(LayoutKind.Sequential)] private struct POINT { public int x, y; }
    [StructLayout(LayoutKind.Sequential)] private struct MSG { public IntPtr hwnd; public uint message; public IntPtr wParam, lParam; public uint time; public POINT pt; }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct NOTIFYICONDATA
    {
        public int cbSize; public IntPtr hWnd; public uint uID, uFlags, uCallbackMessage; public IntPtr hIcon;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string szTip;
        public uint dwState, dwStateMask;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string szInfo;
        public uint uVersion;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string szInfoTitle;
        public uint dwInfoFlags; public Guid guidItem; public IntPtr hBalloonIcon;
    }
    [StructLayout(LayoutKind.Sequential)] private struct ICONINFO { public bool fIcon; public int xHotspot, yHotspot; public IntPtr hbmMask, hbmColor; }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern ushort RegisterClassW(ref WNDCLASS c);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern IntPtr CreateWindowExW(uint ex, string cls, string name, uint style, int x, int y, int w, int h, IntPtr parent, IntPtr menu, IntPtr inst, IntPtr param);
    [DllImport("user32.dll")] private static extern IntPtr DefWindowProcW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] private static extern int GetMessageW(out MSG m, IntPtr h, uint min, uint max);
    [DllImport("user32.dll")] private static extern bool TranslateMessage(ref MSG m);
    [DllImport("user32.dll")] private static extern IntPtr DispatchMessageW(ref MSG m);
    [DllImport("user32.dll")] private static extern void PostQuitMessage(int code);
    [DllImport("user32.dll")] private static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] private static extern IntPtr CreatePopupMenu();
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern bool AppendMenuW(IntPtr m, uint flags, UIntPtr id, string? text);
    [DllImport("user32.dll")] private static extern uint TrackPopupMenu(IntPtr m, uint flags, int x, int y, int r, IntPtr h, IntPtr rc);
    [DllImport("user32.dll")] private static extern bool DestroyMenu(IntPtr m);
    [DllImport("user32.dll")] private static extern bool GetCursorPos(out POINT p);
    [DllImport("user32.dll")] private static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] private static extern IntPtr CreateIconIndirect(ref ICONINFO i);
    [DllImport("user32.dll")] private static extern bool DestroyIcon(IntPtr i);
    [DllImport("gdi32.dll")] private static extern IntPtr CreateBitmap(int w, int h, uint planes, uint bpp, byte[] bits);
    [DllImport("gdi32.dll")] private static extern bool DeleteObject(IntPtr o);
    [DllImport("shell32.dll", CharSet = CharSet.Unicode)] private static extern bool Shell_NotifyIconW(uint msg, ref NOTIFYICONDATA d);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] private static extern IntPtr GetModuleHandleW(string? n);

    private const uint WM_USER = 0x400, WM_TRAY = WM_USER + 1, WM_RBUTTONUP = 0x205, WM_LBUTTONUP = 0x202, WM_CLOSE = 0x10, WM_DESTROY = 0x2;
    private const uint NIM_ADD = 0, NIM_MODIFY = 1, NIM_DELETE = 2, NIF_MESSAGE = 1, NIF_ICON = 2, NIF_TIP = 4, NIF_INFO = 0x10;
    private const uint TPM_RETURNCMD = 0x100, TPM_RIGHTBUTTON = 2, MF_STRING = 0, MF_GRAYED = 1, MF_SEPARATOR = 0x800;

    private readonly Func<IReadOnlyList<MenuItem>> _menu;
    private readonly Action<int> _onCommand;
    private readonly WndProc _proc; // Referenz halten, sonst räumt der GC den Delegate ab
    private IntPtr _hwnd, _icon;

    public TrayIcon(Func<IReadOnlyList<MenuItem>> menu, Action<int> onCommand)
    {
        _menu = menu; _onCommand = onCommand; _proc = Proc;
    }

    public void Run(string tooltip)
    {
        var inst = GetModuleHandleW(null);
        var cls = new WNDCLASS { lpfnWndProc = _proc, hInstance = inst, lpszClassName = "CineBridgeCompanionTray" };
        RegisterClassW(ref cls);
        _hwnd = CreateWindowExW(0, cls.lpszClassName, "CineBridge", 0, 0, 0, 0, 0, IntPtr.Zero, IntPtr.Zero, inst, IntPtr.Zero);
        _icon = MakeIcon();
        var d = Data(tooltip, NIF_MESSAGE | NIF_ICON | NIF_TIP);
        Shell_NotifyIconW(NIM_ADD, ref d);
        while (GetMessageW(out var m, IntPtr.Zero, 0, 0) > 0) { TranslateMessage(ref m); DispatchMessageW(ref m); }
        d = Data("", 0);
        Shell_NotifyIconW(NIM_DELETE, ref d);
        DestroyIcon(_icon);
    }

    /// <summary>Thread-sicher: beendet die Nachrichtenschleife.</summary>
    public void Quit() => PostMessageW(_hwnd, WM_CLOSE, IntPtr.Zero, IntPtr.Zero);

    public void SetTooltip(string text)
    {
        if (_hwnd == IntPtr.Zero) return;
        var d = Data(text, NIF_TIP);
        Shell_NotifyIconW(NIM_MODIFY, ref d);
    }

    public void Balloon(string title, string text)
    {
        if (_hwnd == IntPtr.Zero) return;
        var d = Data("", NIF_INFO); d.szInfoTitle = title; d.szInfo = text;
        Shell_NotifyIconW(NIM_MODIFY, ref d);
    }

    private NOTIFYICONDATA Data(string tip, uint flags) => new()
    {
        cbSize = Marshal.SizeOf<NOTIFYICONDATA>(), hWnd = _hwnd, uID = 1, uFlags = flags,
        uCallbackMessage = WM_TRAY, hIcon = _icon, szTip = tip.Length > 120 ? tip[..120] : tip, szInfo = "", szInfoTitle = "",
    };

    private IntPtr Proc(IntPtr h, uint msg, IntPtr w, IntPtr l)
    {
        switch (msg)
        {
            case WM_TRAY when (uint)(l.ToInt64() & 0xFFFF) is WM_RBUTTONUP or WM_LBUTTONUP:
                ShowMenu(h); return IntPtr.Zero;
            case WM_CLOSE: PostQuitMessage(0); return IntPtr.Zero;
        }
        return DefWindowProcW(h, msg, w, l);
    }

    private void ShowMenu(IntPtr h)
    {
        var menu = CreatePopupMenu();
        try
        {
            foreach (var it in _menu())
            {
                if (it.Id == 0) AppendMenuW(menu, MF_SEPARATOR, UIntPtr.Zero, null);
                else AppendMenuW(menu, MF_STRING | (it.Enabled ? 0u : MF_GRAYED), (UIntPtr)(uint)it.Id, it.Text);
            }
            GetCursorPos(out var pt);
            SetForegroundWindow(h);
            var cmd = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, IntPtr.Zero);
            if (cmd != 0) _onCommand(cmd);
        }
        finally { DestroyMenu(menu); }
    }

    /// <summary>Einfaches 32×32-Symbol (blauer Kreis mit weißem Punkt), zur Laufzeit erzeugt.</summary>
    private static IntPtr MakeIcon()
    {
        const int n = 32;
        var px = new byte[n * n * 4]; // BGRA
        for (var y = 0; y < n; y++)
            for (var x = 0; x < n; x++)
            {
                var dx = x - 15.5; var dy = y - 15.5; var r = Math.Sqrt(dx * dx + dy * dy);
                var o = (y * n + x) * 4;
                if (r <= 14) { var white = r <= 5; px[o] = white ? (byte)255 : (byte)200; px[o + 1] = white ? (byte)255 : (byte)110; px[o + 2] = white ? (byte)255 : (byte)30; px[o + 3] = 255; }
            }
        var color = CreateBitmap(n, n, 1, 32, px);
        var mask = CreateBitmap(n, n, 1, 1, new byte[n * n / 8]);
        var ii = new ICONINFO { fIcon = true, hbmColor = color, hbmMask = mask };
        var icon = CreateIconIndirect(ref ii);
        DeleteObject(color); DeleteObject(mask);
        return icon;
    }
}
