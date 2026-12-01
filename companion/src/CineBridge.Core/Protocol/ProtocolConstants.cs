using System.Text.Json.Nodes;

namespace CineBridge.Core.Protocol;

/// <summary>Konstanten aus docs/PROTOCOL.md (v1).</summary>
public static class ProtocolConstants
{
    public const int Version = 1;
    public const string DefaultPipeName = "cinebridge";
    public const int DefaultPort = 8765;
    public const string ServiceType = "_cinebridge._tcp.local.";

    public static class Errors
    {
        public const string NotAvailable = "not_available";
        public const string UnknownId = "unknown_id";
        public const string InvalidValue = "invalid_value";
        public const string Timeout = "timeout";
        public const string Failed = "failed";
        public const string UnknownCmd = "unknown_cmd";
        public const string AddonNotConnected = "addon_not_connected";
        public const string BadRequest = "bad_request";
        public const string NotFocused = "not_focused";
    }

    public static class Cmd
    {
        public const string GetState = "get_state";
        public const string SendKey = "send_key";
        public const string SetUniform = "reshade.set_uniform";
        public const string ResetUniform = "reshade.reset_uniform";
        public const string SetTechnique = "reshade.set_technique";
        public const string SetEffects = "reshade.set_effects";
        public const string SetPreset = "reshade.set_preset";
        public const string SavePreset = "reshade.save_preset";
        public const string ActivateProfile = "madvr.activate_profile";
        public const string AutoselectProfile = "madvr.autoselect_profile";
        public const string SetZoom = "madvr.set_zoom";
        public const string OsdMessage = "madvr.osd_message";
    }

    /// <summary>Gibt <c>{"type":..., ...}</c> als kompakten JSON-String zurück.</summary>
    public static string Serialize(JsonNode node) => node.ToJsonString();
}
