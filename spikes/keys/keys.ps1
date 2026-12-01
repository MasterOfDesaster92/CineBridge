# CineBridge spike D: key delivery to MPC-HC / madVR. Dot-source this file.
Add-Type -ReferencedAssemblies System.Windows.Forms,System.Drawing -TypeDefinition @'
using System; using System.Text; using System.Collections.Generic; using System.Runtime.InteropServices;
public static class CbKeys {
  delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc p, IntPtr l);
  [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr h, EnumProc p, IntPtr l);
  [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] static extern bool BringWindowToTop(IntPtr h);
  [DllImport("user32.dll")] static extern bool AttachThreadInput(uint a, uint b, bool f);
  [DllImport("kernel32.dll")] static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] static extern IntPtr SendMessageTimeout(IntPtr h, uint m, IntPtr w, IntPtr l, uint flags, uint ms, out IntPtr res);
  [DllImport("user32.dll")] static extern uint MapVirtualKey(uint code, uint type);
  [StructLayout(LayoutKind.Sequential)] struct KEYBDINPUT { public ushort vk; public ushort scan; public uint flags; public uint time; public IntPtr extra; }
  [StructLayout(LayoutKind.Explicit, Size=40)] struct INPUT { [FieldOffset(0)] public uint type; [FieldOffset(8)] public KEYBDINPUT ki; }
  [DllImport("user32.dll", SetLastError=true)] static extern uint SendInput(uint n, INPUT[] i, int size);

  public static string Describe(IntPtr h) {
    var c = new StringBuilder(128); var t = new StringBuilder(128); uint pid; GetWindowThreadProcessId(h, out pid);
    GetClassName(h, c, 128); GetWindowText(h, t, 128);
    return string.Format("hwnd=0x{0:X} pid={1} class='{2}' title='{3}' visible={4}", h.ToInt64(), pid, c, t, IsWindowVisible(h));
  }
  public static IntPtr[] Windows(uint pid) {
    var list = new List<IntPtr>();
    EnumWindows((h, l) => { uint p; GetWindowThreadProcessId(h, out p); if (p == pid) { list.Add(h); EnumChildWindows(h, (c, x) => { list.Add(c); return true; }, IntPtr.Zero); } return true; }, IntPtr.Zero);
    return list.ToArray();
  }
  public static string ClassOf(IntPtr h) { var c = new StringBuilder(128); GetClassName(h, c, 128); return c.ToString(); }

  public static bool Focus(IntPtr h) {
    uint pid; uint fg = GetWindowThreadProcessId(GetForegroundWindow(), out pid); uint me = GetCurrentThreadId();
    // a tap of ALT lifts the foreground lock for this process
    SendInput(2, new[] { Key(0x12, false), Key(0x12, true) }, 40);
    AttachThreadInput(me, fg, true); BringWindowToTop(h); bool ok = SetForegroundWindow(h); AttachThreadInput(me, fg, false);
    System.Threading.Thread.Sleep(400);
    return GetForegroundWindow() == h;
  }
  static INPUT Key(ushort vk, bool up) {
    return new INPUT { type = 1, ki = new KEYBDINPUT { vk = vk, scan = (ushort)MapVirtualKey(vk, 0), flags = up ? 2u : 0u } };
  }
  // real keyboard input; goes to whatever has the focus
  public static uint Input(ushort vk, bool ctrl) {
    var l = new List<INPUT>();
    if (ctrl) l.Add(Key(0x11, false));
    l.Add(Key(vk, false)); l.Add(Key(vk, true));
    if (ctrl) l.Add(Key(0x11, true));
    uint n = 0;
    foreach (var i in l) { n += SendInput(1, new[] { i }, 40); System.Threading.Thread.Sleep(30); }
    return n;
  }
  static IntPtr LP(ushort vk, bool up) { long l = 1 | ((long)MapVirtualKey(vk, 0) << 16); if (up) l |= 0xC0000000L; return new IntPtr(l); }
  // window messages to one specific window; Ctrl is also only sent as a message
  public static bool Message(IntPtr h, ushort vk, bool ctrl, bool send) {
    var seq = new List<Tuple<uint, ushort, bool>>();
    if (ctrl) seq.Add(Tuple.Create(0x100u, (ushort)0x11, false));
    seq.Add(Tuple.Create(0x100u, vk, false)); seq.Add(Tuple.Create(0x101u, vk, true));
    if (ctrl) seq.Add(Tuple.Create(0x101u, (ushort)0x11, true));
    bool ok = true;
    foreach (var m in seq) {
      IntPtr res;
      if (send) ok &= SendMessageTimeout(h, m.Item1, (IntPtr)m.Item2, LP(m.Item2, m.Item3), 2, 1000, out res) != IntPtr.Zero;
      else ok &= PostMessage(h, m.Item1, (IntPtr)m.Item2, LP(m.Item2, m.Item3));
      System.Threading.Thread.Sleep(30);
    }
    return ok;
  }
}
'@
Add-Type -AssemblyName System.Windows.Forms,System.Drawing
$script:CbRoot = 'C:\Users\fabia\source\cinebridge-spikes'

