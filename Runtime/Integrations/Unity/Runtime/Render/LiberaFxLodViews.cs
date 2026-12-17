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
        /// <summary>#249: the LOD transition window in seconds (0 = instant).</summary>
        internal readonly double transition;
        internal readonly double[][] bands;
        /// <summary>The project's default tier baked into the package: the tier while the game provides none.</summary>
        internal readonly int defaultTier;
        readonly bool[,] all;
        readonly ulong[,] masks;

        internal LiberaFxLodLevels(double hysteresis, double[][] bands, bool[,] all, ulong[,] masks,
            int defaultTier = (int)HostQualityTier.High, double transition = 0.5)
        {
            this.transition = transition;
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
    internal static partial class LiberaFxLodViews
    {
        struct State
        {
            internal int band, frame, bandCount, overrideGeneration;
            internal NativeDescriptions.NativeLodViewState view; // #249 band, the band it left, seconds since
            internal float time;
        }
        // #249: the entries (per scope) whose Render Graph reads LOD Fade: they keep drawing through the window.
        static readonly HashSet<(LiberaFxLodLevels levels, int entry)> fading = new HashSet<(LiberaFxLodLevels, int)>();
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
            if (LiberaFxSharedSimulation.HiddenByBudget(owner) || LiberaFxGameTags.HiddenByGame(owner)) return false; // #233 budget, #289 game Hidden
            var levels = sort?.lod;
            if (levels == null || sort.lodEntry < 0 || !camera || !owner) return true;
            var tier = CurrentTier(levels);
            if (!levels.Limited(sort.lodEntry, tier)) return true;
            Band(camera, levels, owner, tier);
            return Transition(levels, sort.lodEntry, tier, StateOf(camera, levels, owner), out _);
        }

        /// <summary>#249: marks the renderer's entry as reading LOD Fade (it then takes part in transition windows).</summary>
        internal static void MarkFades(LiberaFxDrawSort sort)
        {
            if (sort?.lod != null && sort.lodEntry >= 0) fading.Add((sort.lod, sort.lodEntry));
        }

        /// <summary>
        /// #249: the renderer's LOD Fade (fade, progress, direction, 0) this frame: the camera that shows it most among
        /// those that decided a band in the last two frames; (1, 1, 0, 0) when no window runs.
        /// </summary>
        internal static Vector4 LodFade(LiberaFxDrawSort sort, Transform owner)
        {
            var result = new Vector4(1, 1, 0, 0);
            var levels = sort?.lod;
            if (levels == null || sort.lodEntry < 0 || !owner) return result;
            // #285: render data built for one camera reads that camera's value.
            if (buildGroup >= 0 && BuildCamera(sort, owner) is { } own && own) return FadeFor(own, sort, owner);
            // §8.2.8: render data built for one group of cameras reads that group's value.
            if (buildGroup >= 0 && Groups(sort, owner) is { } grouped && buildGroup < grouped.values.Count)
                return grouped.values[buildGroup];
            var tier = CurrentTier(levels);
            var any = false;
            foreach (var pair in states)
                if (pair.Key.owner == owner.GetHashCode() && ReferenceEquals(pair.Key.levels, levels) &&
                    Time.frameCount - pair.Value.frame <= 2 &&
                    Transition(levels, sort.lodEntry, tier, pair.Value.view, out var fade) && (!any || fade.x > result.x))
                {
                    result = fade;
                    any = true;
                }
            return result;
        }

        /// <summary>#249: the LOD Fade one camera sees for the renderer ((1, 1, 0, 0) when no window runs).</summary>
        internal static Vector4 FadeFor(Camera camera, LiberaFxDrawSort sort, Transform owner)
        {
            var levels = sort?.lod;
            if (levels == null || sort.lodEntry < 0 || !owner || !camera) return new Vector4(1, 1, 0, 0);
            Transition(levels, sort.lodEntry, CurrentTier(levels), StateOf(camera, levels, owner), out var fade);
            return fade;
        }

        /// <summary>
        /// #249 (quality-lod.md §8.2.8): how many groups of cameras (by the LOD Fade they see; at most 4, a fifth value joins
        /// the nearest) draw the renderer this frame, among those that decided a band in the last two frames. Decided once per
        /// frame, so the render data built for a group and the cameras it shows to agree.
        /// </summary>
        internal static int FadeGroups(LiberaFxDrawSort sort, Transform owner) => Groups(sort, owner, true)?.values.Count ?? 1;

        /// <summary>Verification: cameras decide their bands again (cameras moved within one editor frame).</summary>
        internal static void Redecide() => overrideGeneration++;

        /// <summary>#249: the group of camera for the renderer this frame (0 for a camera not grouped).</summary>
        internal static int GroupOf(Camera camera, LiberaFxDrawSort sort, Transform owner) =>
            CameraGroupOf(camera, sort, owner) is int own ? own : // #285 split per camera
            camera && Groups(sort, owner) is { } grouped && grouped.cameras.TryGetValue(camera.GetHashCode(), out var group) ? group : 0;

        /// <summary>#249: while it lives, LodFade gives that group's value (-1: the strongest camera's).</summary>
        internal static GroupScope BuildGroup(int group) => new GroupScope(group);

        internal readonly struct GroupScope : System.IDisposable
        {
            readonly int previous;
            internal GroupScope(int group) { previous = buildGroup; buildGroup = group; }
            public void Dispose() => buildGroup = previous;
        }

        sealed class FadeGrouping
        {
            internal int frame = -1;
            internal readonly List<Vector4> values = new List<Vector4>();
            internal readonly Dictionary<int, int> cameras = new Dictionary<int, int>();
        }
        const int MaxFadeGroups = 4; // kLbMaxLodFadeVariants
        static int buildGroup = -1;
        static readonly Dictionary<(int owner, LiberaFxLodLevels levels, int entry), FadeGrouping> groupings =
            new Dictionary<(int, LiberaFxLodLevels, int), FadeGrouping>();

        // regroup: the build asks (once per build); submissions and LodFade read what that build decided.
        static FadeGrouping Groups(LiberaFxDrawSort sort, Transform owner, bool regroup = false)
        {
            var levels = sort?.lod;
            if (levels == null || sort.lodEntry < 0 || !owner || !fading.Contains((levels, sort.lodEntry))) return null;
            var key = (owner.GetHashCode(), levels, sort.lodEntry);
            if (!groupings.TryGetValue(key, out var grouping)) groupings[key] = grouping = new FadeGrouping();
            var frame = Time.frameCount;
            if (grouping.frame == frame && !regroup) return grouping;
            grouping.frame = frame;
            grouping.values.Clear();
            grouping.cameras.Clear();
            var tier = CurrentTier(levels);
            foreach (var pair in states)
            {
                if (pair.Key.owner != key.Item1 || !ReferenceEquals(pair.Key.levels, levels) || frame - pair.Value.frame > 2 ||
                    !Transition(levels, sort.lodEntry, tier, pair.Value.view, out var fade))
                    continue;
                var group = grouping.values.IndexOf(fade);
                if (group < 0 && grouping.values.Count < MaxFadeGroups)
                {
                    group = grouping.values.Count;
                    grouping.values.Add(fade);
                }
                else if (group < 0)
                {
                    group = 0;
                    for (var index = 1; index < grouping.values.Count; ++index)
                        if (Mathf.Abs(grouping.values[index].x - fade.x) < Mathf.Abs(grouping.values[group].x - fade.x)) group = index;
                }
                grouping.cameras[pair.Key.camera] = group;
            }
            if (grouping.values.Count == 0) grouping.values.Add(new Vector4(1, 1, 0, 0));
            return grouping;
        }

        // Core's transition rule (LbDrawLevels.h transition): drawn in the band, or going out inside the window.
        static bool Transition(LiberaFxLodLevels levels, int entry, int tier, NativeDescriptions.NativeLodViewState view,
            out Vector4 fade)
        {
            var window = fading.Contains((levels, entry)) ? levels.transition : 0;
            var now = levels.Enabled(entry, tier, view.band);
            var before = levels.Enabled(entry, tier, view.fromBand);
            if (!(window > 0) || view.elapsed >= window || now == before || view.fromBand == -2)
            {
                fade = new Vector4(now ? 1 : 0, 1, 0, 0);
                return now;
            }
            var progress = (float)System.Math.Min(1.0, System.Math.Max(0.0, view.elapsed / window));
            fade = new Vector4(now ? progress : 1 - progress, progress, now ? 1 : -1, 0);
            return true;
        }

        static NativeDescriptions.NativeLodViewState StateOf(Camera camera, LiberaFxLodLevels levels, Transform owner) =>
            states.TryGetValue((owner.GetHashCode(), levels, camera.GetHashCode()), out var state) ? state.view
                : new NativeDescriptions.NativeLodViewState { band = -2, fromBand = -2, elapsed = 1e30 };

        /// <summary>Whether some camera drew the entry in the last two frames (engine objects that are not per camera).</summary>
        internal static bool DrawnAnywhere(LiberaFxDrawSort sort, Transform owner)
        {
            if (LiberaFxSharedSimulation.HiddenByBudget(owner) || LiberaFxGameTags.HiddenByGame(owner)) return false; // #233 budget, #289 game Hidden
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
                    any |= Transition(levels, sort.lodEntry, tier, pair.Value.view, out _);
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
            if (LiberaFxSharedSimulation.HiddenByBudget(owner) || LiberaFxGameTags.HiddenByGame(owner)) return false; // #233 budget, #289 game Hidden
            var levels = sort?.lod;
            // Render Texture slot draws are drawn by Libera's own pass, not per camera: they keep building.
            if (levels == null || sort.lodEntry < 0 || !owner || !string.IsNullOrEmpty(sort.slot)) return true;
            var tier = CurrentTier(levels);
            if (!levels.Limited(sort.lodEntry, tier)) return true;
            if (levels.Never(sort.lodEntry, tier)) return false;
            var layer = 1 << owner.gameObject.layer;
            foreach (var camera in RenderingCameras())
                if (camera && (camera.cullingMask & layer) != 0)
                {
                    Band(camera, levels, owner, tier);
                    if (Transition(levels, sort.lodEntry, tier, StateOf(camera, levels, owner), out _)) return true;
                }
            var frame = Time.frameCount;
            foreach (var pair in states)
                if (pair.Key.owner == owner.GetHashCode() && ReferenceEquals(pair.Key.levels, levels) && frame - pair.Value.frame <= 2 &&
                    Transition(levels, sort.lodEntry, tier, pair.Value.view, out _))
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

        internal static unsafe int Band(Camera camera, LiberaFxLodLevels levels, Transform owner, int tier)
        {
            var frame = Time.frameCount;
            Prune(frame);
            var key = (owner.GetHashCode(), levels, camera.GetHashCode()); // GetHashCode = the instance id; GetInstanceID is an error on Unity 7.0
            var bands = levels.bands[Mathf.Clamp(tier, 0, LiberaFxLodLevels.TierCount - 1)];
            states.TryGetValue(key, out var state);
            var known = states.ContainsKey(key) && state.bandCount == bands.Length;
            if (known && state.frame == frame && state.overrideGeneration == overrideGeneration) return state.band;
            var distance = DistanceOverride >= 0 ? DistanceOverride : Vector3.Distance(camera.transform.position, owner.position);
            // #249: Core's step (hysteresis and the transition window) on the real clock; a new state starts no window.
            var view = known ? state.view : new NativeDescriptions.NativeLodViewState { band = -2, fromBand = -2, elapsed = 1e30 };
            var now = Time.unscaledTime;
            var delta = known ? System.Math.Max(0.0, now - state.time) : 0.0;
            int band;
            fixed (double* values = bands)
                NativeDescriptions.Require(NativeDescriptions.libera_lod_view_step(values, (uint)bands.Length, distance,
                    levels.hysteresis, delta, levels.transition, ref view, out band), "libera_lod_view_step");
            states[key] = new State
            {
                band = band, frame = frame, bandCount = bands.Length, overrideGeneration = overrideGeneration, view = view, time = now
            };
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
            staleGroupings.Clear();
            foreach (var pair in groupings)
                if (frame - pair.Value.frame > ForgetFrames) staleGroupings.Add(pair.Key);
            foreach (var key in staleGroupings) groupings.Remove(key);
            ForgetCameraGroupings(frame);
        }
        static readonly List<(int, LiberaFxLodLevels, int)> staleGroupings = new List<(int, LiberaFxLodLevels, int)>();

        /// <summary>Verification: forgets every camera.</summary>
        internal static void Reset()
        {
            states.Clear();
            fading.Clear();
            groupings.Clear();
            cameraGroupings.Clear();
            noted.Clear();
        }
    }
}
