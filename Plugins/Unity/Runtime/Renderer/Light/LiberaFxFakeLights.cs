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
            internal uint step; // n of its last picture, 0: none
            internal int idle;
            internal float unitsPerMetre;
            internal Matrix4x4 toCamera; // Unity's
        }

        enum Pass { Copy, Normals, Light, Resolve, ResolveNear, ResolveFar }
        const int BallVertices = 240; // FakeLight.lsl, LightVertexMain
        const int MaximumLights = 65536; // of one camera, LIBERA_MAX_CAMERA_LIGHTS
        const int IdleFrames = 120;   // without a light: then the buffer goes

        static readonly List<Set> sets = new List<Set>();
        static readonly List<Rows> gpuSets = new List<Rows>();
        static readonly uint[] firstCounts = new uint[12];
        static readonly int[] rowNumbers = new int[4];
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
        static readonly int outputsId = Shader.PropertyToID("_Outputs"), countsId = Shader.PropertyToID("_Counts"),
            slotsId = Shader.PropertyToID("_Slots"), rowsId = Shader.PropertyToID("_Rows"), scaleId = Shader.PropertyToID("_Scale"),
            toCamera0Id = Shader.PropertyToID("_ToCamera0"), toCamera1Id = Shader.PropertyToID("_ToCamera1"), toCamera2Id = Shader.PropertyToID("_ToCamera2");
        static ComputeShader collect;
        static int collectKernel, finishKernel;
        static Material material;
        static Shader shader;
        static double resolution;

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
            camera && views.TryGetValue(camera, out var view) && view.step != 0 ? 1.0 / view.step : 0.0;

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
                view.unitsPerMetre = set.unitsPerMetre;
                LiberaFxReusedArrays.Grow(ref view.rows, (view.count + set.count) * 2);
                fixed (Vector4* rows = view.rows)
                fixed (NativeLight* lights = set.lights)
                    view.count = (int)NativeLights.libera_fake_light_rows(lights, (uint)set.count, lanes, set.unitsPerMetre, rows, (uint)view.count, (uint)view.rows.Length / 2);
            }
            foreach (var rows in gpuSets)
            {
                if (!rows.runtime || !rows.runtime.isActiveAndEnabled || !Sees(camera, rows.runtime.gameObject, rows.sort) || !rows.runtime.LightsReach(camera)) continue;
                view ??= views[camera] = new View();
                view.unitsPerMetre = rows.runtime.LightUnits;
                view.gpu.Add(rows);
            }
            if (view == null) return null;
            if (view.count != 0 || view.gpu.Count != 0)
            {
                view.idle = 0;
                view.toCamera = toCamera;
                return view;
            }
            view.step = 0;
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
            var step = NativeLights.libera_fake_light_step(resolution, (uint)width, (uint)height, view.step);
            view.step = step == 0 ? 1u : step;
            var n = (int)view.step;
            int smallWidth = (width + n - 1) / n, smallHeight = (height + n - 1) / n;
            var count = view.count;
            var particles = count == MaximumLights ? 1ul : 0ul; // the CPU lights alone reach the limit
            foreach (var rows in view.gpu) particles += (ulong)rows.runtime.LightCapacity;
            var room = (int)NativeLights.libera_fake_light_room((uint)count, particles, out var notice);
            if (notice != System.IntPtr.Zero) Debug.LogWarning(System.Runtime.InteropServices.Marshal.PtrToStringAnsi(notice));
            if (view.buffer == null || view.buffer.count < room * 2)
            {
                view.buffer?.Release();
                view.buffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, Mathf.Max(room > count ? room * 2 : room * 4, 64), 16);
            }
            if (count != 0) commands.SetBufferData(view.buffer, view.rows, 0, 0, count * 2);
            var counted = view.gpu.Count != 0;
            if (counted) Collect(commands, view, count, room);
            commands.SetGlobalBuffer(lightsId, view.buffer);

            // The picture lies in a texture as Unity draws it: its row 0 is the bottom of the view. Where rows count downwards,
            // clip y points the other way (Options.z).
            var p = projection;
            var flat = p.m33 != 0; // orthographic
            // The depth that the device stores: row 2 of its own projection, 0 to 1.
            var stored = GL.GetGPUProjectionMatrix(p, true);
            float a = stored.m22, b = stored.m23;
            if (!SystemInfo.usesReversedZBuffer && !SystemInfo.graphicsUVStartsAtTop) // OpenGL: -1 to 1
            {
                a = (a + stored.m32) * 0.5f;
                b = (b + stored.m33) * 0.5f;
            }
            var seen = new NativeFakeLightView
            {
                structSize = (uint)sizeof(NativeFakeLightView), width = (uint)width, height = (uint)height, step = view.step, unitsPerMetre = view.unitsPerMetre,
                orthographic = flat ? 1u : 0u, pictureLight = 1, clipUp = SystemInfo.graphicsUVStartsAtTop ? -1 : 1
            };
            seen.scale[0] = p.m00;
            seen.scale[1] = p.m11;
            seen.shift[0] = flat ? p.m03 : -p.m02;
            seen.shift[1] = flat ? p.m13 : -p.m12;
            seen.depth[0] = flat ? b : -a;
            seen.depth[1] = flat ? -a : b;
            fixed (Vector4* values = constants) NativeInstance.Check(NativeLights.libera_fake_light_constants(&seen, values));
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

        // The rows of the GPU particles become lights behind the first `count`, and the counts of the draws (Shaders/FakeLightRows).
        static void Collect(CommandBuffer commands, View view, int count, int room)
        {
            if (!collect)
            {
                collect = Resources.Load<ComputeShader>("LiberaFakeLightRows");
                collectKernel = collect.FindKernel("Collect");
                finishKernel = collect.FindKernel("Finish");
            }
            view.counts ??= new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Structured, firstCounts.Length, 4);
            firstCounts[0] = (uint)count;
            commands.SetBufferData(view.counts, firstCounts);
            commands.SetComputeBufferParam(collect, collectKernel, lightsId, view.buffer);
            commands.SetComputeBufferParam(collect, collectKernel, countsId, view.counts);
            commands.SetComputeBufferParam(collect, finishKernel, countsId, view.counts);
            foreach (var rows in view.gpu)
            {
                var place = rows.runtime.LightRows(out var outputs, out var stride, out var slots);
                var toCamera = view.toCamera * place;
                var units = rows.runtime.LightUnits;
                commands.SetComputeBufferParam(collect, collectKernel, outputsId, outputs);
                commands.SetComputeVectorParam(collect, toCamera0Id, toCamera.GetRow(0));
                commands.SetComputeVectorParam(collect, toCamera1Id, toCamera.GetRow(1));
                commands.SetComputeVectorParam(collect, toCamera2Id, -toCamera.GetRow(2)); // Unity's camera looks along -z
                commands.SetComputeIntParams(collect, slotsId, slots);
                rowNumbers[0] = rows.runtime.LightCapacity;
                rowNumbers[1] = stride;
                rowNumbers[2] = room;
                commands.SetComputeIntParams(collect, rowsId, rowNumbers);
                commands.SetComputeVectorParam(collect, scaleId, new Vector4(units, units * units, 0, 0));
                commands.DispatchCompute(collect, collectKernel, (rows.runtime.LightCapacity + 63) / 64, 1, 1);
            }
            commands.DispatchCompute(collect, finishKernel, 1, 1, 1);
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
