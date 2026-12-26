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
        internal struct Light
        {
            internal Vector3 position, color; // Unity's world; a white matte surface at one metre
            internal float radius;
        }

        // The lights of one card in one scope instance.
        internal sealed class Set
        {
            internal Transform owner;
            internal LiberaFxDrawSort sort;
            internal float unitsPerMetre;
            internal Light[] lights = System.Array.Empty<Light>();
            internal int count;
        }

        // What one camera draws this frame.
        internal sealed class View
        {
            internal readonly List<Vector4> rows = new List<Vector4>(); // 2 per light, FakeLight.shader.json
            internal GraphicsBuffer buffer;
            internal uint step; // n of its last picture, 0: none
            internal int idle;
            internal float smallest;
        }

        enum Pass { Copy, Normals, Light, Resolve, ResolveNear, ResolveFar }
        const int BallVertices = 240; // FakeLight.lsl, LightVertexMain
        const int IdleFrames = 120;   // without a light: then the buffer goes

        static readonly List<Set> sets = new List<Set>();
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

        // The lights that camera sees, or null: then nothing is recorded for it.
        internal static View Prepare(Camera camera)
        {
            if (sets.Count == 0 && views.Count == 0) return null;
            if (!camera || camera.cameraType == CameraType.Preview || camera.cameraType == CameraType.Reflection) return null;
            views.TryGetValue(camera, out var view);
            view?.rows.Clear();
            var toCamera = camera.worldToCameraMatrix; // z points towards the viewer
            var scene = camera.scene;                  // valid only for preview-scene cameras
            foreach (var set in sets)
            {
                if (set.count == 0 || !set.owner || !set.owner.gameObject.activeInHierarchy) continue;
                if ((camera.cullingMask & 1 << set.owner.gameObject.layer) == 0) continue;
                if (scene.IsValid() && set.owner.gameObject.scene != scene) continue;
                if (!LiberaFxRenderViewFilter.Draws(camera, set.sort.renderView) || !LiberaFxLodViews.Draws(camera, set.sort, set.owner)) continue;
                view ??= views[camera] = new View();
                view.smallest = 0.2f * set.unitsPerMetre;
                var strength = set.unitsPerMetre * set.unitsPerMetre; // of a light at one host unit
                for (var index = 0; index < set.count; ++index)
                {
                    ref var light = ref set.lights[index];
                    var at = toCamera.MultiplyPoint3x4(light.position);
                    if (at.z >= light.radius) continue; // behind the camera
                    view.rows.Add(new Vector4(at.x, at.y, -at.z, light.radius));
                    view.rows.Add(new Vector4(light.color.x, light.color.y, light.color.z, 0) * strength);
                }
            }
            if (view == null) return null;
            if (view.rows.Count != 0)
            {
                view.idle = 0;
                return view;
            }
            view.step = 0;
            if (++view.idle >= IdleFrames) Forget(camera, view);
            return null;
        }

        static void Forget(Camera camera, View view)
        {
            view.buffer?.Release();
            views.Remove(camera);
            gone.Clear();
            foreach (var pair in views)
                if (!pair.Key) gone.Add(pair.Key);
            foreach (var key in gone)
            {
                views[key].buffer?.Release();
                views.Remove(key);
            }
        }

        // picture and depth: textures of width x height, drawn by the camera as Unity draws into a texture; projection: the camera's,
        // as Camera.projectionMatrix. target: where the picture is drawn (it may have several samples a pixel). part: the
        // picture is the target of a Built-in camera, which only a blit can read, and this part of it (0 to 1) is the camera's.
        // samples: the depth buffer of a target with several samples a pixel; the depth test then tells the surfaces of an edge apart.
        internal static void Record(CommandBuffer commands, View view, RenderTargetIdentifier picture, RenderTargetIdentifier target,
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
            var count = view.rows.Count / 2;
            if (view.buffer == null || view.buffer.count < view.rows.Count)
            {
                view.buffer?.Release();
                view.buffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, Mathf.Max(view.rows.Count * 2, 64), 16);
            }
            commands.SetBufferData(view.buffer, view.rows);
            commands.SetGlobalBuffer(lightsId, view.buffer);

            // The picture lies in a texture as Unity draws it: its row 0 is the bottom of the view. Where rows count downwards,
            // clip y points the other way (Options.z).
            var p = projection;
            var flat = p.m33 != 0; // orthographic
            float middleX = flat ? -p.m03 : p.m02, middleY = flat ? -p.m13 : p.m12;
            // The depth that the device stores: row 2 of its own projection, 0 to 1.
            var stored = GL.GetGPUProjectionMatrix(p, true);
            float a = stored.m22, b = stored.m23;
            if (!SystemInfo.usesReversedZBuffer && !SystemInfo.graphicsUVStartsAtTop) // OpenGL: -1 to 1
            {
                a = (a + stored.m32) * 0.5f;
                b = (b + stored.m33) * 0.5f;
            }
            commands.SetGlobalVector(screenId, new Vector4(width, height, 1f / width, 1f / height));
            commands.SetGlobalVector(smallId, new Vector4(n, smallWidth, smallHeight, 0));
            commands.SetGlobalVector(unprojectId, new Vector4(2 / p.m00, 2 / p.m11, (middleX - 1) / p.m00, (middleY - 1) / p.m11));
            commands.SetGlobalVector(depthReadId, new Vector4(flat ? -1 / a : b, flat ? -b : a, flat ? 1 : 0, 0));
            commands.SetGlobalVector(optionsId, new Vector4(0, 1, SystemInfo.graphicsUVStartsAtTop ? -1 : 1, view.smallest));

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
                Draw(commands, Pass.Copy, copyId, 3, false);
            }
            Draw(commands, Pass.Normals, normalsId, 3, false);
            commands.SetGlobalTexture(smallNormalId, normalsId);
            Draw(commands, Pass.Light, targetId, count * BallVertices, true);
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
                    commands.DrawProcedural(Matrix4x4.identity, material, (int)Pass.ResolveNear, MeshTopology.Triangles, 3);
                    commands.DrawProcedural(Matrix4x4.identity, material, (int)Pass.ResolveFar, MeshTopology.Triangles, 3);
                    ++RecordedPasses;
                }
                else commands.DrawProcedural(Matrix4x4.identity, material, (int)Pass.Resolve, MeshTopology.Triangles, 3);
                ++RecordedPasses;
            }
            commands.ReleaseTemporaryRT(copyId);
            commands.ReleaseTemporaryRT(normalsId);
            commands.ReleaseTemporaryRT(targetId);
        }

        static void Draw(CommandBuffer commands, Pass pass, int target, int vertices, bool clear)
        {
            commands.SetRenderTarget(target, RenderBufferLoadAction.DontCare, RenderBufferStoreAction.Store);
            if (clear) commands.ClearRenderTarget(false, true, Color.clear);
            commands.DrawProcedural(Matrix4x4.identity, material, (int)pass, MeshTopology.Triangles, vertices);
            ++RecordedPasses;
        }
    }
}
