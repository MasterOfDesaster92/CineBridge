using System.Runtime.InteropServices;
using CineBridge.Core.Sources;

namespace CineBridge.Companion;

/// <summary>Aktueller Anzeigemodus und HDR-Status über <c>QueryDisplayConfig</c>/<c>DisplayConfigGetDeviceInfo</c>.</summary>
internal sealed class WindowsDisplayInfoProvider : IDisplayInfoProvider
{
    [StructLayout(LayoutKind.Sequential)] private struct LUID { public uint Low; public int High; }
    [StructLayout(LayoutKind.Sequential)] private struct Rational { public uint Num; public uint Den; }
    [StructLayout(LayoutKind.Sequential)] private struct SourceInfo { public LUID Adapter; public uint Id; public uint ModeIdx; public uint Status; }
    [StructLayout(LayoutKind.Sequential)]
    private struct TargetInfo
    {
        public LUID Adapter; public uint Id; public uint ModeIdx; public uint OutputTech; public uint Rotation; public uint Scaling;
        public Rational Refresh; public uint ScanLine; public int Available; public uint Status;
    }
    [StructLayout(LayoutKind.Sequential)] private struct PathInfo { public SourceInfo Source; public TargetInfo Target; public uint Flags; }
    [StructLayout(LayoutKind.Sequential)]
    private struct ModeInfo
    {
        public uint InfoType; public uint Id; public LUID Adapter;
        public ulong P0, P1, P2, P3, P4, P5; // Union (48 Byte); Source-Mode: width,height,pixelFormat,x,y
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct AdvancedColorInfo
    {
        public uint Type; public uint Size; public LUID Adapter; public uint Id; // Header
        public uint Value; public uint ColorEncoding; public uint BitsPerChannel;
    }

    [DllImport("user32.dll")] private static extern int GetDisplayConfigBufferSizes(uint flags, out uint paths, out uint modes);
    [DllImport("user32.dll")] private static extern int QueryDisplayConfig(uint flags, ref uint paths, [Out] PathInfo[] p, ref uint modes, [Out] ModeInfo[] m, IntPtr topology);
    [DllImport("user32.dll")] private static extern int DisplayConfigGetDeviceInfo(ref AdvancedColorInfo info);

    private const uint QdcOnlyActivePaths = 2;
    private const uint GetAdvancedColorInfo = 9;

    public DisplayInfo? TryGet()
    {
        if (GetDisplayConfigBufferSizes(QdcOnlyActivePaths, out var np, out var nm) != 0 || np == 0) return null;
        var paths = new PathInfo[np];
        var modes = new ModeInfo[nm];
        if (QueryDisplayConfig(QdcOnlyActivePaths, ref np, paths, ref nm, modes, IntPtr.Zero) != 0) return null;

        PathInfo? chosen = null; int w = 0, h = 0;
        for (var i = 0; i < np; i++)
        {
            var idx = paths[i].Source.ModeIdx;
            if (idx >= nm || modes[idx].InfoType != 1) continue; // 1 = Source-Mode
            var m = modes[idx];
            var width = (int)(m.P0 & 0xFFFFFFFF); var height = (int)(m.P0 >> 32);
            var x = (int)(m.P1 >> 32); var y = (int)(m.P2 & 0xFFFFFFFF);
            if (chosen is null || (x == 0 && y == 0)) { chosen = paths[i]; w = width; h = height; }
            if (x == 0 && y == 0) break;
        }
        if (chosen is not { } p) return null;

        var refresh = p.Target.Refresh.Den == 0 ? 0 : (double)p.Target.Refresh.Num / p.Target.Refresh.Den;
        var ac = new AdvancedColorInfo
        {
            Type = GetAdvancedColorInfo, Size = (uint)Marshal.SizeOf<AdvancedColorInfo>(),
            Adapter = p.Target.Adapter, Id = p.Target.Id,
        };
        var hdr = false;
        if (DisplayConfigGetDeviceInfo(ref ac) == 0)
        {
            var active = (ac.Value & 0x2) != 0;       // advancedColorActive/-Enabled
            var userHdr = (ac.Value & 0x20) != 0;      // highDynamicRangeUserEnabled (Windows 11 ab 22621)
            hdr = Environment.OSVersion.Version.Build >= 22621 ? active && userHdr : active;
        }
        return new DisplayInfo(w, h, refresh, hdr);
    }
}
