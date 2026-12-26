namespace LiberaFx.Unity
{
    public enum HostQualityAvailability : byte { Unprovided, Known, Unknown, Unsupported }
    public enum HostQualityTier : byte { Low, Medium, High, Ultra, Cinematic }
    public enum HostQualitySource : byte { HostPolicy, EngineEffects, PlatformPolicy }

    /// <summary>#290: what Finish State nodes read now: whether the effect is finishing, effect seconds since
    /// Finish (or the automatic end) and progress 0..1.</summary>
    public readonly struct HostFinishState
    {
        public readonly bool Finishing;
        public readonly double Time;
        public readonly double Progress;
        /// <summary>The game called Finish; false while the effect ends by itself. From then on nothing new is born at
        /// the effect root.</summary>
        public readonly bool Requested;

        internal HostFinishState(bool finishing, double time, double progress, bool requested)
        {
            Requested = requested;
            Finishing = finishing;
            Time = time;
            Progress = progress;
        }
    }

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

    /// <summary>
    /// #146 the LIBERA FX quality tier (docs/design/quality-lod.md §4.3). The game passes it: 0 Low, 1 Medium, 2 High,
    /// 3 Ultra, 4 Cinematic (the project may show other names for the five slots); -1 = not provided, which uses the
    /// platform profile's defaultTier, else High. LIBERA FX never reads Unity's QualitySettings; a game that wants to
    /// follow them maps its quality level here.
    /// </summary>
    public static class LiberaFxQuality
    {
        static int tier = -1;

        /// <summary>The tier for every LIBERA FX effect from the next step; values outside -1..4 become -1.</summary>
        public static int Tier
        {
            get => tier;
            set => tier = value >= 0 && value <= (int)HostQualityTier.Cinematic ? value : -1;
        }

        /// <summary>
        /// #150: width and height of the sum of the fake lights against the picture, for example 0.5; 0 (the start value) is automatic,
        /// about 540 lines. A negative number or one that is not finite changes nothing.
        /// </summary>
        public static double FakeLightResolution
        {
            get => LiberaFxFakeLights.Resolution;
            set => LiberaFxFakeLights.Resolution = value;
        }

        /// <summary>The size that this camera used for its last picture, 1 to 0.25; 0 while it sees no fake light.</summary>
        public static double UsedFakeLightResolution(UnityEngine.Camera camera) => LiberaFxFakeLights.UsedResolution(camera);

        /// <summary>
        /// The snapshot the runtime publishes: the editor preview's tier for one component (#145) wins, then the game's
        /// tier, then the profile's default tier; otherwise Unprovided (graphs read High).
        /// </summary>
        public static HostQualitySnapshot Read(ulong frameSerial, int overrideTier = -1, int profileDefaultTier = -1)
        {
            var chosen = overrideTier >= 0 && overrideTier <= (int)HostQualityTier.Cinematic ? overrideTier : tier;
            if (chosen >= 0)
                return new HostQualitySnapshot(HostQualityAvailability.Known, (HostQualityTier)chosen,
                    HostQualitySource.HostPolicy, frameSerial);
            if (profileDefaultTier >= 0 && profileDefaultTier <= (int)HostQualityTier.Cinematic)
                return new HostQualitySnapshot(HostQualityAvailability.Known, (HostQualityTier)profileDefaultTier,
                    HostQualitySource.PlatformPolicy, frameSerial);
            return new HostQualitySnapshot(HostQualityAvailability.Unprovided, default, HostQualitySource.HostPolicy,
                frameSerial);
        }
    }
}
