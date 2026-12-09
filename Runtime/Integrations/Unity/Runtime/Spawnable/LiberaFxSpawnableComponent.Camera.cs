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
        }

        private void BindCurrentCamera(NativeSpawnableHost current)
        {
            cameraPorts.Clear();
            for (var index = 0u; ; ++index)
            {
                var result = current.GetGameIoPortName(index, out var name);
                if (result == NativeResult.InvalidArgument)
                {
                    return;
                }
                NativeInstance.Check(result);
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
                        var position = camera.transform.position;
                        cut = lastViewCameras.TryGetValue(port.View, out var previousCamera) && previousCamera != camera ||
                              lastViewPositions.TryGetValue(port.View, out var previous) &&
                              (position - previous).magnitude / metres > CameraCutDistance;
                    }
                }
                NativeResult result;
                switch (port.Field)
                {
                    case CameraField.Matrix:
                    {
                        // Unscaled camera transform; without a camera the matrix is all zero.
                        var matrix = camera
                            ? Matrix4x4.TRS(camera.transform.position, camera.transform.rotation, Vector3.one)
                            : Matrix4x4.zero;
                        var host = new double[16];
                        for (var row = 0; row < 4; ++row)
                        for (var column = 0; column < 4; ++column)
                            host[row * 4 + column] = matrix[row, column];
                        var canonical = camera ? current.CoordinateBasis.Convert(SpatialValueKind.Transform, false, host) : host;
                        Array.Copy(canonical, cameraLanes, 16);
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
