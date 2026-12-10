using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// One sprite renderer under a Render Texture target (docs/design/post-process.md §1.2–§1.4, §2.1, #112): its quads
    /// never reach the scene colour. Per camera, after the scene's translucency, every bound slot is cleared to its
    /// clear value (InUse slots keep their content while drawn) and its sprites are drawn into the camera's slot
    /// texture in target.order (#130, ties in creation order) with the slot's blend or the renderer's override (#129),
    /// depth-tested against the camera depth texture, by the Shader SDK module RenderTargetSprite
    /// (Resources/LiberaRenderTargetSprite.shader). The material is the sprite's Procedural Material (its pixel program,
    /// bound like the sprite material's) or the default sprite material (the instance colour). CPU and Direct Draw
    /// sprites bind their uploaded instance buffers; GPU sprites build their instances for each camera (prepare).
    /// </summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    internal sealed class LiberaFxRenderTargetSprites : IDisposable
    {
        static readonly int InstancesId = Shader.PropertyToID("_Instances"), CustomId = Shader.PropertyToID("_Custom"),
            ViewProjectionId = Shader.PropertyToID("_ViewProjection"), OriginId = Shader.PropertyToID("_Origin"),
            InfoId = Shader.PropertyToID("_Info"), ProgramInfoId = Shader.PropertyToID("_ProgramInfo"),
            OptionsId = Shader.PropertyToID("_Options"), DepthMapId = Shader.PropertyToID("_DepthMap"),
            OperationsId = Shader.PropertyToID("_Operations"), OperationCountId = Shader.PropertyToID("_OperationCount"),
            LocalTimeId = Shader.PropertyToID("_LocalTime"), EmissionId = Shader.PropertyToID("_Emission"),
            BlendOpId = Shader.PropertyToID("_LiberaBlendOp"), SrcBlendId = Shader.PropertyToID("_LiberaSrcBlend"),
            DstBlendId = Shader.PropertyToID("_LiberaDstBlend"), SrcBlendAlphaId = Shader.PropertyToID("_LiberaSrcBlendAlpha"),
            DstBlendAlphaId = Shader.PropertyToID("_LiberaDstBlendAlpha");

        static readonly List<LiberaFxRenderTargetSprites> all = new List<LiberaFxRenderTargetSprites>();
        static readonly Dictionary<Camera, Dictionary<string, SlotTexture>> cameraTextures = new Dictionary<Camera, Dictionary<string, SlotTexture>>();
        static readonly Dictionary<Camera, LiberaFxRenderTargetFrame> frames = new Dictionary<Camera, LiberaFxRenderTargetFrame>();
        static readonly List<Camera> deadCameras = new List<Camera>();
        static ComputeBuffer operationsStandIn;
        static Shader shader;
        static long nextSequence;

        internal readonly string slot;
        internal readonly int order;
        // The renderer's blend override (target.blend), or null for the slot's blend.
        internal readonly LiberaFxRenderTargetBlend? blend;
        readonly long sequence;
        readonly Transform owner;
        readonly LiberaFxProceduralResource procedural;
        readonly Func<Camera, bool> prepare;
        internal readonly Material material;
        internal readonly MaterialPropertyBlock properties = new MaterialPropertyBlock();
        // What Prepare leaves for the draw: instances, the particles per composition part (CPU: the particle index is
        // instance % this), and whether the material reads per-particle values.
        internal int instanceCount, particlesPerPart;
        internal bool particleValues;
        // CPU and Direct Draw sprites: false while there is nothing to draw.
        internal bool active;
        bool disposed;

        /// <summary>
        /// owner: the renderer's object (layer, scene, active); procedural: the sprite's Procedural Material or null for
        /// the default sprite; gpu: the shader variant that reads GPU particle slots; prepare (GPU): builds the instances
        /// for a camera and returns false when there is nothing to draw.
        /// </summary>
        internal LiberaFxRenderTargetSprites(LiberaFxDrawSort sort, Transform owner, LiberaFxProceduralResource procedural, bool gpu,
            Func<Camera, bool> prepare = null)
        {
            if (sort == null || string.IsNullOrEmpty(sort.slot)) throw new ArgumentException("A render target draw needs its slot.");
            if (!shader) shader = Resources.Load<Shader>("LiberaRenderTargetSprite");
            if (!shader || !shader.isSupported)
                throw new NotSupportedException("Render target sprites need Resources/LiberaRenderTargetSprite.shader (Shader Model 5).");
            slot = sort.slot;
            order = sort.order;
            blend = sort.slotBlend;
            this.owner = owner;
            this.procedural = procedural;
            this.prepare = prepare;
            material = new Material(shader) { hideFlags = HideFlags.DontSave, name = "LIBERA FX render target sprite (" + slot + ")" };
            if (gpu) material.EnableKeyword("LIBERA_GPU_SPRITE");
            if (procedural == null)
            {
                operationsStandIn ??= new ComputeBuffer(1, 64);
                properties.SetBuffer(OperationsId, operationsStandIn);
            }
            sequence = nextSequence++;
            all.Add(this);
            LiberaFxPostProcess.EnsureBuiltinHook();
        }

        internal static int Count => all.Count;

        internal static IEnumerable<string> SlotsInUse()
        {
            foreach (var draw in all)
                if (draw.active || draw.prepare != null) yield return draw.slot;
        }

        bool Visible(Camera camera)
        {
            if (disposed || !owner || !owner.gameObject.activeInHierarchy || (camera.cullingMask & (1 << owner.gameObject.layer)) == 0)
                return false;
            // Preview-scene cameras see only their own scene.
            var cameraScene = camera.scene;
            return !cameraScene.IsValid() || owner.gameObject.scene == cameraScene;
        }

        bool PrepareDraw(Camera camera)
        {
            if (prepare != null) active = prepare(camera);
            return active && instanceCount > 0;
        }

        // The per-camera values: copied by the command buffer when the draw is recorded.
        void Apply(LiberaFxRenderTargetSlotDefinition definition, Matrix4x4 viewProjection, bool depthTest, Vector2 slotSize)
        {
            var mode = blend ?? definition.Blend;
            // Add: One One; Max: Max One One; Alpha: SrcAlpha OneMinusSrcAlpha (alpha One OneMinusSrcAlpha);
            // Multiply: Zero SrcColor (alpha Zero SrcAlpha), destination x source.
            material.SetFloat(BlendOpId, (float)(mode == LiberaFxRenderTargetBlend.Max ? BlendOp.Max : BlendOp.Add));
            material.SetFloat(SrcBlendId, (float)(mode == LiberaFxRenderTargetBlend.Alpha ? BlendMode.SrcAlpha
                : mode == LiberaFxRenderTargetBlend.Multiply ? BlendMode.Zero : BlendMode.One));
            material.SetFloat(DstBlendId, (float)(mode == LiberaFxRenderTargetBlend.Alpha ? BlendMode.OneMinusSrcAlpha
                : mode == LiberaFxRenderTargetBlend.Multiply ? BlendMode.SrcColor : BlendMode.One));
            material.SetFloat(SrcBlendAlphaId, (float)(mode == LiberaFxRenderTargetBlend.Multiply ? BlendMode.Zero : BlendMode.One));
            material.SetFloat(DstBlendAlphaId, (float)(mode == LiberaFxRenderTargetBlend.Alpha ? BlendMode.OneMinusSrcAlpha
                : mode == LiberaFxRenderTargetBlend.Multiply ? BlendMode.SrcAlpha : BlendMode.One));
            var operations = 0;
            float time = 0, emission = 1;
            if (procedural != null)
            {
                procedural.BindFragment(material);
                operations = Math.Max(1, material.GetInteger(OperationCountId));
                time = material.GetFloat(LocalTimeId);
                emission = material.GetFloat(EmissionId);
            }
            properties.SetMatrix(ViewProjectionId, viewProjection);
            properties.SetVector(OriginId, Vector4.zero);
            properties.SetVector(InfoId, new Vector4(instanceCount, 4, particlesPerPart, (depthTest ? 1 : 0) | (particleValues && procedural != null ? 2 : 0)));
            properties.SetVector(ProgramInfoId, new Vector4(operations, 0, 0, 0));
            // Depth sign +1: a larger device z is nearer (reversed z).
            properties.SetVector(OptionsId, new Vector4(time, emission, SystemInfo.usesReversedZBuffer ? 1 : -1, 0));
            properties.SetVector(DepthMapId, new Vector4(1f / slotSize.x, 1f / slotSize.y, 0, 0));
        }

        internal void SetBuffers(ComputeBuffer instances, ComputeBuffer custom)
        {
            properties.SetBuffer(InstancesId, instances);
            properties.SetBuffer(CustomId, custom);
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            all.Remove(this);
            if (!material) return;
            if (Application.isPlaying) UnityEngine.Object.Destroy(material);
            else UnityEngine.Object.DestroyImmediate(material);
        }

        // ---- Per camera ----

        sealed class SlotTexture
        {
            internal RenderTexture texture;
            internal bool content;
        }

        // The distortion composite's input for camera: its last Prepare's distortion slot, or null.
        internal static RenderTexture Distortion(Camera camera) =>
            camera && frames.TryGetValue(camera, out var frame) && frame.Camera == camera ? frame.Distortion : null;

        internal static RenderTexture CameraTexture(Camera camera, string slot) =>
            camera && cameraTextures.TryGetValue(camera, out var textures) && textures.TryGetValue(slot, out var texture) && texture.content
                ? texture.texture : null;

        internal static void ReleaseCameraTextures(string slot)
        {
            foreach (var textures in cameraTextures.Values)
            {
                if (!textures.TryGetValue(slot, out var texture)) continue;
                Release(texture.texture);
                textures.Remove(slot);
            }
        }

        /// <summary>
        /// Before a camera renders (built-in: Camera.onPreCull; URP: AddRenderPasses): the bound slots that have draws for
        /// this camera, or that held content and must be cleared. GPU sprites build their instances for the camera here.
        /// Null when no slot needs a pass.
        /// </summary>
        internal static LiberaFxRenderTargetFrame Prepare(Camera camera)
        {
            if (!camera) return null;
            frames.TryGetValue(camera, out var frame);
            frame?.Reset(camera);
            if (all.Count == 0 && cameraTextures.Count == 0 ||
                camera.cameraType != CameraType.Game && camera.cameraType != CameraType.SceneView)
                return null;
            Prune();
            if (frame == null) frames[camera] = frame = new LiberaFxRenderTargetFrame();
            frame.Reset(camera);
            cameraTextures.TryGetValue(camera, out var textures);
            foreach (var definition in LiberaFxRenderTargetSlots.Slots)
            {
                if (!LiberaFxRenderTargetSlots.TryGetBinding(definition.Name, out var format, out var scale, out var game)) continue;
                var pass = frame.Begin(definition, game);
                foreach (var draw in all)
                    if (draw.slot == definition.Name && draw.Visible(camera) && draw.PrepareDraw(camera)) pass.draws.Add(draw);
                SlotTexture slotTexture = null;
                textures?.TryGetValue(definition.Name, out slotTexture);
                if (pass.draws.Count == 0)
                {
                    // Nothing draws: the consumer stops; a slot that held content is cleared once (and its game texture).
                    if (slotTexture == null || !slotTexture.content) continue;
                    slotTexture.content = false;
                    pass.texture = slotTexture.texture;
                    frame.Commit(pass);
                    continue;
                }
                pass.draws.Sort((a, b) => a.order != b.order ? a.order.CompareTo(b.order) : a.sequence.CompareTo(b.sequence));
                var width = Math.Max(1, Mathf.CeilToInt(camera.pixelWidth * scale));
                var height = Math.Max(1, Mathf.CeilToInt(camera.pixelHeight * scale));
                if (textures == null) cameraTextures[camera] = textures = new Dictionary<string, SlotTexture>(StringComparer.Ordinal);
                if (slotTexture == null) textures[definition.Name] = slotTexture = new SlotTexture();
                if (!slotTexture.texture || slotTexture.texture.width != width || slotTexture.texture.height != height ||
                    slotTexture.texture.graphicsFormat != format)
                {
                    Release(slotTexture.texture);
                    slotTexture.texture = new RenderTexture(new RenderTextureDescriptor(width, height, format, GraphicsFormat.None))
                    {
                        name = "LIBERA FX render target " + definition.Name, hideFlags = HideFlags.DontSave,
                        filterMode = FilterMode.Bilinear, wrapMode = TextureWrapMode.Clamp
                    };
                    slotTexture.texture.Create();
                    slotTexture.content = false;
                }
                pass.texture = slotTexture.texture;
                pass.clear = !definition.KeepWhileInUse || !slotTexture.content;
                slotTexture.content = true;
                frame.Commit(pass);
                if (definition.Consumer == LiberaFxRenderTargetSlots.DistortionComposite && frame.Distortion == null)
                    frame.Distortion = slotTexture.texture;
            }
            return frame.Passes.Count == 0 ? null : frame;
        }

        /// <summary>
        /// Records the frame's slot passes after the scene's translucency. depthTexture: the camera's depth texture is
        /// bound as _CameraDepthTexture (slots with Depth Test discard fragments behind the scene); without it the
        /// slots draw without the depth test.
        /// </summary>
        internal static void Record(CommandBuffer commands, LiberaFxRenderTargetFrame frame, bool depthTexture)
        {
            var camera = frame.Camera;
            var viewProjection = GL.GetGPUProjectionMatrix(camera.projectionMatrix, true) * camera.worldToCameraMatrix;
            foreach (var pass in frame.Passes)
            {
                commands.SetRenderTarget(pass.texture);
                if (pass.draws.Count == 0)
                {
                    commands.ClearRenderTarget(false, true, pass.definition.Clear);
                    if (pass.game) commands.Blit(pass.texture, pass.game);
                    continue;
                }
                if (pass.clear) commands.ClearRenderTarget(false, true, pass.definition.Clear);
                var size = new Vector2(pass.texture.width, pass.texture.height);
                foreach (var draw in pass.draws)
                {
                    draw.Apply(pass.definition, viewProjection, pass.definition.DepthTest && depthTexture, size);
                    commands.DrawProcedural(Matrix4x4.identity, draw.material, 0, MeshTopology.Triangles, checked(draw.instanceCount * 6), 1,
                        draw.properties);
                }
                if (pass.game) commands.Blit(pass.texture, pass.game);
            }
        }

        static void Prune()
        {
            deadCameras.Clear();
            foreach (var camera in cameraTextures.Keys)
                if (!camera) deadCameras.Add(camera);
            foreach (var camera in frames.Keys)
                if (!camera && !deadCameras.Contains(camera)) deadCameras.Add(camera);
            foreach (var camera in deadCameras)
            {
                if (cameraTextures.TryGetValue(camera, out var textures))
                    foreach (var texture in textures.Values) Release(texture.texture);
                cameraTextures.Remove(camera);
                frames.Remove(camera);
            }
        }

        static void Release(RenderTexture texture)
        {
            if (!texture) return;
            texture.Release();
            if (Application.isPlaying) UnityEngine.Object.Destroy(texture);
            else UnityEngine.Object.DestroyImmediate(texture);
        }
    }

    /// <summary>One camera's slot passes for one render (LiberaFxRenderTargetSprites.Prepare / Record).</summary>
    internal sealed class LiberaFxRenderTargetFrame
    {
        internal sealed class Pass
        {
            internal LiberaFxRenderTargetSlotDefinition definition;
            internal RenderTexture texture, game;
            internal bool clear;
            internal readonly List<LiberaFxRenderTargetSprites> draws = new List<LiberaFxRenderTargetSprites>();
        }

        readonly List<Pass> pool = new List<Pass>();
        internal readonly List<Pass> Passes = new List<Pass>();
        internal Camera Camera { get; private set; }
        // The first drawn slot whose consumer is the distortion composite (its RG are screen UV offsets).
        internal RenderTexture Distortion { get; set; }
        // A slot with draws tests them against the scene depth.
        internal bool NeedsDepth
        {
            get
            {
                foreach (var pass in Passes)
                    if (pass.draws.Count > 0 && pass.definition.DepthTest) return true;
                return false;
            }
        }

        internal bool HasDraws
        {
            get
            {
                foreach (var pass in Passes)
                    if (pass.draws.Count > 0) return true;
                return false;
            }
        }

        internal void Reset(Camera camera)
        {
            Camera = camera;
            Distortion = null;
            Passes.Clear();
        }

        internal Pass Begin(LiberaFxRenderTargetSlotDefinition definition, RenderTexture game)
        {
            if (pool.Count <= Passes.Count) pool.Add(new Pass());
            var pass = pool[Passes.Count];
            pass.definition = definition;
            pass.game = game;
            pass.texture = null;
            pass.clear = true;
            pass.draws.Clear();
            return pass;
        }

        internal void Commit(Pass pass) => Passes.Add(pass);
    }
}
