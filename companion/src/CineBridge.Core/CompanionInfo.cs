using System.Reflection;

namespace CineBridge.Core;

public static class CompanionInfo
{
    public static string Version { get; } =
        (typeof(CompanionInfo).Assembly.GetCustomAttribute<AssemblyInformationalVersionAttribute>()?.InformationalVersion ?? "0.0.0")
        .Split('+')[0];
}
