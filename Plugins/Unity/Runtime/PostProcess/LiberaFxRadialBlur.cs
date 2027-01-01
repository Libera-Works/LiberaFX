using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #556 (docs/design/post-process.md §10): the places of the radial blur that one camera sees, and the buffer that adds them up: a quarter of
    /// the view in each direction, there only while something blurs. Its first row is the top of the view on every device.
    /// </summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    internal sealed class LiberaFxRadialBlur
    {
        internal const int DefaultTaps = LiberaNative.LIBERA_RADIAL_BLUR_DEFAULT_TAPS, FewestTaps = LiberaNative.LIBERA_RADIAL_BLUR_FEWEST_TAPS,
            MostTaps = LiberaNative.LIBERA_RADIAL_BLUR_MOST_TAPS;
        const int PlacesPerDraw = 64, RowsPerPlace = 3, Part = 4; // snippets/unity-buffer.hlsl

        static readonly int PointsId = Shader.PropertyToID("_LiberaRadialBlurPoints");
        static readonly int ViewId = Shader.PropertyToID("_View");
        static readonly int DepthReadId = Shader.PropertyToID("_DepthRead");
        static readonly int DepthMapId = Shader.PropertyToID("_DepthMap");
        static readonly int BufferId = Shader.PropertyToID("_LiberaRadialBlur");
        static readonly int LookId = Shader.PropertyToID("_LiberaRadialBlurLook"); // opacity, taps
        static readonly int SceneReadId = Shader.PropertyToID("_LiberaRadialBlurDepthRead");
        static readonly List<NativeRadialBlurPoint> asked = new List<NativeRadialBlurPoint>();
        static readonly Vector4[] drawn = new Vector4[PlacesPerDraw * RowsPerPlace];
        static NativeRadialBlurPoint[] points = new NativeRadialBlurPoint[32];
        static Material material;

        Vector4[] rows = new Vector4[PlacesPerDraw * RowsPerPlace]; // libera_radial_blur_rows
        int used;
        MaterialPropertyBlock block;
        RenderTexture buffer;
        Vector4 depthRead;
        float opacity, taps, aspect;

        internal bool IsOn => used != 0;

        /// <summary>A place wants to know what stands in front of it.</summary>
        internal bool NeedsDepth { get; private set; }

        /// <summary>Before the camera renders, after LiberaFxPostProcess.CollectModules looked at the camera. summary: the largest strength and
        /// the average centre, for a material of the game that knows one centre.</summary>
        internal unsafe bool Prepare(Camera camera, float weight, int wantedTaps, out Vector3 summary)
        {
            summary = default;
            used = 0;
            NeedsDepth = false;
            LiberaFxPostProcess.CollectRadialBlur(asked);
            if (asked.Count != 0)
            {
                if (points.Length < asked.Count) points = new NativeRadialBlurPoint[Mathf.NextPowerOfTwo(asked.Count)];
                asked.CopyTo(points);
                uint count;
                NativeResult result;
                var all = stackalloc float[4];
                fixed (NativeRadialBlurPoint* both = points)
                    result = LiberaNative.libera_radial_blur_merge_points(both, (uint)asked.Count, weight, both, (uint)points.Length, out count, all);
                if (result != NativeResult.Ok) count = 0;
                used = (int)count * RowsPerPlace;
                if (rows.Length < used) rows = new Vector4[Mathf.NextPowerOfTwo(used)];
                fixed (NativeRadialBlurPoint* from = points)
                fixed (Vector4* to = rows)
                    LiberaNative.libera_radial_blur_rows(from, count, (float*)to);
                for (var index = 0; index < count; ++index) NeedsDepth |= points[index].depth > 0;
                opacity = all[0];
                summary = new Vector3(all[1], all[2], all[3]);
            }
            if (!IsOn)
            {
                Release();
                return false;
            }
            taps = Mathf.Clamp(wantedTaps, FewestTaps, MostTaps);
            aspect = camera.aspect;
            depthRead = DepthRead(camera);
            int width = Mathf.Max((camera.pixelWidth + Part - 1) / Part, 1), height = Mathf.Max((camera.pixelHeight + Part - 1) / Part, 1);
            if (buffer && (buffer.width != width || buffer.height != height)) Release();
            if (!buffer)
            {
                buffer = new RenderTexture(width, height, 0, RenderTextureFormat.ARGBHalf, RenderTextureReadWrite.Linear)
                {
                    name = "LIBERA FX Radial Blur", filterMode = FilterMode.Bilinear, wrapMode = TextureWrapMode.Clamp, hideFlags = HideFlags.HideAndDontSave,
                };
                buffer.Create();
            }
            return true;
        }

        // LiberaRadialBlurDistance in RadialBlurMath.lsl: from what the depth texture holds to metres.
        static Vector4 DepthRead(Camera camera)
        {
            float near = camera.nearClipPlane, far = camera.farClipPlane;
            var turned = SystemInfo.usesReversedZBuffer;
            if (camera.orthographic) return turned ? new Vector4(near - far, far / (near - far), 1, 0) : new Vector4(far - near, near / (far - near), 1, 0);
            return turned ? new Vector4(near * far / (far - near), near / (far - near), 0, 0) : new Vector4(near * far / (near - far), far / (near - far), 0, 0);
        }

        /// <summary>Draws the places. hasDepth: _CameraDepthTexture is this camera's; without it nothing stands in front.</summary>
        internal void Draw(CommandBuffer commands, bool hasDepth)
        {
            if (!IsOn || !buffer) return;
            if (!material) material = new Material(Resources.Load<Shader>("LiberaRadialBlurBuffer")) { hideFlags = HideFlags.HideAndDontSave };
            block ??= new MaterialPropertyBlock();
            commands.SetRenderTarget(buffer);
            commands.ClearRenderTarget(false, true, Color.clear);
            for (var first = 0; first < used; first += drawn.Length)
            {
                var count = Mathf.Min(used - first, drawn.Length);
                System.Array.Copy(rows, first, drawn, 0, count);
                if (!hasDepth)
                    for (var row = 2; row < count; row += RowsPerPlace) drawn[row].x = 0;
                block.SetVectorArray(PointsId, drawn);
                block.SetVector(ViewId, new Vector4(1f / buffer.width, 1f / buffer.height, aspect, SystemInfo.graphicsUVStartsAtTop ? -1 : 1));
                block.SetVector(DepthReadId, depthRead);
                block.SetVector(DepthMapId, new Vector4(1, -1, 0, 1)); // Unity's textures begin with the bottom row
                commands.DrawProcedural(Matrix4x4.identity, material, 0, MeshTopology.Triangles, count / RowsPerPlace * 6, 1, block);
            }
            commands.SetGlobalTexture(BufferId, buffer);
        }

        /// <summary>What the material reads; the buffer is empty until Draw.</summary>
        internal void Record(CommandBuffer commands)
        {
            commands.SetGlobalTexture(BufferId, Texture2D.blackTexture);
            commands.SetGlobalVector(LookId, new Vector4(opacity, taps, 0, 0));
            commands.SetGlobalVector(SceneReadId, depthRead);
        }

        internal void Release()
        {
            used = 0;
            if (!buffer) return;
            buffer.Release();
            if (Application.isPlaying) UnityEngine.Object.Destroy(buffer);
            else UnityEngine.Object.DestroyImmediate(buffer);
            buffer = null;
        }
    }
}
