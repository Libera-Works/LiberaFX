using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // Scene Depth for GPU particles (world-layers.md W7c): one linear view-depth texture
    // (R32F, Unity units, 0 where nothing was drawn) that programs read through their
    // SceneDepth slot (ops 55/56). The latest capture wins; particles read it on their next
    // simulation step (one frame late), as on Unreal.
    //
    // Built-in render pipeline: Capture(camera) adds a command buffer that linearizes the
    // camera's depth texture after it is rendered. Other pipelines call Linearize from their
    // own pass with the camera depth texture.
    public static class LiberaFxSceneDepth
    {
        static RenderTexture texture;
        static Matrix4x4 worldToView = Matrix4x4.identity; // view x right, y up, z forward
        static float p00, p11;
        static ComputeShader linearize;
        static Camera captured;
        static bool supplied; // SetForTest / a custom pipeline owns the depth
        static CommandBuffer commands;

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

        // Linearizes this camera's depth every frame (built-in render pipeline).
        public static void Capture(Camera camera)
        {
            if (captured == camera && commands != null) return;
            Release();
            if (!camera || !EnsureShader()) return;
            camera.depthTextureMode |= DepthTextureMode.Depth;
            captured = camera;
            commands = new CommandBuffer { name = "LIBERA FX Scene Depth" };
            camera.AddCommandBuffer(CameraEvent.AfterDepthTexture, commands);
            Camera.onPreRender += Record;
        }

        static void Record(Camera camera)
        {
            if (camera != captured || commands == null) return;
            commands.Clear();
            Linearize(commands, new RenderTargetIdentifier(BuiltinRenderTextureType.Depth), camera, camera.pixelWidth, camera.pixelHeight);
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
            commands.SetComputeTextureParam(linearize, kernel, "LiberaSceneDepthDepth", depth);
            commands.SetComputeTextureParam(linearize, kernel, "LiberaSceneDepthOutput", texture);
            commands.SetComputeIntParams(linearize, "LiberaSceneDepthSize", width, height, 0, 0);
            commands.SetComputeVectorParam(linearize, "LiberaSceneDepthTransform", new Vector4(0, 0, zx / far, -zy / far));
            commands.SetComputeVectorParam(linearize, "LiberaSceneDepthFlags", reversed ? new Vector4(1, 0, 0, 0) : new Vector4(0, 1, 0, 0));
            commands.DispatchCompute(linearize, kernel, (width + 7) / 8, (height + 7) / 8, 1);
            SetView(camera);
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

        public static void Release()
        {
            supplied = false;
            if (captured && commands != null) captured.RemoveCommandBuffer(CameraEvent.AfterDepthTexture, commands);
            Camera.onPreRender -= Record;
            commands?.Release();
            commands = null;
            captured = null;
        }
    }
}
