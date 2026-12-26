using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #146/#185 LOD per view in Unity (quality-lod.md §3.5): draws are submitted per camera, so a renderer whose entry is
    /// limited asks here, per camera, whether it draws. Core answers (NativeLod); here is what only Unity knows: the cameras,
    /// where they are, and what the budget or the game hides. The tier is the game's (LiberaFxQuality.Tier), else the profile's
    /// default, else High.
    /// </summary>
    internal static partial class LiberaFxLodViews
    {
        static int prunedFrame = -1;
        const int ForgetFrames = 60;

        /// <summary>#146/#185 editor preview: a fixed distance in metres every camera uses instead of its own (-1 = Auto);
        /// a change is seen at once, also within a frame whose bands were already decided.</summary>
        internal static double DistanceOverride { set => NativeLod.PreviewDistance(value); }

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

        static bool Hidden(Transform owner) =>
            LiberaFxSharedSimulation.HiddenByBudget(owner) || LiberaFxGameTags.HiddenByGame(owner); // #233 budget, #289 game Hidden

        static ulong ViewOf(Camera camera) => (uint)camera.GetHashCode(); // the instance id; GetInstanceID is an error on Unity 7.0

        static void Look(Camera camera, LiberaFxLodLevels levels, NativeLod.Draw draw, Transform owner)
        {
            EndFrame();
            NativeLod.Look(draw, ViewOf(camera), Vector3.Distance(camera.transform.position, owner.position), levels.unitsPerMetre);
        }

        /// <summary>Whether a renderer with this sort draws for camera (owner: the scope owner; null owner draws).</summary>
        internal static bool Draws(Camera camera, LiberaFxDrawSort sort, Transform owner)
        {
            if (Hidden(owner)) return false;
            var levels = sort?.lod;
            if (levels == null || sort.lodEntry < 0 || !camera || !owner) return true;
            var draw = levels.Draw(sort.lodEntry, owner, CurrentTier(levels));
            var reach = NativeLod.Reach(draw);
            if (reach != NativeLod.ByDistance) return reach == NativeLod.Always;
            Look(camera, levels, draw, owner);
            return NativeLod.Sees(draw, ViewOf(camera), out _);
        }

        /// <summary>#249: marks the renderer's entry as drawn with a material that reads LOD Fade (it then takes part in transition windows).</summary>
        internal static void MarkFades(LiberaFxDrawSort sort)
        {
            if (sort?.lod != null && sort.lodEntry >= 0) sort.lod.MarkFades(sort.lodEntry);
        }

        /// <summary>#249: the LOD Fade one camera sees for the renderer ((1, 1, 0, 0) when no window runs).</summary>
        internal static Vector4 FadeFor(Camera camera, LiberaFxDrawSort sort, Transform owner)
        {
            var levels = sort?.lod;
            if (levels == null || sort.lodEntry < 0 || !owner || !camera) return new Vector4(1, 1, 0, 0);
            NativeLod.Sees(levels.Draw(sort.lodEntry, owner, CurrentTier(levels)), ViewOf(camera), out var fade);
            return fade;
        }

        /// <summary>Verification: cameras decide their bands again (cameras moved within one editor frame).</summary>
        internal static void Redecide() => NativeLod.DecideAgain();

        /// <summary>#285: the camera's group of a card split per camera (0 when the card is not split).</summary>
        internal static int GroupOf(Camera camera, LiberaFxDrawSort sort, Transform owner) => CameraGroupOf(camera, sort, owner) ?? 0;

        /// <summary>#285: while it lives, BuildCamera gives that group's camera.</summary>
        internal static GroupScope BuildGroup(int group) => new GroupScope(group);

        internal readonly struct GroupScope : System.IDisposable
        {
            readonly int previous;
            internal GroupScope(int group) { previous = buildGroup; buildGroup = group; }
            public void Dispose() => buildGroup = previous;
        }

        static int buildGroup = -1;

        /// <summary>Whether some camera draws the entry now (engine objects that are not per camera).</summary>
        internal static bool DrawnAnywhere(LiberaFxDrawSort sort, Transform owner) => Builds(sort, owner);

        /// <summary>
        /// #236 (quality-lod.md §8.1.5): whether the renderer's render data must be built this frame, false when no camera
        /// draws it: never at the current tier, or no rendering camera's band (decided now, and kept for the frame, so the
        /// per-camera check agrees) nor a camera that drew it in the last two frames (cameras rendered by hand) has it.
        /// </summary>
        internal static bool Builds(LiberaFxDrawSort sort, Transform owner)
        {
            if (Hidden(owner)) return false;
            var levels = sort?.lod;
            if (levels == null || sort.lodEntry < 0 || !owner) return true;
            var draw = levels.Draw(sort.lodEntry, owner, CurrentTier(levels));
            var reach = NativeLod.Reach(draw);
            if (reach != NativeLod.ByDistance) return reach == NativeLod.Always;
            var layer = 1 << owner.gameObject.layer;
            foreach (var camera in RenderingCameras())
                if (camera && (camera.cullingMask & layer) != 0) Look(camera, levels, draw, owner);
            return NativeLod.Seen(draw);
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

        static void EndFrame()
        {
            var frame = Time.frameCount;
            if (prunedFrame == frame) return;
            prunedFrame = frame;
            NativeLod.EndFrame();
            ForgetCameraGroupings(frame);
        }

        /// <summary>Verification: forgets every camera.</summary>
        internal static void Reset()
        {
            NativeLod.ForgetAll();
            cameraGroupings.Clear();
            noted.Clear();
        }
    }
}
