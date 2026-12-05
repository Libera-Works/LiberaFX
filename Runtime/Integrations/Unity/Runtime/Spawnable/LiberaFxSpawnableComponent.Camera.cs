using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxSpawnableComponent
    {
        // Current Camera V2: the camera world transform (16 lanes, row-major,
        // column vectors: Right, Up, Forward, Position) and a separate Valid flag.
        private const string CurrentCameraProperty = "__LFX_CAMERA_V2";
        private const string CurrentCameraValidProperty = "__LFX_CAMERA_VALID_V2";
        private readonly double[] currentCameraLanes = new double[16];
        private readonly double[] currentCameraValid = new double[1];
        private Camera[] viewCameras = Array.Empty<Camera>();
        private bool usesCurrentCamera;
        private bool usesCurrentCameraValid;

        [field: SerializeField]
        public Camera EffectCameraOverride { get; set; }

        private void BindCurrentCamera(NativeSpawnableHost current)
        {
            usesCurrentCamera = false;
            usesCurrentCameraValid = false;
            for (var index = 0u; ; ++index)
            {
                var result = current.GetGameIoPortName(index, out var name);
                if (result == NativeResult.InvalidArgument)
                {
                    return;
                }
                NativeInstance.Check(result);
                usesCurrentCamera |= name == CurrentCameraProperty;
                usesCurrentCameraValid |= name == CurrentCameraValidProperty;
            }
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
            if (!usesCurrentCamera && !usesCurrentCameraValid)
            {
                return NativeResult.Ok;
            }
            var camera = ResolveEffectCamera();
            if (usesCurrentCamera)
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
                Array.Copy(canonical, currentCameraLanes, 16);
                var result = current.SetGameProperty(CurrentCameraProperty, currentCameraLanes);
                if (result != NativeResult.Ok)
                {
                    return result;
                }
            }
            if (!usesCurrentCameraValid)
            {
                return NativeResult.Ok;
            }
            currentCameraValid[0] = camera ? 1 : 0;
            return current.SetGameProperty(CurrentCameraValidProperty, currentCameraValid);
        }
    }
}
