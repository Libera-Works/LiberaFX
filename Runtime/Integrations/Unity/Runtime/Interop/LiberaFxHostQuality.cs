#if UNITY_5_3_OR_NEWER
using UnityEngine;
#endif

namespace LiberaFx.Unity
{
    public enum HostQualityAvailability : byte { Unprovided, Known, Unknown, Unsupported }
    public enum HostQualityTier : byte { Low, Medium, High, Ultra, Cinematic }
    public enum HostQualitySource : byte { HostPolicy, EngineEffects, PlatformPolicy }

    public readonly struct HostQualitySnapshot
    {
        public readonly HostQualityAvailability Availability;
        public readonly HostQualityTier Tier;
        public readonly HostQualitySource Source;
        public readonly ulong FrameSerial;

        public HostQualitySnapshot(HostQualityAvailability availability, HostQualityTier tier,
            HostQualitySource source, ulong frameSerial)
        {
            Availability = availability;
            Tier = tier;
            Source = source;
            FrameSerial = frameSerial;
        }
    }

#if UNITY_5_3_OR_NEWER
    public static class UnityHostQuality
    {
        // Unity quality names/counts are project-defined, not a portable tier ordering.
        // #109: the editor's tier preview (0 Low … 4 Cinematic) replaces the project mapping; -1 clears it.
        public static int Override { get; set; } = -1;

        public static HostQualitySnapshot Read(HostQualityTier[] explicitMapping, ulong frameSerial)
        {
            if (Override >= 0 && Override <= (int)HostQualityTier.Cinematic)
                return new HostQualitySnapshot(HostQualityAvailability.Known, (HostQualityTier)Override,
                    HostQualitySource.HostPolicy, frameSerial);
            var level = QualitySettings.GetQualityLevel();
            if (explicitMapping == null || level < 0 || level >= explicitMapping.Length)
                return new HostQualitySnapshot(HostQualityAvailability.Unknown, default,
                    HostQualitySource.EngineEffects, frameSerial);
            var tier = explicitMapping[level];
            return new HostQualitySnapshot(tier <= HostQualityTier.Cinematic
                ? HostQualityAvailability.Known : HostQualityAvailability.Unsupported,
                tier, HostQualitySource.EngineEffects, frameSerial);
        }
    }
#endif
}
