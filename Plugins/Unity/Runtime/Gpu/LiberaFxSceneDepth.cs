using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // Scene Depth for GPU particles (world-layers.md W7c): one linear view-depth texture
    // (R32F, Unity units, 0 where nothing was drawn) that programs read through their
    // SceneDepth slot (ops 55/56). The latest capture wins; particles read it on their next
    // simulation step (one frame late), as on Unreal.
    //
    // The particles read row 0 as the top of the view (as on Unreal and Godot). Unity mostly stores what a camera draws
    // from the bottom row up; the view that belongs to such a picture has its y axis pointing down.
    //
    // Capture(camera) linearizes the camera's depth texture after the camera renders (added
    // automatically for the effect's camera when a program reads Scene Depth). It goes on only
    // while something reads the depth. URP takes its depth texture away when the camera ends: LiberaFxSceneDepthPass
    // (LiberaFx.Unity.Universal) records the linearization before that. Custom pipelines can call Linearize from their
    // own pass instead.
    //
    // #175 CPU particles (Collide Scene Depth): while the shared world asks for it (CpuWanted), each linearization
    // also writes a small copy (at most CpuSide texels a side, every step-th texel) that AsyncGPUReadback returns a
    // frame or two later; the shared world hands the newest one to Core.
    public static class LiberaFxSceneDepth
    {
        internal const int CpuSide = LiberaNative.LIBERA_CPU_SCENE_DEPTH_SIDE;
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
        static Matrix4x4 worldToView = Matrix4x4.identity; // view x right, y to row 0 of the picture, z forward
        static float p00, p11; // both negative: the view has no perspective (#627)
        static ComputeShader linearize;
        static Camera captured;
        const int UnusedFrames = 10; // the capture ends this many frames after the last reader asked for it
        static int lastWanted, lastNamed;
        static bool automatic; // an effect's camera, captured because a reader asked; not a camera of the game's choice
        static bool addedDepthMode;
        static bool recorded; // the pipeline's own pass has linearized the captured camera's depth
        static bool supplied; // SetForTest / a custom pipeline owns the depth
        static CommandBuffer commands;
        static readonly int CameraDepthTextureId = Shader.PropertyToID("_CameraDepthTexture");

        public static RenderTexture Texture => texture;
        // Whether something already supplies the depth (a captured camera or SetForTest).
        public static bool HasSource => supplied || captured;
        public static bool IsValid => texture != null && p00 * p11 > 0;

        // The four mapping rows of a SceneDepth slot: simulation space to view rows, then
        // (P00, P11, depth scale, 1 / width). All zero (nothing collides) without depth.
        internal static unsafe bool Mapping(Matrix4x4 simulationToWorld, Vector4[] rows, int first)
        {
            var picture = new NativeGpuFrameDepth { orthographic = p00 < 0 ? 1u : 0u, width = IsValid ? (uint)texture.width : 0u };
            (picture.projection[0], picture.projection[1]) = (p00, p11);
            var draw = stackalloc float[16];
            NativeGpuWork.Matrix(draw, simulationToWorld);
            for (var lane = 0; lane < 16; ++lane) picture.worldToView[lane] = worldToView[lane / 4, lane % 4];
            fixed (Vector4* to = &rows[first])
                return LiberaNative.libera_gpu_frame_depth(null, null, draw, &picture, out *(float*)to) == NativeResult.Ok;
        }

        // Linearizes this camera's depth texture after it renders, every frame (built-in pipeline:
        // Camera.onPostRender; scriptable pipelines: endCameraRendering with the depth texture enabled).
        public static void Capture(Camera camera)
        {
            if (captured == camera && commands != null) return;
            Release();
            if (!camera || !EnsureShader()) return;
            captured = camera;
            lastWanted = Time.frameCount;
            AskForDepth(true);
            commands = new CommandBuffer { name = "LIBERA FX Scene Depth" };
            Camera.onPostRender += Rendered;
            RenderPipelineManager.endCameraRendering += RenderedScriptable;
        }

        // A reader needs the depth in this frame: its effect's camera (LiberaFxEffect.ResolveEffectCamera) is captured when nothing
        // supplies one. All readers share one picture: with effects of different cameras it stays with the camera it has, until no
        // reader names that one any more (#566).
        internal static void Want(Camera camera)
        {
            lastWanted = Time.frameCount;
            if (automatic && camera && camera != captured && Time.frameCount - lastNamed > 1) Release(); // the game shows another camera now
            if (captured) AskForDepth(true);
            if (camera && (camera == captured || !HasSource)) lastNamed = Time.frameCount;
            if (HasSource || !camera) return;
            Capture(camera);
            automatic = captured;
        }

        // Nothing has read the depth for a while: no capture, and no depth pass that only the capture asked the camera for.
        // A camera that the game chose stays the one for the next reader.
        static bool Unused()
        {
            if (Time.frameCount - lastWanted <= UnusedFrames) return false;
            if (automatic) Release();
            else AskForDepth(false);
            p00 = p11 = 0; // the old picture is not for the next reader
            return true;
        }

        static void AskForDepth(bool on)
        {
            if (!captured || on == addedDepthMode || on && (captured.depthTextureMode & DepthTextureMode.Depth) != 0) return;
            if (on) captured.depthTextureMode |= DepthTextureMode.Depth;
            else captured.depthTextureMode &= ~DepthTextureMode.Depth;
            addedDepthMode = on;
        }

        // For a pass of the pipeline: whether this camera's depth is wanted, and the linearization in the pass's own commands.
        internal static bool Captures(Camera camera) => captured && camera == captured && !Unused();

        internal static void Record(CommandBuffer commands, RenderTargetIdentifier depth, Camera camera, int width, int height, bool bottomFirst)
        {
            if (camera != captured) return;
            Linearize(commands, depth, camera, width, height, bottomFirst);
            recorded = true;
        }

        static void RenderedScriptable(ScriptableRenderContext context, Camera camera)
        {
            if (camera != captured) return;
            var done = recorded;
            recorded = false;
            if (!done) Rendered(camera);
        }

        // Whether the first row of a texture that this camera draws into is the bottom of its view. Unity flips the projection
        // for a texture where the graphics API begins at the top, and leaves it where the API begins at the bottom.
        static bool DrawnBottomFirst(Camera camera)
        {
            var projection = camera.projectionMatrix;
            var flipped = GL.GetGPUProjectionMatrix(projection, true).m11 * projection.m11 < 0;
            return flipped == SystemInfo.graphicsUVStartsAtTop;
        }

        static void Rendered(Camera camera)
        {
            if (camera != captured || commands == null || Unused()) return;
            var depth = Shader.GetGlobalTexture(CameraDepthTextureId);
            if (!depth) return;
            commands.Clear();
            Linearize(commands, new RenderTargetIdentifier(depth), camera, Mathf.Min(depth.width, camera.pixelWidth), Mathf.Min(depth.height, camera.pixelHeight),
                DrawnBottomFirst(camera));
            Graphics.ExecuteCommandBuffer(commands);
        }

        // Records the linearization of a device depth texture seen by camera. bottomFirst: its first row is the bottom of the
        // view, as in nearly every texture that Unity draws into.
        public static void Linearize(CommandBuffer commands, RenderTargetIdentifier depth, Camera camera, int width, int height, bool bottomFirst = true)
        {
            if (!EnsureShader() || width <= 0 || height <= 0) return;
            if (captured == null) supplied = true;
            Ensure(width, height);
            float near = camera.nearClipPlane, far = camera.farClipPlane;
            var reversed = SystemInfo.usesReversedZBuffer;
            // Eye depth = 1 / (z * d + w) (Unity's _ZBufferParams); the kernel computes d * x + y + 1 / (d * z - w).
            var zx = reversed ? -1 + far / near : 1 - far / near;
            var zy = reversed ? 1 : far / near;
            // Without perspective the depth grows evenly from near to far; the fraction of the kernel is then -1.
            var span = reversed ? near - far : far - near;
            var transform = Orthographic(camera) ? new Vector4(span, (reversed ? far : near) + 1, 0, 1) : new Vector4(0, 0, zx / far, -zy / far);
            var kernel = linearize.FindKernel("Linearize");
            commands.SetComputeTextureParam(linearize, kernel, "_Depth", depth);
            commands.SetComputeTextureParam(linearize, kernel, "_Output", texture);
            commands.SetComputeIntParams(linearize, "_Size", width, height, 0, 0);
            commands.SetComputeVectorParam(linearize, "_Transform", transform);
            commands.SetComputeVectorParam(linearize, "_Flags", reversed ? new Vector4(1, 0, 0, 0) : new Vector4(0, 1, 0, 0));
            commands.DispatchCompute(linearize, kernel, (width + 7) / 8, (height + 7) / 8, 1);
            SetView(camera, bottomFirst);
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
                    image.camera[row * 4 + 1] = bottomFirst ? -toWorld[row, 1] : toWorld[row, 1]; // as SetView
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

        // Tests: a linear depth image seen by a view (x right, y up, z forward); negative projection numbers: without perspective.
        public static void SetForTest(float[] depth, int width, int height, Matrix4x4 worldToViewForward, float projectionX, float projectionY)
        {
            Release();
            supplied = true;
            Ensure(width, height);
            var upload = new Texture2D(width, height, TextureFormat.RFloat, false, true);
            upload.SetPixelData(depth, 0);
            upload.Apply(false);
            Graphics.Blit(upload, texture);
            if (Application.isPlaying) Object.Destroy(upload); else Object.DestroyImmediate(upload);
            worldToView = worldToViewForward;
            p00 = projectionX;
            p11 = projectionY;
        }

        static void SetView(Camera camera, bool bottomFirst)
        {
            // Unity's camera space looks down -z; Libera's view space looks down +z, with y to row 0.
            worldToView = Matrix4x4.Scale(new Vector3(1, bottomFirst ? -1 : 1, -1)) * camera.worldToCameraMatrix;
            var projection = camera.projectionMatrix;
            var mark = Orthographic(camera) ? -1 : 1;
            p00 = mark * projection.m00;
            p11 = mark * projection.m11;
        }

        static bool Orthographic(Camera camera) => camera.projectionMatrix.m32 == 0;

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
            supplied = recorded = false;
            Camera.onPostRender -= Rendered;
            RenderPipelineManager.endCameraRendering -= RenderedScriptable;
            commands?.Release();
            commands = null;
            AskForDepth(false);
            addedDepthMode = automatic = false;
            captured = null;
            cpuLatest = null;
        }
    }
}
