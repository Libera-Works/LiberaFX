using System;
using System.Text;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #109 platform profile (.lfxprofile, docs/design/scalability.md). Core parses it; components read their limits
    /// from the active profile when they create a host. Set it at startup (per platform) or assign one on a component.
    /// </summary>
    public static unsafe class LiberaFxRuntimeProfile
    {
        public const uint MaxEffects = 0, MaxActivePerTemplate = 1, MemoryPerTemplateKiB = 2, PreparedHostPool = 3,
            MaxCpuParticles = 4, MaxGpuParticles = 5, FluidMemoryMiB = 6, FieldMemoryMiB = 7, ConstraintIterations = 8,
            PreparedPoolMemoryMiB = 9, PreparedPoolIdleTrimSeconds = 10, BudgetEffects = 11,
            SignalValuesPerFrame = 12; // #233, #257

        private static ulong active;
        /// <summary>#233: the active profile's native handle (0 = none), for the shared world's budget.</summary>
        internal static ulong Handle => active;
        private static string activeText;

        /// <summary>Parses and activates a profile; null or empty clears it. Returns false with the error ("line N: …").</summary>
        public static bool SetText(string text, out string error)
        {
            error = null;
            if (string.Equals(text, activeText, StringComparison.Ordinal)) return true;
            if (string.IsNullOrEmpty(text))
            {
                Clear();
                return true;
            }
            var bytes = Encoding.UTF8.GetBytes(text);
            var message = new byte[256];
            ulong parsed;
            NativeResult result;
            fixed (byte* data = bytes)
            fixed (byte* buffer = message)
                result = LiberaNative.libera_runtime_profile_parse(data, (uint)bytes.Length, out parsed, buffer, (uint)message.Length);
            if (result != NativeResult.Ok)
            {
                error = Encoding.UTF8.GetString(message).TrimEnd('\0');
                return false;
            }
            Clear();
            active = parsed;
            activeText = text;
            return true;
        }

        public static void Clear()
        {
            if (active != 0) LiberaNative.libera_runtime_profile_release(active);
            active = 0;
            activeText = null;
        }

        /// <summary>The tier limits are read for: the live tier when known, else the profile default, else High.</summary>
        public static HostQualityTier Tier(HostQualitySnapshot quality)
        {
            if (quality.Availability == HostQualityAvailability.Known) return quality.Tier;
            if (active != 0 && LiberaNative.libera_runtime_profile_default_tier(active, out var tier, out var found) == NativeResult.Ok && found != 0)
                return (HostQualityTier)tier;
            return HostQualityTier.High;
        }

        /// <summary>#146: the active profile's defaultTier (0..4), or -1 when there is no profile or it sets none.</summary>
        public static int DefaultTier() =>
            active != 0 && LiberaNative.libera_runtime_profile_default_tier(active, out var tier, out var found) == NativeResult.Ok &&
            found != 0 ? tier : -1;

        /// <summary>The profile's value for a limit, or the fallback when no profile is active or it leaves the key out.</summary>
        public static ulong Limit(uint limit, HostQualityTier tier, ulong fallback)
        {
            if (active == 0) return fallback;
            return LiberaNative.libera_runtime_profile_limit(active, limit, (byte)tier, out var value, out var found) == NativeResult.Ok && found != 0
                ? value : fallback;
        }
    }
}
