using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxEffect
    {
        // Named camera views (#94, docs/design/camera-views.md). Per view the package may declare the world
        // transform (16 lanes, row-major, columns Right, Up, Forward, Position), Valid, Projection (mode 0
        // perspective / 1 orthographic, vertical FOV in radians or orthographic height in metres, aspect, near)
        // and Cut. The Game view uses the base names; another view V appends ".V".
        // #139: Core decides cuts and writes the camera, Owner Matrix and discontinuity inputs (NativeFrameInputs); the
        // component samples Unity. The views are known by the numbers of their names (#593). Another camera than last frame is the engine's own cut.
        private readonly Dictionary<ulong, (bool draws, Camera camera)> namedViews = new Dictionary<ulong, (bool draws, Camera camera)>();
        private readonly Dictionary<ulong, Vector3> lastViewPositions = new Dictionary<ulong, Vector3>();
        private NativeFrameInputs frameInputs;
        private readonly LiberaFxSharedNameList frameInputViews = new LiberaFxSharedNameList();
        private int frameInputsFrame = -1;
        // #394: the Game view's camera is looked for only when the package or a Camera bounds box (TryGetGameViewPosition) needs it.
        private bool gameCameraNeeded, gameViewAsked;
        private bool lightNeeded; // #529
        private Camera[] viewCameras = Array.Empty<Camera>();

        [field: SerializeField]
        public Camera EffectCameraOverride { get; set; }

        /// <summary>
        /// Shows the effect to chosen cameras only: the Render View that it draws into in place of Game, for example "Left". Cameras whose
        /// Libera Render Views component lists it, and cameras given with SetCameraView, draw it. Empty: as its author made it. What the
        /// author drew into another view stays there. Set it before Play; a playing effect keeps its view.
        /// </summary>
        [field: SerializeField]
        public string RenderView { get; set; } = "";
        private LiberaFxName playView = LiberaFxRenderViewFilter.Game; // what a scope of Game draws into in this play

        /// <summary>A view moving farther than this (metres) in one frame reports Cut.</summary>
        [field: SerializeField, Min(0)]
        public float CameraCutDistance { get; set; } = 10;

        /// <summary>Supplies the camera for a named view (null removes it). "Game" is the effect's own camera.</summary>
        public void SetCameraView(string view, Camera camera)
        {
            if (string.IsNullOrEmpty(view)) throw new ArgumentException("A view needs a name.", nameof(view));
            var name = LiberaFxSharedNameList.Number(view);
            if (!camera || name == 0)
            {
                if (!namedViews.Remove(name)) return;
            }
            else if (namedViews.TryGetValue(name, out var before) && ReferenceEquals(before.camera, camera)) return;
            else namedViews[name] = (LiberaFxRenderViewFilter.Valid(view), camera);
            MapCameras(isActiveAndEnabled); // #128: the mapped camera draws view
        }

        /// <summary>
        /// The Game view position this effect published this frame (Camera bounds, #128), else the camera it would
        /// publish now.
        /// </summary>
        internal bool TryGetGameViewPosition(out Vector3 position)
        {
            gameViewAsked = true;
            if (lastViewPositions.TryGetValue(NativeFrameInputs.GameView, out position)) return true;
            var camera = ResolveEffectCamera();
            position = camera != null ? camera.transform.position : default;
            return camera != null;
        }

        // Called on Play: forgets the last playback's frames (its first frame only primes the detection) and reads the
        // views the package uses.
        private void BindCurrentCamera(NativeSpawnableHost current)
        {
            FindEffectCamera(); // #566: a camera that is on only while Play runs is remembered too
            frameInputs ??= new NativeFrameInputs();
            NativeInstance.Check(frameInputs.Reset());
            frameInputsFrame = -1;
            lastViewPositions.Clear();
            NativeInstance.Check(NativeFrameInputs.CameraViews(current, out var views));
            frameInputViews.Read(views);
            NativeInstance.Check(NativeFrameInputs.NeedsGameCamera(current, out gameCameraNeeded));
            NativeInstance.Check(NativeFrameInputs.NeedsLight(current, out lightNeeded));
        }

        /// <summary>#128: every camera this effect maps to a view (SetCameraView), which draws it if the name can be a Render View's.</summary>
        internal Dictionary<ulong, (bool draws, Camera camera)> MappedViews => namedViews;

        // An effect without a mapping is not in the list: starting and ending one does not make the lists of the cameras again.
        private void MapCameras(bool active) => LiberaFxRenderViewFilter.RegisterMapper(this, active && namedViews.Count > 0);

        /// <summary>
        /// The last camera of the Game view: it may be off by now. Null when it is gone. Kept on Play and by everyone who asks
        /// FindEffectCamera, as an effect whose package reads no camera does not look for it in every frame (#394).
        /// </summary>
        internal Camera LastEffectCamera { get; private set; }

        /// <summary>ResolveEffectCamera, and remembers the camera as the last one (#566).</summary>
        internal Camera FindEffectCamera()
        {
            var game = ResolveEffectCamera();
            if (game) LastEffectCamera = game;
            return game;
        }

        private Camera ResolveView(ulong view)
        {
            if (view == NativeFrameInputs.GameView) return FindEffectCamera();
            return namedViews.TryGetValue(view, out var named) && named.camera ? named.camera : null;
        }

        // The camera of the Game view: the override, the game camera of the main screen that Unity names as the current one, else of all
        // enabled game cameras that see the effect's layer the one drawn last. One that draws into a texture or on another display (#547)
        // counts only when no camera draws on the main screen, so a minimap or a mirror beside the player's camera changes nothing. Outside
        // the drawing Camera.current is still the camera that drew last, which can be such a camera.
        internal Camera ResolveEffectCamera()
        {
            if (EffectCameraOverride)
            {
                return EffectCameraOverride;
            }
            // #580: an effect shown to chosen cameras only reads the first of them.
            var chosen = LiberaFxRenderViewFilter.CameraFor(playView, null);
            if (chosen) return chosen;
            var rendering = Camera.current;
            if (rendering && rendering.cameraType != CameraType.Game) rendering = null;
            if (rendering && !rendering.targetTexture && rendering.targetDisplay == 0)
            {
                return rendering;
            }

            var count = Camera.allCamerasCount;
            if (count == 0)
            {
                return rendering;
            }
            if (viewCameras.Length < count)
            {
                viewCameras = new Camera[count];
            }
            Camera selected = null, elsewhere = null;
            count = Camera.GetAllCameras(viewCameras);
            for (var index = 0; index < count; ++index)
            {
                var candidate = viewCameras[index];
                viewCameras[index] = null;
                if (!candidate || candidate.cameraType != CameraType.Game || (candidate.cullingMask & (1 << gameObject.layer)) == 0)
                {
                    continue;
                }
                ref var best = ref (candidate.targetTexture || candidate.targetDisplay != 0 ? ref elsewhere : ref selected);
                if (!best || candidate.depth > best.depth)
                {
                    best = candidate;
                }
            }
            return selected ? selected : elsewhere ? elsewhere : rendering;
        }

        // Before every advance: samples the views and the owner once per frame and lets Core publish them. A frame
        // published twice (a shared step that falls back to a direct advance) writes the same values, cuts included.
        private NativeResult PublishCameraAndOwner(NativeSpawnableHost current)
        {
            frameInputs ??= new NativeFrameInputs();
            var scan = ScanOwnerPorts(current);
            if (scan != NativeResult.Ok) return scan;
            var frame = Time.frameCount;
            if (frame != frameInputsFrame || manualPreviewTime)
            {
                frameInputsFrame = frame;
                var result = frameInputs.Configure(CameraCutDistance, teleportDistance, detectReattach, detectCameraCut);
                if (result == NativeResult.Ok) result = frameInputs.BeginFrame();
                if (result == NativeResult.Ok && (gameCameraNeeded || gameViewAsked)) result = SampleView(NativeFrameInputs.GameView);
                for (var index = 0; index < frameInputViews.Count; ++index)
                {
                    var view = frameInputViews.Numbers[index];
                    if (result == NativeResult.Ok && view != 0 && view != NativeFrameInputs.GameView) result = SampleView(view);
                }
                if (result == NativeResult.Ok && lightNeeded) result = frameInputs.SetLight(LiberaSceneLight.Read(sceneLight));
                if (result == NativeResult.Ok) result = SampleOwner();
                if (result != NativeResult.Ok) return result;
            }
            return frameInputs.Publish(current);
        }

        private NativeResult SampleView(ulong view)
        {
            var camera = ResolveView(view);
            if (!camera)
            {
                lastViewPositions.Remove(view);
                return frameInputs.SetCamera(view, false, Matrix4x4.identity, 0, 0, 0, 0, 0);
            }
            lastViewPositions[view] = camera.transform.position;
            // Unscaled camera transform; Unity's field of view is vertical; lengths in Unity units.
            return frameInputs.SetCamera(view, true, Matrix4x4.TRS(camera.transform.position, camera.transform.rotation, Vector3.one),
                camera.orthographic ? 1 : 0, camera.orthographic ? camera.orthographicSize * 2 : camera.fieldOfView * Mathf.Deg2Rad,
                camera.aspect, camera.nearClipPlane, (uint)camera.GetHashCode());
        }

        // Owner Matrix (#92): this GameObject's transform; the number of its attachment detects re-attaching (#128).
        private NativeResult SampleOwner() => frameInputs.SetOwner(transform.localToWorldMatrix, attachment);

        private ulong attachment = 1;
        // Unity says it too when a parent of the parent changed (#647).
        private void OnTransformParentChanged() => ++attachment;
    }
}
