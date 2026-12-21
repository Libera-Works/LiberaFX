using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // Scene Depth for GPU particles (world-layers.md W7c): one linear view-depth texture
    // (R32F, Unity units, 0 where nothing was drawn) that programs read through their
    // SceneDepth slot (ops 55/56). The latest capture wins; particles read it on their next
    // simulation step (one frame late), as on Unreal.
    //
    // Capture(camera) linearizes the camera's depth texture after the camera renders (added
    // automatically for the main camera when a program reads Scene Depth). Custom pipelines can
    // call Linearize from their own pass instead.
    //
    // #175 CPU particles (Collide Scene Depth): while the shared world asks for it (CpuWanted), each linearization
    // also writes a small copy (at most CpuSide texels a side, every step-th texel) that AsyncGPUReadback returns a
    // frame or two later; the shared world hands the newest one to Core.
    public static class LiberaFxSceneDepth
    {
        internal const int CpuSide = 256;
        internal sealed class CpuImage
        {
            internal float[] depth;
            internal int width, height;
            internal readonly double[] camera = new double[16]; // row-major, columns Right, Up, Forward, Position
            internal double p00, p11;
        }
        internal static bool CpuWanted;
        static RenderTexture cpuCopy;
        static bool cpuInFlight;
        static CpuImage cpuLatest;

        static RenderTexture texture;
        static Matrix4x4 worldToView = Matrix4x4.identity; // view x right, y up, z forward
        static float p00, p11;
        static ComputeShader linearize;
        static Camera captured;
        static bool supplied; // SetForTest / a custom pipeline owns the depth
        static CommandBuffer commands;
        static readonly int CameraDepthTextureId = Shader.PropertyToID("_CameraDepthTexture");

        public static RenderTexture Texture => texture;
        // Whether something already supplies the depth (a captured camera or SetForTest).
        public static bool HasSource => supplied || captured;
        public static bool IsValid => texture != null && p00 > 0 && p11 > 0;

        // The four mapping rows of a SceneDepth slot: simulation space to view rows, then
        // (P00, P11, depth scale, 1 / width). All zero (nothing collides) without depth.
        internal static bool Mapping(Matrix4x4 simulationToWorld, out Vector4 r0, out Vector4 r1, out Vector4 r2, out Vector4 r3)
        {
            r0 = r1 = r2 = r3 = Vector4.zero;
            if (!IsValid) return false;
            var toView = worldToView * simulationToWorld;
            r0 = toView.GetRow(0);
            r1 = toView.GetRow(1);
            r2 = toView.GetRow(2);
            r3 = new Vector4(p00, p11, 1, 1f / texture.width);
            return true;
        }

        // Linearizes this camera's depth texture after it renders, every frame (built-in pipeline:
        // Camera.onPostRender; scriptable pipelines: endCameraRendering with the depth texture enabled).
        public static void Capture(Camera camera)
        {
            if (captured == camera && commands != null) return;
            Release();
            if (!camera || !EnsureShader()) return;
            camera.depthTextureMode |= DepthTextureMode.Depth;
            captured = camera;
            commands = new CommandBuffer { name = "LIBERA FX Scene Depth" };
            Camera.onPostRender += Rendered;
            RenderPipelineManager.endCameraRendering += RenderedScriptable;
        }

        static void RenderedScriptable(ScriptableRenderContext context, Camera camera) => Rendered(camera);

        static void Rendered(Camera camera)
        {
            if (camera != captured || commands == null) return;
            var depth = Shader.GetGlobalTexture(CameraDepthTextureId);
            if (!depth) return;
            commands.Clear();
            Linearize(commands, new RenderTargetIdentifier(depth), camera, Mathf.Min(depth.width, camera.pixelWidth), Mathf.Min(depth.height, camera.pixelHeight));
            Graphics.ExecuteCommandBuffer(commands);
        }

        // Records the linearization of a device depth texture seen by camera.
        public static void Linearize(CommandBuffer commands, RenderTargetIdentifier depth, Camera camera, int width, int height)
        {
            if (!EnsureShader() || width <= 0 || height <= 0) return;
            if (captured == null) supplied = true;
            Ensure(width, height);
            float near = camera.nearClipPlane, far = camera.farClipPlane;
            var reversed = SystemInfo.usesReversedZBuffer;
            // Eye depth = 1 / (z * d + w) (Unity's _ZBufferParams); the kernel computes d * x + y + 1 / (d * z - w).
            var zx = reversed ? -1 + far / near : 1 - far / near;
            var zy = reversed ? 1 : far / near;
            var kernel = linearize.FindKernel("Linearize");
            commands.SetComputeTextureParam(linearize, kernel, "_Depth", depth);
            commands.SetComputeTextureParam(linearize, kernel, "_Output", texture);
            commands.SetComputeIntParams(linearize, "_Size", width, height, 0, 0);
            commands.SetComputeVectorParam(linearize, "_Transform", new Vector4(0, 0, zx / far, -zy / far));
            commands.SetComputeVectorParam(linearize, "_Flags", reversed ? new Vector4(1, 0, 0, 0) : new Vector4(0, 1, 0, 0));
            commands.DispatchCompute(linearize, kernel, (width + 7) / 8, (height + 7) / 8, 1);
            SetView(camera);
            if (CpuWanted && !cpuInFlight && SystemInfo.supportsAsyncGPUReadback)
            {
                var step = Mathf.Max(1, (Mathf.Max(width, height) + CpuSide - 1) / CpuSide);
                int small = Mathf.Max(1, width / step), smallHeight = Mathf.Max(1, height / step);
                if (cpuCopy == null || cpuCopy.width != small || cpuCopy.height != smallHeight)
                {
                    if (cpuCopy != null) cpuCopy.Release();
                    cpuCopy = new RenderTexture(small, smallHeight, 0, RenderTextureFormat.RFloat, RenderTextureReadWrite.Linear)
                    {
                        enableRandomWrite = true, filterMode = FilterMode.Point, wrapMode = TextureWrapMode.Clamp, name = "LIBERA FX Scene Depth (CPU)"
                    };
                    cpuCopy.Create();
                }
                commands.SetComputeTextureParam(linearize, kernel, "_Output", cpuCopy);
                commands.SetComputeIntParams(linearize, "_Size", small, smallHeight, 0, 0);
                commands.SetComputeVectorParam(linearize, "_Flags", reversed ? new Vector4(1, 0, step, 0) : new Vector4(0, 1, step, 0));
                commands.DispatchCompute(linearize, kernel, (small + 7) / 8, (smallHeight + 7) / 8, 1);
                var image = new CpuImage { width = small, height = smallHeight, p00 = p00, p11 = p11 };
                var toWorld = camera.cameraToWorldMatrix; // camera space looks down -z
                for (var row = 0; row < 3; ++row)
                {
                    image.camera[row * 4 + 0] = toWorld[row, 0];
                    image.camera[row * 4 + 1] = toWorld[row, 1];
                    image.camera[row * 4 + 2] = -toWorld[row, 2];
                    image.camera[row * 4 + 3] = toWorld[row, 3];
                }
                image.camera[15] = 1;
                cpuInFlight = true;
                commands.RequestAsyncReadback(cpuCopy, request =>
                {
                    cpuInFlight = false;
                    if (request.hasError) return;
                    image.depth = request.GetData<float>().ToArray();
                    if (image.depth.Length == image.width * image.height) cpuLatest = image;
                });
            }
        }

        // #175: the newest small copy for CPU particles since the last call (null when none came back).
        internal static CpuImage ConsumeCpu()
        {
            var image = cpuLatest;
            cpuLatest = null;
            return image;
        }

        // Tests: a linear depth image seen by a view (x right, y up, z forward).
        public static void SetForTest(float[] depth, int width, int height, Matrix4x4 worldToViewForward, float projectionX, float projectionY)
        {
            Release();
            supplied = true;
            Ensure(width, height);
            var upload = new Texture2D(width, height, TextureFormat.RFloat, false, true);
            upload.SetPixelData(depth, 0);
            upload.Apply(false);
            Graphics.Blit(upload, texture);
            Object.Destroy(upload);
            worldToView = worldToViewForward;
            p00 = projectionX;
            p11 = projectionY;
        }

        static void SetView(Camera camera)
        {
            // Unity's camera space looks down -z; Libera's view space looks down +z.
            worldToView = Matrix4x4.Scale(new Vector3(1, 1, -1)) * camera.worldToCameraMatrix;
            var projection = camera.projectionMatrix;
            p00 = projection.m00;
            p11 = projection.m11;
        }

        static bool EnsureShader()
        {
            if (!linearize) linearize = Resources.Load<ComputeShader>("LiberaSceneDepth");
            return linearize && SystemInfo.supportsComputeShaders;
        }

        static void Ensure(int width, int height)
        {
            if (texture != null && texture.width == width && texture.height == height) return;
            if (texture != null) texture.Release();
            texture = new RenderTexture(width, height, 0, RenderTextureFormat.RFloat, RenderTextureReadWrite.Linear)
            {
                enableRandomWrite = true, filterMode = FilterMode.Point, wrapMode = TextureWrapMode.Clamp, name = "LIBERA FX Scene Depth"
            };
            texture.Create();
        }

        // Diagnostics: the source, texture size, projection and the depth at the center texel.
        public static string Describe()
        {
            var center = float.NaN;
            if (texture != null)
            {
                var previous = RenderTexture.active;
                RenderTexture.active = texture;
                var read = new Texture2D(1, 1, TextureFormat.RFloat, false, true);
                read.ReadPixels(new Rect(texture.width / 2, texture.height / 2, 1, 1), 0, 0, false);
                read.Apply(false);
                center = read.GetPixel(0, 0).r;
                RenderTexture.active = previous;
                Object.Destroy(read);
            }
            var raw = Shader.GetGlobalTexture(CameraDepthTextureId);
            var rawCenter = float.NaN;
            if (raw)
            {
                var copy = RenderTexture.GetTemporary(raw.width, raw.height, 0, RenderTextureFormat.RFloat, RenderTextureReadWrite.Linear);
                Graphics.Blit(raw, copy);
                var previous = RenderTexture.active;
                RenderTexture.active = copy;
                var read = new Texture2D(1, 1, TextureFormat.RFloat, false, true);
                read.ReadPixels(new Rect(raw.width / 2, raw.height / 2, 1, 1), 0, 0, false);
                read.Apply(false);
                rawCenter = read.GetPixel(0, 0).r;
                RenderTexture.active = previous;
                RenderTexture.ReleaseTemporary(copy);
                Object.Destroy(read);
            }
            return $"raw {(raw ? raw.name + " " + raw.width + "x" + raw.height + " center " + rawCenter : "none")}, captured {(captured ? captured.name : "none")}, supplied {supplied}, texture {(texture ? texture.width + "x" + texture.height : "none")}, " +
                $"p00 {p00}, p11 {p11}, center {center}, shader {(EnsureShader() ? "ok" : "missing")}";
        }

        public static void Release()
        {
            supplied = false;
            Camera.onPostRender -= Rendered;
            RenderPipelineManager.endCameraRendering -= RenderedScriptable;
            commands?.Release();
            commands = null;
            captured = null;
            cpuLatest = null;
        }
    }
}
