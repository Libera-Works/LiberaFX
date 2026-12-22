using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #285 per-camera evaluation (docs/design/camera-views.md "Per-view evaluation"). A view-dependent card (its Render
    // Graph reads the camera, or it sorts by View Depth / Distance) built on the CPU side for one camera would show that
    // camera's result to every camera. Such a card instead builds one copy of its render data per camera that draws it
    // (the enabled cameras and those rendered in the last two frames, through the card's layer, Render View and LOD), each with that camera's
    // view, and each copy's submissions show only to its camera (LiberaFxRenderSubmission.viewGroup, GroupOf). One
    // camera: no copy.
    internal static partial class LiberaFxLodViews
    {
        static readonly Dictionary<int, (Camera camera, int frame)> noted = new Dictionary<int, (Camera, int)>();
        static readonly List<int> staleCameras = new List<int>();

        sealed class CameraGrouping
        {
            internal int frame = -1;
            internal readonly List<Camera> cameras = new List<Camera>();
        }
        static readonly Dictionary<(int owner, LiberaFxDrawSort sort), CameraGrouping> cameraGroupings =
            new Dictionary<(int, LiberaFxDrawSort), CameraGrouping>();

        /// <summary>A camera renders this frame (the submission callbacks note every camera they draw for).</summary>
        internal static void NoteRendering(Camera camera)
        {
            if (camera && camera.cameraType != CameraType.Preview && camera.cameraType != CameraType.Reflection)
                noted[camera.GetHashCode()] = (camera, Time.frameCount);  // the object identity; GetInstanceID is an error on Unity 7.0
        }

        /// <summary>
        /// #285: splits the card per camera for this frame's build: its groups are the cameras that draw it (at least one
        /// group). Returns the group count.
        /// </summary>
        internal static int CameraGroups(LiberaFxDrawSort sort, Transform owner)
        {
            if (sort == null || !owner) return 1;
            var key = (owner.GetHashCode(), sort);
            if (!cameraGroupings.TryGetValue(key, out var grouping)) cameraGroupings[key] = grouping = new CameraGrouping();
            var frame = Time.frameCount;
            grouping.frame = frame;
            grouping.cameras.Clear();
            staleCameras.Clear();
            var layer = 1 << owner.gameObject.layer;
            void Consider(Camera camera)
            {
                if (!camera || camera.cameraType == CameraType.Preview || camera.cameraType == CameraType.Reflection ||
                    (camera.cullingMask & layer) == 0 || grouping.cameras.Contains(camera))
                    return;
                if (!LiberaFxRenderViewFilter.Draws(camera, sort.renderView) || !Draws(camera, sort, owner)) return;
                grouping.cameras.Add(camera);
            }
            // The enabled cameras (and Scene views), and cameras rendered by hand in the last two frames.
            foreach (var camera in RenderingCameras()) Consider(camera);
            foreach (var pair in noted)
            {
                if (!pair.Value.camera || frame - pair.Value.frame > 2) staleCameras.Add(pair.Key);
                else Consider(pair.Value.camera);
            }
            foreach (var id in staleCameras) noted.Remove(id);
            grouping.cameras.Sort((a, b) => a.GetHashCode().CompareTo(b.GetHashCode()));
            return Mathf.Max(1, grouping.cameras.Count);
        }

        static bool decalCamerasWarned;

        /// <summary>
        /// #285: a decal is one scene object for every camera (docs/site/decal-renderer.md): one whose Render Graph reads the
        /// camera (viewDependent) follows one of them. Warns once per run, naming the effect, when more than one camera of
        /// the game draws such a decal (the editor's Scene view is not counted).
        /// </summary>
        internal static void WarnDecalCameras(uint viewDependent, LiberaFxDrawSort sort, Transform owner)
        {
            if (decalCamerasWarned || (viewDependent & NativeDescriptions.ViewDependentPerCamera) == 0) return;
            if (CameraGroups(sort, owner) < 2) return;
            var cameras = 0;
            foreach (var camera in CameraGroupingOf(sort, owner).cameras)
                if (camera.cameraType != CameraType.SceneView) ++cameras;
            if (cameras < 2) return;
            decalCamerasWarned = true;
            Debug.LogWarning("LiberaFX: a Decal Renderer of '" + owner.name + "' reads the camera, and " + cameras +
                " cameras draw it. A decal follows one camera: every camera shows it as placed for that one.", owner);
        }

        static CameraGrouping CameraGroupingOf(LiberaFxDrawSort sort, Transform owner) =>
            sort != null && owner && cameraGroupings.TryGetValue((owner.GetHashCode(), sort), out var grouping) &&
            Time.frameCount - grouping.frame <= 1 ? grouping : null;

        /// <summary>#285: the camera the current build group is for (null when the card is not split per camera).</summary>
        internal static Camera BuildCamera(LiberaFxDrawSort sort, Transform owner)
        {
            var grouping = CameraGroupingOf(sort, owner);
            if (grouping == null || grouping.cameras.Count == 0) return null;
            return grouping.cameras[Mathf.Clamp(buildGroup, 0, grouping.cameras.Count - 1)];
        }

        // The camera's group of a card split per camera: its index, -1 when it does not draw the card; null when not split.
        static int? CameraGroupOf(Camera camera, LiberaFxDrawSort sort, Transform owner)
        {
            var grouping = CameraGroupingOf(sort, owner);
            if (grouping == null) return null;
            return camera ? grouping.cameras.IndexOf(camera) : -1;
        }

        static void ForgetCameraGroupings(int frame)
        {
            staleCameraGroupings.Clear();
            foreach (var pair in cameraGroupings)
                if (frame - pair.Value.frame > ForgetFrames) staleCameraGroupings.Add(pair.Key);
            foreach (var key in staleCameraGroupings) cameraGroupings.Remove(key);
        }
        static readonly List<(int, LiberaFxDrawSort)> staleCameraGroupings = new List<(int, LiberaFxDrawSort)>();
    }
}
