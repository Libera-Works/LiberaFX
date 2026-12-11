using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxSpawnableComponent
    {
        // Named camera views (#94, docs/design/camera-views.md). Per view the package may declare the world
        // transform (16 lanes, row-major, columns Right, Up, Forward, Position), Valid, Projection (mode 0
        // perspective / 1 orthographic, vertical FOV in radians or orthographic height in metres, aspect, near)
        // and Cut. The Game view uses the base names; another view V appends ".V".
        private const string CameraPrefix = "__LFX_CAMERA";
        private enum CameraField { Matrix, Valid, Projection, Cut }
        private readonly struct CameraPort
        {
            public readonly string Name, View;
            public readonly CameraField Field;
            public CameraPort(string name, string view, CameraField field) { Name = name; View = view; Field = field; }
        }
        private readonly List<CameraPort> cameraPorts = new List<CameraPort>();
        private readonly Dictionary<string, Camera> namedViews = new Dictionary<string, Camera>(StringComparer.Ordinal);
        private readonly Dictionary<string, Vector3> lastViewPositions = new Dictionary<string, Vector3>(StringComparer.Ordinal);
        private readonly Dictionary<string, Camera> lastViewCameras = new Dictionary<string, Camera>(StringComparer.Ordinal);
        private readonly double[] cameraLanes = new double[16];
        private readonly double[] cameraScalar = new double[1];
        private readonly double[] cameraProjection = new double[4];
        private Camera[] viewCameras = Array.Empty<Camera>();

        [field: SerializeField]
        public Camera EffectCameraOverride { get; set; }

        /// <summary>The camera for the "Menu" view, e.g. an orthographic overlay camera that draws the menu.</summary>
        [field: SerializeField]
        public Camera MenuCamera { get; set; }

        /// <summary>A view moving farther than this (metres) in one frame reports Cut.</summary>
        [field: SerializeField, Min(0)]
        public float CameraCutDistance { get; set; } = 10;

        /// <summary>Supplies the camera for a named view (null removes it). "Game" and "Menu" have their own fields.</summary>
        public void SetCameraView(string view, Camera camera)
        {
            if (string.IsNullOrEmpty(view)) throw new ArgumentException("A view needs a name.", nameof(view));
            if (camera) namedViews[view] = camera; else namedViews.Remove(view);
            LiberaFxRenderViewFilter.RegisterMapper(this, isActiveAndEnabled); // #128: the mapped camera draws view
        }

        /// <summary>
        /// The Game view position this effect published this frame (Camera bounds, #128), else the camera it would
        /// publish now.
        /// </summary>
        internal bool TryGetGameViewPosition(out Vector3 position)
        {
            if (lastViewPositions.TryGetValue("Game", out position)) return true;
            var camera = ResolveEffectCamera();
            position = camera != null ? camera.transform.position : default;
            return camera != null;
        }

        // A view cut: another camera than last frame, or a move farther than CameraCutDistance metres.
        private bool IsCameraCut(Camera previousCamera, Vector3 previousPosition, Camera camera, double metres) =>
            previousCamera != camera || (camera.transform.position - previousPosition).magnitude / metres > CameraCutDistance;

        // A host-space transform as Game I/O Matrix lanes (row-major, columns Right, Up, Forward, Position) in effect space.
        private static double[] EffectTransformLanes(NativeSpawnableHost current, Matrix4x4 matrix)
        {
            var host = new double[16];
            for (var row = 0; row < 4; ++row)
            for (var column = 0; column < 4; ++column)
                host[row * 4 + column] = matrix[row, column];
            return current.CoordinateBasis.Convert(SpatialValueKind.Transform, false, host);
        }

        // The unscaled camera transform the camera properties publish.
        private static Matrix4x4 CameraTransform(Camera camera) =>
            Matrix4x4.TRS(camera.transform.position, camera.transform.rotation, Vector3.one);

        private void BindCurrentCamera(NativeSpawnableHost current)
        {
            cameraPorts.Clear();
            ResetOwnerDiscontinuity();
            for (var index = 0u; ; ++index)
            {
                var result = current.GetGameIoPortName(index, out var name);
                if (result == NativeResult.InvalidArgument)
                {
                    return;
                }
                NativeInstance.Check(result);
                if (BindDiscontinuityPort(name)) continue;
                if (!name.StartsWith(CameraPrefix, StringComparison.Ordinal)) continue;
                var dot = name.IndexOf('.');
                var baseName = dot < 0 ? name : name.Substring(0, dot);
                var view = dot < 0 ? "Game" : name.Substring(dot + 1);
                CameraField field;
                switch (baseName)
                {
                    case CameraPrefix: field = CameraField.Matrix; break;
                    case CameraPrefix + "_VALID": field = CameraField.Valid; break;
                    case CameraPrefix + "_PROJECTION": field = CameraField.Projection; break;
                    case CameraPrefix + "_CUT": field = CameraField.Cut; break;
                    default: continue;
                }
                cameraPorts.Add(new CameraPort(name, view, field));
            }
        }

        /// <summary>#128: every camera this effect maps to a view (MenuCamera = "Menu", SetCameraView), which draws it.</summary>
        internal void ForEachMappedView(Action<string, Camera> visit)
        {
            if (MenuCamera) visit("Menu", MenuCamera);
            foreach (var pair in namedViews) visit(pair.Key, pair.Value);
        }

        private Camera ResolveView(string view)
        {
            if (view == "Game") return ResolveEffectCamera();
            if (view == "Menu" && MenuCamera) return MenuCamera;
            return namedViews.TryGetValue(view, out var camera) && camera ? camera : null;
        }

        private Camera ResolveEffectCamera()
        {
            if (EffectCameraOverride)
            {
                return EffectCameraOverride;
            }
            var rendering = Camera.current;
            if (rendering && rendering.cameraType == CameraType.Game)
            {
                return rendering;
            }

            var count = Camera.allCamerasCount;
            if (count == 0)
            {
                return null;
            }
            if (viewCameras.Length < count)
            {
                viewCameras = new Camera[count];
            }
            Camera selected = null;
            count = Camera.GetAllCameras(viewCameras);
            for (var index = 0; index < count; ++index)
            {
                var candidate = viewCameras[index];
                viewCameras[index] = null;
                if (!candidate || candidate.cameraType != CameraType.Game || candidate.targetTexture ||
                    candidate.targetDisplay != 0 || (candidate.cullingMask & (1 << gameObject.layer)) == 0)
                {
                    continue;
                }
                if (!selected || candidate.depth > selected.depth)
                {
                    selected = candidate;
                }
            }
            return selected;
        }

        private NativeResult PublishCurrentCamera(NativeSpawnableHost current)
        {
            if (cameraPorts.Count == 0)
            {
                return NativeResult.Ok;
            }
            var metres = current.CoordinateBasis.unitsPerMetre > 0 ? current.CoordinateBasis.unitsPerMetre : 1;
            string resolvedView = null;
            Camera camera = null;
            var cut = false;
            foreach (var port in cameraPorts)
            {
                if (!string.Equals(port.View, resolvedView, StringComparison.Ordinal))
                {
                    resolvedView = port.View;
                    camera = ResolveView(port.View);
                    cut = false;
                    if (camera)
                    {
                        cut = lastViewCameras.TryGetValue(port.View, out var previousCamera) &&
                              lastViewPositions.TryGetValue(port.View, out var previous) &&
                              IsCameraCut(previousCamera, previous, camera, metres);
                    }
                }
                NativeResult result;
                switch (port.Field)
                {
                    case CameraField.Matrix:
                    {
                        // Unscaled camera transform; without a camera the matrix is all zero.
                        if (camera) Array.Copy(EffectTransformLanes(current, CameraTransform(camera)), cameraLanes, 16);
                        else Array.Clear(cameraLanes, 0, 16);
                        result = current.SetGameProperty(port.Name, cameraLanes);
                        break;
                    }
                    case CameraField.Projection:
                        cameraProjection[0] = camera && camera.orthographic ? 1 : 0;
                        cameraProjection[1] = !camera ? 0 : camera.orthographic ? camera.orthographicSize * 2 / metres : camera.fieldOfView * Mathf.Deg2Rad;
                        cameraProjection[2] = camera ? camera.aspect : 0;
                        cameraProjection[3] = camera ? camera.nearClipPlane / metres : 0;
                        result = current.SetGameProperty(port.Name, cameraProjection);
                        break;
                    case CameraField.Cut:
                        cameraScalar[0] = cut ? 1 : 0;
                        result = current.SetGameProperty(port.Name, cameraScalar);
                        break;
                    default:
                        cameraScalar[0] = camera ? 1 : 0;
                        result = current.SetGameProperty(port.Name, cameraScalar);
                        break;
                }
                if (result != NativeResult.Ok)
                {
                    return result;
                }
            }
            foreach (var port in cameraPorts)
            {
                var camera2 = ResolveView(port.View);
                if (camera2)
                {
                    lastViewPositions[port.View] = camera2.transform.position;
                    lastViewCameras[port.View] = camera2;
                }
                else
                {
                    lastViewPositions.Remove(port.View);
                    lastViewCameras.Remove(port.View);
                }
            }
            return NativeResult.Ok;
        }
    }
}
