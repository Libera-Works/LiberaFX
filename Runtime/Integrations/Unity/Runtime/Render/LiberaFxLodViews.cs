using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #146/#185 a scope's quality and LOD table (docs/design/quality-lod.md §3.2, §4.1) as Core read it: per tier the LOD
    /// bands (metres) and per entry whether it draws at every distance, or in which bands. Shared by every renderer of a
    /// prepared scope; renderers name their entry on their LiberaFxDrawSort.
    /// </summary>
    internal sealed class LiberaFxLodLevels
    {
        internal const int TierCount = 5;
        internal readonly double hysteresis;
        internal readonly double[][] bands;
        /// <summary>The project's default tier baked into the package: the tier while the game provides none.</summary>
        internal readonly int defaultTier;
        readonly bool[,] all;
        readonly ulong[,] masks;

        internal LiberaFxLodLevels(double hysteresis, double[][] bands, bool[,] all, ulong[,] masks,
            int defaultTier = (int)HostQualityTier.High)
        {
            this.defaultTier = Mathf.Clamp(defaultTier, 0, TierCount - 1);
            this.hysteresis = hysteresis;
            this.bands = bands;
            this.all = all;
            this.masks = masks;
        }

        internal int EntryCount => all.GetLength(0);

        /// <summary>Core's enabled rule: an entry out of range draws; band -1 is past the last band.</summary>
        internal bool Enabled(int entry, int tier, int band)
        {
            if (entry < 0 || entry >= EntryCount) return true;
            tier = Mathf.Clamp(tier, 0, TierCount - 1);
            if (all[entry, tier]) return true;
            return band >= 0 && band < 64 && (masks[entry, tier] >> band & 1ul) != 0;
        }

        /// <summary>The entry draws at no distance at this tier (its check is off there).</summary>
        internal bool Never(int entry, int tier) =>
            Limited(entry, tier) && masks[entry, Mathf.Clamp(tier, 0, TierCount - 1)] == 0;

        internal bool Limited(int entry, int tier) =>
            entry >= 0 && entry < EntryCount && !all[entry, Mathf.Clamp(tier, 0, TierCount - 1)];
    }

    /// <summary>
    /// #146/#185 LOD per view in Unity (quality-lod.md §3.5): draws are submitted per camera, so a renderer whose entry is
    /// limited asks here, per camera, whether it draws. The band comes from the camera's distance to the scope owner
    /// with Core's hysteresis rule (libera_lod_band_for), kept per (owner, scope, camera); a camera not asked about for
    /// 60 frames is forgotten. The tier is the game's (LiberaFxQuality.Tier), else the profile's default, else High.
    /// </summary>
    internal static class LiberaFxLodViews
    {
        struct State { internal int band, frame, bandCount, overrideGeneration; }
        static readonly Dictionary<(int owner, LiberaFxLodLevels levels, int camera), State> states =
            new Dictionary<(int, LiberaFxLodLevels, int), State>();
        static readonly List<(int, LiberaFxLodLevels, int)> stale = new List<(int, LiberaFxLodLevels, int)>();
        static int prunedFrame = -1;
        const int ForgetFrames = 60;

        /// <summary>#146/#185 editor preview: a fixed distance in metres every camera uses instead of its own (-1 = Auto);
        /// a change is seen at once, also within a frame whose bands were already decided.</summary>
        internal static double DistanceOverride
        {
            get => distanceOverride;
            set
            {
                if (value == distanceOverride) return;
                distanceOverride = value;
                overrideGeneration++;
            }
        }
        static double distanceOverride = -1;
        static int overrideGeneration;

        /// <summary>
        /// The tier LOD uses this frame: the game's (or the profile's default), else the project's default tier baked
        /// into the scope (levels; High without one).
        /// </summary>
        internal static int CurrentTier(LiberaFxLodLevels levels = null)
        {
            var snapshot = LiberaFxQuality.Read((ulong)Time.frameCount, -1, LiberaFxRuntimeProfile.DefaultTier());
            return snapshot.Availability == HostQualityAvailability.Known ? (int)snapshot.Tier
                : levels?.defaultTier ?? (int)HostQualityTier.High;
        }

        /// <summary>Whether a renderer with this sort draws for camera (owner: the scope owner; null owner draws).</summary>
        internal static bool Draws(Camera camera, LiberaFxDrawSort sort, Transform owner)
        {
            var levels = sort?.lod;
            if (levels == null || sort.lodEntry < 0 || !camera || !owner) return true;
            var tier = CurrentTier(levels);
            if (!levels.Limited(sort.lodEntry, tier)) return true;
            return levels.Enabled(sort.lodEntry, tier, Band(camera, levels, owner, tier));
        }

        /// <summary>Whether some camera drew the entry in the last two frames (engine objects that are not per camera).</summary>
        internal static bool DrawnAnywhere(LiberaFxDrawSort sort, Transform owner)
        {
            var levels = sort?.lod;
            if (levels == null || sort.lodEntry < 0 || !owner) return true;
            var tier = CurrentTier(levels);
            if (!levels.Limited(sort.lodEntry, tier)) return true;
            var any = false;
            var seen = false;
            foreach (var pair in states)
                if (pair.Key.owner == owner.GetHashCode() && ReferenceEquals(pair.Key.levels, levels) &&
                    Time.frameCount - pair.Value.frame <= 2)
                {
                    seen = true;
                    any |= levels.Enabled(sort.lodEntry, tier, pair.Value.band);
                }
            return !seen || any;
        }

        /// <summary>
        /// #236 (quality-lod.md §8.1.5): whether the renderer's render data must be built this frame, false when no camera
        /// draws it: never at the current tier, or no rendering camera's band (decided now, and kept for the frame, so the
        /// per-camera check agrees) nor a camera that drew it in the last two frames (cameras rendered by hand) has it.
        /// </summary>
        internal static bool Builds(LiberaFxDrawSort sort, Transform owner)
        {
            var levels = sort?.lod;
            // Render Texture slot draws are drawn by Libera's own pass, not per camera: they keep building.
            if (levels == null || sort.lodEntry < 0 || !owner || !string.IsNullOrEmpty(sort.slot)) return true;
            var tier = CurrentTier(levels);
            if (!levels.Limited(sort.lodEntry, tier)) return true;
            if (levels.Never(sort.lodEntry, tier)) return false;
            var layer = 1 << owner.gameObject.layer;
            foreach (var camera in RenderingCameras())
                if (camera && (camera.cullingMask & layer) != 0 && levels.Enabled(sort.lodEntry, tier, Band(camera, levels, owner, tier)))
                    return true;
            var frame = Time.frameCount;
            foreach (var pair in states)
                if (pair.Key.owner == owner.GetHashCode() && ReferenceEquals(pair.Key.levels, levels) && frame - pair.Value.frame <= 2 &&
                    levels.Enabled(sort.lodEntry, tier, pair.Value.band))
                    return true;
            return false;
        }

        static Camera[] cameras = new Camera[8];
        static readonly List<Camera> rendering = new List<Camera>();

        // The enabled cameras, and the Scene view cameras in the editor.
        static List<Camera> RenderingCameras()
        {
            rendering.Clear();
            if (Camera.allCamerasCount > cameras.Length) cameras = new Camera[Camera.allCamerasCount * 2];
            var count = Camera.GetAllCameras(cameras);
            for (var index = 0; index < count; index++) rendering.Add(cameras[index]);
#if UNITY_EDITOR
            foreach (var camera in UnityEditor.SceneView.GetAllSceneCameras()) rendering.Add(camera);
#endif
            return rendering;
        }

        /// <summary>The band of camera for this scope this frame (decided once per frame).</summary>
        /// <summary>Core's band rule (libera_lod_band_for): previous -2 = no previous band; -1 = past the last band.</summary>
        internal static unsafe int BandFor(double[] bands, double distance, int previous, double hysteresis)
        {
            int band;
            fixed (double* values = bands)
                NativeDescriptions.Require(NativeDescriptions.libera_lod_band_for(values, (uint)bands.Length, distance, previous,
                    hysteresis, out band), "libera_lod_band_for");
            return band;
        }

        internal static int Band(Camera camera, LiberaFxLodLevels levels, Transform owner, int tier)
        {
            var frame = Time.frameCount;
            Prune(frame);
            var key = (owner.GetHashCode(), levels, camera.GetHashCode()); // GetHashCode = the instance id; GetInstanceID is an error on Unity 7.0
            var bands = levels.bands[Mathf.Clamp(tier, 0, LiberaFxLodLevels.TierCount - 1)];
            states.TryGetValue(key, out var state);
            var known = states.ContainsKey(key) && state.bandCount == bands.Length;
            if (known && state.frame == frame && state.overrideGeneration == overrideGeneration) return state.band;
            var previous = known ? state.band : -2; // LIBERA_LOD_NO_PREVIOUS_BAND
            var distance = DistanceOverride >= 0 ? DistanceOverride : Vector3.Distance(camera.transform.position, owner.position);
            var band = BandFor(bands, distance, previous, levels.hysteresis);
            states[key] = new State { band = band, frame = frame, bandCount = bands.Length, overrideGeneration = overrideGeneration };
            return band;
        }

        static void Prune(int frame)
        {
            if (prunedFrame == frame) return;
            prunedFrame = frame;
            stale.Clear();
            foreach (var pair in states)
                if (frame - pair.Value.frame > ForgetFrames) stale.Add(pair.Key);
            foreach (var key in stale) states.Remove(key);
        }

        /// <summary>Verification: forgets every camera.</summary>
        internal static void Reset() => states.Clear();
    }
}
