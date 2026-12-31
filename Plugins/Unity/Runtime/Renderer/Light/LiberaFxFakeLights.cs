using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // #150 (docs/design/light-renderer.md sections 7.2, 7.4 and 7.6) the fake lights that each camera sees, and the four passes that
    // add them up in a target of 1/n of the picture and put the sum onto the picture, before transparent objects (Shaders/FakeLight).
    // The pipelines call Prepare and Record: URP in LiberaFxFakeLightPass, Built-in in LiberaFxFakeLightBuiltin. A camera that sees no light has no pass.
    internal static class LiberaFxFakeLights
    {
        // The lights of one card in one scope instance.
        internal sealed class Set
        {
            internal Transform owner;
            internal LiberaFxDrawSort sort;
            internal float unitsPerMetre;
            internal NativeLight[] lights = System.Array.Empty<NativeLight>();
            internal int count;
        }

        // The lights of one GPU Light Renderer: the rows of its Render Graph, which stay on the GPU.
        internal sealed class Rows
        {
            internal LiberaGpuParticleRuntime runtime;
            internal LiberaFxDrawSort sort;
        }

        // What one camera draws this frame.
        internal sealed class View
        {
            internal Vector4[] rows = System.Array.Empty<Vector4>(); // 2 per light, FakeLight.shader.json
            internal int count;                                      // lights in rows
            internal readonly List<Rows> gpu = new List<Rows>();     // drawn behind them
            internal GraphicsBuffer buffer, counts;
            internal readonly ulong id = ++views; // the camera's, for Core, which keeps its resolution from picture to picture
            static ulong views;
            internal int idle;
            internal Matrix4x4 toCamera; // Unity's
        }

        enum Pass { Copy, Normals, Light, Resolve, ResolveNear, ResolveFar }
        const int BallVertices = 240; // FakeLight.lsl, LightVertexMain
        const int MaximumLights = 65536; // of one camera, LIBERA_MAX_CAMERA_LIGHTS
        const int IdleFrames = 120;   // without a light: then the buffer goes

        static readonly List<Set> sets = new List<Set>();
        static readonly List<Rows> gpuSets = new List<Rows>();
        static readonly Vector4[] constants = new Vector4[5];
        static readonly Dictionary<Camera, View> views = new Dictionary<Camera, View>();
        static readonly List<Camera> gone = new List<Camera>();
        static readonly int lightsId = Shader.PropertyToID("_Lights"), depthId = Shader.PropertyToID("_SceneDepth"),
            sceneNormalId = Shader.PropertyToID("_SceneNormal"), pictureId = Shader.PropertyToID("_Picture"),
            smallNormalId = Shader.PropertyToID("_SmallNormal"), sumId = Shader.PropertyToID("_Sum"),
            screenId = Shader.PropertyToID("_Screen"), smallId = Shader.PropertyToID("_Small"),
            unprojectId = Shader.PropertyToID("_Unproject"), depthReadId = Shader.PropertyToID("_DepthRead"),
            optionsId = Shader.PropertyToID("_Options"), copyId = Shader.PropertyToID("_LiberaFakeLightPicture"),
            normalsId = Shader.PropertyToID("_LiberaFakeLightNormals"), targetId = Shader.PropertyToID("_LiberaFakeLightSum");
        static Material material;
        static Shader shader;
        static double resolution;

        static LiberaFxFakeLights() => LiberaGpuRetirement.Ending += () =>
        {
            foreach (var view in views.Values)
            {
                view.buffer?.Release();
                view.counts?.Release();
            }
            views.Clear();
        };

        // Verification: how many passes were recorded since the start.
        internal static int RecordedPasses { get; private set; }

        // Measurement (LiberaFakeLightsVerification.MeasureUrp): the last pass this many times over, and as one draw also where the camera has several samples.
        internal static int LastPassRepeats = 1;
        internal static bool OneLastDraw;

        // Verification: as on a graphics card that cannot draw them.
        internal static bool Refused;

        internal static double Resolution
        {
            get => resolution;
            set
            {
                if (value >= 0 && !double.IsInfinity(value)) resolution = value; // not NaN either
            }
        }

        internal static double UsedResolution(Camera camera) =>
            camera && views.TryGetValue(camera, out var view) ? LiberaNative.libera_fake_light_used(view.id) : 0.0;

        // Whether this graphics card can draw them: the balls read the lights in the vertex shader.
        internal static bool Available => !Refused && SystemInfo.maxComputeBufferInputsVertex > 0 && Shader && Shader.isSupported;

        static Shader Shader => shader ? shader : shader = Resources.Load<Shader>("LiberaFakeLight");

        internal static Set Add(Transform owner, LiberaFxDrawSort sort, float unitsPerMetre)
        {
            var set = new Set { owner = owner, sort = sort, unitsPerMetre = unitsPerMetre };
            sets.Add(set);
            LiberaFxFakeLightBuiltin.Listen();
            return set;
        }

        internal static void Remove(Set set) => sets.Remove(set);

        internal static Rows Add(LiberaGpuParticleRuntime runtime, LiberaFxDrawSort sort)
        {
            var rows = new Rows { runtime = runtime, sort = sort };
            LiberaGpuModules.FakeLightRows.Load(); // here, not in the first frame that draws
            gpuSets.Add(rows);
            LiberaFxFakeLightBuiltin.Listen();
            return rows;
        }

        internal static void Remove(Rows rows) => gpuSets.Remove(rows);

        // Whether this graphics card can also take the lights of GPU particles.
        internal static bool RowsAvailable => Available && SystemInfo.supportsIndirectArgumentsBuffer;

        static bool Sees(Camera camera, GameObject owner, LiberaFxDrawSort sort)
        {
            if ((camera.cullingMask & 1 << owner.layer) == 0) return false;
            var scene = camera.scene; // valid only for preview-scene cameras
            if (scene.IsValid() && owner.scene != scene) return false;
            return LiberaFxRenderViewFilter.Draws(camera, sort.renderView) && LiberaFxLodViews.Draws(camera, sort, owner.transform);
        }

        // The lights that camera sees, or null: then nothing is recorded for it.
        internal static unsafe View Prepare(Camera camera)
        {
            if (sets.Count == 0 && gpuSets.Count == 0 && views.Count == 0) return null;
            if (!camera || camera.cameraType == CameraType.Preview || camera.cameraType == CameraType.Reflection) return null;
            views.TryGetValue(camera, out var view);
            if (view != null) view.count = 0;
            view?.gpu.Clear();
            var toCamera = camera.worldToCameraMatrix; // z points towards the viewer
            var lanes = stackalloc double[12];
            for (var lane = 0; lane < 12; ++lane) lanes[lane] = lane < 8 ? toCamera[lane / 4, lane % 4] : -toCamera[2, lane % 4];
            foreach (var set in sets)
            {
                if (set.count == 0 || !set.owner || !set.owner.gameObject.activeInHierarchy) continue;
                if (!Sees(camera, set.owner.gameObject, set.sort)) continue;
                view ??= views[camera] = new View();
                LiberaFxReusedArrays.Grow(ref view.rows, (view.count + set.count) * 2);
                fixed (Vector4* rows = view.rows)
                fixed (NativeLight* lights = set.lights)
                    view.count = (int)LiberaNative.libera_fake_light_rows(lights, (uint)set.count, lanes, set.unitsPerMetre, (float*)rows, (uint)view.count, (uint)view.rows.Length / 2);
            }
            foreach (var rows in gpuSets)
            {
                if (!rows.runtime || !rows.runtime.isActiveAndEnabled || !Sees(camera, rows.runtime.gameObject, rows.sort) || !rows.runtime.LightsReach(camera)) continue;
                view ??= views[camera] = new View();
                view.gpu.Add(rows);
            }
            if (view == null) return null;
            if (view.count != 0 || view.gpu.Count != 0)
            {
                view.idle = 0;
                view.toCamera = toCamera;
                return view;
            }
            var unseen = new NativeFakeLightView();
            NativeInstance.Check(LiberaNative.libera_fake_light_next(view.id, (ulong)Time.frameCount, resolution, 0, null, ref unseen, null, out _));
            if (++view.idle >= IdleFrames) Forget(camera, view);
            return null;
        }

        static void Forget(Camera camera, View view)
        {
            view.buffer?.Release();
            view.counts?.Release();
            views.Remove(camera);
            gone.Clear();
            foreach (var pair in views)
                if (!pair.Key) gone.Add(pair.Key);
            foreach (var key in gone)
            {
                views[key].buffer?.Release();
                views[key].counts?.Release();
                views.Remove(key);
            }
        }

        // picture and depth: textures of width x height, drawn by the camera as Unity draws into a texture; projection: the camera's,
        // as Camera.projectionMatrix. target: where the picture is drawn (it may have several samples a pixel). part: the
        // picture is the target of a Built-in camera, which only a blit can read, and this part of it (0 to 1) is the camera's.
        // samples: the depth buffer of a target with several samples a pixel; the depth test then tells the surfaces of an edge apart.
        internal static unsafe void Record(CommandBuffer commands, View view, RenderTargetIdentifier picture, RenderTargetIdentifier target,
            RenderTargetIdentifier depth, GraphicsFormat format, int width, int height, Matrix4x4 projection, Rect? part = null,
            RenderTargetIdentifier? samples = null)
        {
            if (!material)
            {
                if (!Shader) return;
                material = new Material(Shader) { hideFlags = HideFlags.HideAndDontSave };
            }
            // The picture lies in a texture as Unity draws it: its row 0 is the bottom of the view. Where rows count downwards,
            // clip y points the other way (Options.z). Row 2 of the projection is the depth that the device stores, 0 to 1.
            var stored = GL.GetGPUProjectionMatrix(projection, true);
            var depthRow = stored.GetRow(2);
            if (!SystemInfo.usesReversedZBuffer && !SystemInfo.graphicsUVStartsAtTop) depthRow = (depthRow + stored.GetRow(3)) * 0.5f; // OpenGL: -1 to 1
            var lanes = stackalloc double[16];
            for (var lane = 0; lane < 16; ++lane)
            {
                double value = lane / 4 == 2 ? depthRow[lane % 4] : projection[lane / 4, lane % 4];
                lanes[lane] = lane % 4 == 2 ? -value : value; // Unity's camera looks along -z
            }
            var seen = new NativeFakeLightView
            {
                structSize = (uint)sizeof(NativeFakeLightView), width = (uint)width, height = (uint)height, pictureLight = 1,
                clipUp = SystemInfo.graphicsUVStartsAtTop ? -1 : 1
            };
            fixed (Vector4* values = constants)
                NativeInstance.Check(LiberaNative.libera_fake_light_next(view.id, (ulong)Time.frameCount, resolution, 1, lanes, ref seen, (float*)values, out _));
            var n = (int)seen.step;
            int smallWidth = (width + n - 1) / n, smallHeight = (height + n - 1) / n;
            var count = view.count;
            var particles = count == MaximumLights ? 1ul : 0ul; // the CPU lights alone reach the limit
            foreach (var rows in view.gpu) particles += (ulong)rows.runtime.LightCapacity;
            var room = (int)LiberaNative.libera_fake_light_room((uint)count, particles, out var notice);
            if (notice != null) Debug.LogWarning(System.Runtime.InteropServices.Marshal.PtrToStringAnsi((System.IntPtr)notice));
            if (view.buffer == null || view.buffer.count < room * 2)
            {
                view.buffer?.Release();
                view.buffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, Mathf.Max(room > count ? room * 2 : room * 4, 64), 16);
            }
            if (count != 0) commands.SetBufferData(view.buffer, view.rows, 0, 0, count * 2);
            var counted = view.gpu.Count != 0;
            if (counted) Collect(view, count, room);
            commands.SetGlobalBuffer(lightsId, view.buffer);

            commands.SetGlobalVector(screenId, constants[0]);
            commands.SetGlobalVector(smallId, constants[1]);
            commands.SetGlobalVector(unprojectId, constants[2]);
            commands.SetGlobalVector(depthReadId, constants[3]);
            commands.SetGlobalVector(optionsId, constants[4]);

            // The copy has the picture's own format: a picture of 8 bits stores sRGB, and linear 8 bits would lose its dark colours.
            commands.GetTemporaryRT(copyId, width, height, 0, FilterMode.Point, format);
            commands.GetTemporaryRT(normalsId, smallWidth, smallHeight, 0, FilterMode.Point, RenderTextureFormat.ARGB2101010, RenderTextureReadWrite.Linear);
            commands.GetTemporaryRT(targetId, smallWidth, smallHeight, 0, FilterMode.Point, RenderTextureFormat.ARGBHalf, RenderTextureReadWrite.Linear);
            commands.SetGlobalTexture(depthId, depth);
            commands.SetGlobalTexture(sceneNormalId, Texture2D.grayTexture); // not read
            if (part is Rect at)
            {
                commands.Blit(picture, copyId, at.size, at.position);
                ++RecordedPasses;
            }
            else
            {
                commands.SetGlobalTexture(pictureId, picture);
                Draw(commands, Pass.Copy, copyId, 3, false, counted ? view.counts : null, 32);
            }
            Draw(commands, Pass.Normals, normalsId, 3, false, counted ? view.counts : null, 32);
            commands.SetGlobalTexture(smallNormalId, normalsId);
            Draw(commands, Pass.Light, targetId, count * BallVertices, true, counted ? view.counts : null, 16);
            commands.SetGlobalTexture(pictureId, copyId);
            commands.SetGlobalTexture(sumId, targetId);
            if (samples is RenderTargetIdentifier own && own != target) commands.SetRenderTarget(target, own);
            else commands.SetRenderTarget(target, RenderBufferLoadAction.Load, RenderBufferStoreAction.Store);
            if (part is Rect inside && inside.width * inside.height < 1)
                commands.SetViewport(new Rect(inside.x / inside.width * width, inside.y / inside.height * height, width, height));
            for (var repeat = 0; repeat < LastPassRepeats; ++repeat)
            {
                if (samples != null && !OneLastDraw)
                {
                    Triangle(commands, Pass.ResolveNear, 3, counted ? view.counts : null, 32);
                    Triangle(commands, Pass.ResolveFar, 3, counted ? view.counts : null, 32);
                    ++RecordedPasses;
                }
                else Triangle(commands, Pass.Resolve, 3, counted ? view.counts : null, 32);
                ++RecordedPasses;
            }
            commands.ReleaseTemporaryRT(copyId);
            commands.ReleaseTemporaryRT(normalsId);
            commands.ReleaseTemporaryRT(targetId);
        }

        // The rows of the GPU particles become lights behind the first `count`, and the counts of the draws, for this camera. At once: Prepare had
        // the rows evaluated at once too, and commands runs only when the camera draws. Each camera has buffers of its own.
        static unsafe void Collect(View view, int count, int room)
        {
            view.counts ??= new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Structured, 12, 4);
            LiberaGpuWork.AddLights(view.buffer, view.counts, count, room);
            foreach (var rows in view.gpu)
            {
                var toCamera = view.toCamera * rows.runtime.LightRows(out var outputs, out var stride, out var slots);
                toCamera.SetRow(2, -toCamera.GetRow(2)); // Unity's camera looks along -z
                ref var card = ref LiberaGpuWork.AddLightCard(outputs);
                card.count = (uint)rows.runtime.LightCapacity;
                card.outputStride = (uint)stride;
                card.position = (uint)slots[0];
                card.color = (uint)slots[1];
                card.brightness = (uint)slots[2];
                card.radius = (uint)slots[3];
                fixed (float* to = card.toCamera) NativeGpuWork.Rows(to, toCamera);
                card.unitsPerMetre = rows.runtime.LightUnits;
            }
            LiberaGpuWork.Run();
        }

        static void Triangle(CommandBuffer commands, Pass pass, int vertices, GraphicsBuffer counts, int at)
        {
            if (counts == null) commands.DrawProcedural(Matrix4x4.identity, material, (int)pass, MeshTopology.Triangles, vertices);
            else commands.DrawProceduralIndirect(Matrix4x4.identity, material, (int)pass, MeshTopology.Triangles, counts, at);
        }

        // counts, at: where the GPU wrote the numbers of the draw, or null.
        static void Draw(CommandBuffer commands, Pass pass, int target, int vertices, bool clear, GraphicsBuffer counts, int at)
        {
            commands.SetRenderTarget(target, RenderBufferLoadAction.DontCare, RenderBufferStoreAction.Store);
            if (clear) commands.ClearRenderTarget(false, true, Color.clear);
            Triangle(commands, pass, vertices, counts, at);
            ++RecordedPasses;
        }
    }
}