# Full-resolution capture, saved downscaled; -Crop saves the unscaled top-left corner instead.
function Save-Shot([string]$name, [switch]$Crop) {
    $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
    $bmp = New-Object Drawing.Bitmap $b.Width, $b.Height
    $g = [Drawing.Graphics]::FromImage($bmp); $g.CopyFromScreen($b.Location, [Drawing.Point]::Empty, $b.Size); $g.Dispose()
    if ($Crop) { $out = $bmp.Clone((New-Object Drawing.Rectangle 0, 0, 1280, 800), $bmp.PixelFormat) }
    else { $out = New-Object Drawing.Bitmap $bmp, 1600, ([int](1600 * $b.Height / $b.Width)) }
    $out.Save("$script:CbRoot\logs\$name.png"); $out.Dispose(); $bmp.Dispose()
}

# Active flags of the zoom profile group, read by a separate process (own madVR instance, read-only).
function Get-Profiles {
    $o = & "$script:CbRoot\probe\out\madvr_probe.exe" 0
    $rev = ($o | Select-String 'revision=(\d+)').Matches[0].Groups[1].Value
    $z = ($o | Select-String "PROFILE 'Zoom' active=(\d)").Matches[0].Groups[1].Value
    $f = ($o | Select-String "PROFILE 'Format Wechsel' active=(\d)").Matches[0].Groups[1].Value
    $a = ($o | Select-String "Profile Group 1' autoselected=(\d)").Matches[0].Groups[1].Value
    "revision=$rev Zoom=$z FormatWechsel=$f autoselected=$a"
}

# Run an action, then sample the top-left OSD area once per second and stack the samples into one image.
function Watch-Osd([string]$name, [scriptblock]$action, [int]$seconds = 6, [int]$w = 640, [int]$h = 56) {
    $strip = New-Object Drawing.Bitmap $w, ($h * $seconds)
    $sg = [Drawing.Graphics]::FromImage($strip)
    $r = & $action
    for ($i = 0; $i -lt $seconds; $i++) {
        Start-Sleep -Milliseconds 900
        [System.Windows.Forms.Application]::DoEvents()
        $part = New-Object Drawing.Bitmap $w, $h
        $g = [Drawing.Graphics]::FromImage($part); $g.CopyFromScreen(0, 0, 0, 0, $part.Size); $g.Dispose()
        $sg.DrawImage($part, 0, $i * $h); $part.Dispose()
        $sg.DrawLine([Drawing.Pens]::White, 0, $i * $h, $w, $i * $h)
    }
    $sg.Dispose(); $strip.Save("$script:CbRoot\logs\$name.png"); $strip.Dispose()
    "$name -> $r"
}
# stack several strips side by side with their names
function Join-Strips([string]$out, [string[]]$names) {
    $imgs = $names | ForEach-Object { [Drawing.Image]::FromFile("$script:CbRoot\logs\$_.png") }
    $W = ($imgs | Measure-Object Width -Sum).Sum + 8 * $imgs.Count; $H = $imgs[0].Height + 24
    $bmp = New-Object Drawing.Bitmap ([int]$W), ([int]$H); $g = [Drawing.Graphics]::FromImage($bmp); $g.Clear([Drawing.Color]::Black)
    $x = 0; $font = New-Object Drawing.Font 'Segoe UI', 12
    for ($i = 0; $i -lt $imgs.Count; $i++) { $g.DrawString($names[$i], $font, [Drawing.Brushes]::Yellow, $x, 0); $g.DrawImage($imgs[$i], $x, 24, $imgs[$i].Width, $imgs[$i].Height); $x += $imgs[$i].Width + 8; $imgs[$i].Dispose() }
    $g.Dispose(); $bmp.Save("$script:CbRoot\logs\$out.png"); $bmp.Dispose()
}
