using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// One renderer under a Render Texture target (docs/design/post-process.md §1.2–§1.4, §2.1, #112, #132): it never
    /// reaches the scene colour. Per camera, after the scene's translucency, every bound slot is cleared to its clear
    /// value (InUse slots keep their content while drawn) and its draws are recorded into the camera's slot texture in
    /// target.order (#130, ties in creation order) with the slot's blend or the renderer's override (#129).
    /// Sprites with a Procedural or default material (LiberaFxRenderTargetSprites) draw with the Shader SDK module
    /// RenderTargetSprite, which depth-tests in its pixel shader. Every other renderer (models, ribbons, metaballs,
    /// Engine Material sprites: LiberaFxRenderTargetMeshDraw) draws with its own material's shader into the slot
    /// texture plus a slot-sized depth buffer that holds the scene depth (Shader SDK module RenderTargetDepth) when the
    /// slot depth-tests, else far: its ZTest discards fragments behind the scene and its own depth writes stay there.
    /// </summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    internal abstract class LiberaFxRenderTargetDraw : IDisposable
    {
        static readonly int DepthMapId = Shader.PropertyToID("_DepthMap");
        static readonly List<LiberaFxRenderTargetDraw> all = new List<LiberaFxRenderTargetDraw>();
        static readonly Dictionary<Camera, Dictionary<string, SlotTexture>> cameraTextures = new Dictionary<Camera, Dictionary<string, SlotTexture>>();
        static readonly Dictionary<Camera, LiberaFxRenderTargetFrame> frames = new Dictionary<Camera, LiberaFxRenderTargetFrame>();
        static readonly List<LiberaFxRenderTargetDraw> candidates = new List<LiberaFxRenderTargetDraw>(); // of one slot and camera
        static readonly List<Camera> deadCameras = new List<Camera>();
        static readonly MaterialPropertyBlock depthProperties = new MaterialPropertyBlock();
        static Material depthMaterial;
        static long nextSequence;

        internal readonly string slot;
        internal readonly int order;
        // The renderer's blend override (target.blend), or null for the slot's blend.
        internal readonly LiberaFxRenderTargetBlend? blend;
        // #128: the scope's Render View; the draw records only for cameras that draw it.
        readonly LiberaFxName renderView;
        // #254: the renderer's quality / LOD entry; the draw records only for cameras whose band includes it.
        readonly LiberaFxDrawSort lodSort;
        readonly long sequence;
        bool disposed;

        protected LiberaFxRenderTargetDraw(LiberaFxDrawSort sort)
        {
            if (sort == null || string.IsNullOrEmpty(sort.slot)) throw new ArgumentException("A render target draw needs its slot.");
            slot = sort.slot;
            order = sort.order;
            blend = sort.slotBlend;
            renderView = sort.renderView;
            lodSort = sort;
            sequence = nextSequence++;
            all.Add(this);
            LiberaFxPostProcess.EnsureBuiltinHook();
        }

        protected bool Disposed => disposed;

        /// <summary>The draw uses its material's own shader: the pass binds a depth buffer and the camera matrices.</summary>
        internal virtual bool UsesDepthBuffer => false;

        /// <summary>The draw has something for its slot (LiberaFxRenderTargetSlots.GetUnboundSlotsInUse).</summary>
        internal abstract bool InUse { get; }

        /// <summary>Before the camera renders: false when the draw is hidden from camera or has nothing to draw.</summary>
        protected abstract bool PrepareFor(Camera camera);

        /// <summary>#254: the scope owner the LOD distance is measured from, or null when PrepareFor checks LOD itself.</summary>
        protected virtual Transform LodOwner => null;

        // #336: the GPU system behind the draw, which can share its stages with the slot's other systems; null for any other draw.
        internal Func<LiberaGpuBillboardSubmission> gpuSystem;

        internal LiberaGpuBillboardSubmission GpuSystem(Camera camera) =>
            gpuSystem != null && Visible(LodOwner, camera) ? gpuSystem() : null;

        /// <summary>Records the draw into the bound slot texture (pass.texture, and pass.depth for depth-buffer draws).</summary>
        internal abstract void Record(CommandBuffer commands, LiberaFxRenderTargetFrame.Pass pass, LiberaFxRenderTargetFrame frame);

        /// <summary>The blend this draw writes with into a slot of definition.</summary>
        internal LiberaFxRenderTargetBlend Mode(LiberaFxRenderTargetSlotDefinition definition) => blend ?? definition.Blend;

        public virtual void Dispose()
        {
            if (disposed) return;
            disposed = true;
            all.Remove(this);
        }

        // Owner-based visibility: the owner's layer is in the camera's mask, it is active, and a preview-scene camera
        // sees only its own scene.
        internal static bool Visible(Transform owner, Camera camera)
        {
            if (!owner || !owner.gameObject.activeInHierarchy || (camera.cullingMask & (1 << owner.gameObject.layer)) == 0) return false;
            var cameraScene = camera.scene;
            return !cameraScene.IsValid() || owner.gameObject.scene == cameraScene;
        }

        internal static int Count => all.Count;

        internal static IEnumerable<string> SlotsInUse()
        {
            foreach (var draw in all)
                if (draw.InUse) yield return draw.slot;
        }

        // ---- Per camera ----

        sealed class SlotTexture
        {
            internal RenderTexture texture, depth;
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
                Release(texture.depth);
                textures.Remove(slot);
            }
        }

        /// <summary>
        /// Before a camera renders (built-in: Camera.onPreCull; URP: AddRenderPasses): the bound slots that have draws for
        /// this camera, or that held content and must be cleared. GPU renderers build their per-camera data here.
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
                candidates.Clear();
                foreach (var draw in all)
                    if (!draw.disposed && draw.slot == definition.Name &&
                        LiberaFxRenderViewFilter.Draws(camera, draw.renderView) &&
                        (!draw.LodOwner || LiberaFxLodViews.Draws(camera, draw.lodSort, draw.LodOwner))) // #254 LOD per camera
                        candidates.Add(draw);
                LiberaGpuDrawStages.RunSlot(candidates, camera);
                foreach (var draw in candidates)
                    if (draw.PrepareFor(camera)) pass.draws.Add(draw);
                candidates.Clear();
                SlotTexture slotTexture = null;
                textures?.TryGetValue(definition.Name, out slotTexture);
                if (pass.draws.Count == 0)
                {
                    // Nothing draws: a slot that held content is cleared once (and its game texture).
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
                    Release(slotTexture.depth);
                    slotTexture.depth = null;
                    slotTexture.texture = new RenderTexture(new RenderTextureDescriptor(width, height, format, GraphicsFormat.None))
                    {
                        name = "LIBERA FX render target " + definition.Name, hideFlags = HideFlags.DontSave,
                        filterMode = FilterMode.Bilinear, wrapMode = TextureWrapMode.Clamp
                    };
                    slotTexture.texture.Create();
                    slotTexture.content = false;
                }
                // Draws with their own shaders depth-test against a slot-sized depth buffer (made on first use).
                if (pass.UsesDepthBuffer && !slotTexture.depth)
                {
                    slotTexture.depth = new RenderTexture(new RenderTextureDescriptor(width, height, RenderTextureFormat.Depth, 32))
                    {
                        name = "LIBERA FX render target depth " + definition.Name, hideFlags = HideFlags.DontSave
                    };
                    slotTexture.depth.Create();
                }
                pass.texture = slotTexture.texture;
                pass.depth = slotTexture.depth;
                pass.clear = !definition.KeepWhileInUse || !slotTexture.content;
                slotTexture.content = true;
                frame.Commit(pass);
                if (definition.Name == LiberaFxRenderTargetSlots.Distortion && frame.Distortion == null)
                    frame.Distortion = slotTexture.texture;
            }
            return frame.Passes.Count == 0 ? null : frame;
        }

        /// <summary>
        /// Records the frame's slot passes after the scene's translucency. depthTexture: the camera's depth texture is
        /// bound as _CameraDepthTexture (slots with Depth Test discard fragments behind the scene); without it the
        /// slots draw without the depth test. Passes with depth-buffer draws leave the view and projection set to the
        /// camera's for the slot texture.
        /// </summary>
        internal static void Record(CommandBuffer commands, LiberaFxRenderTargetFrame frame, bool depthTexture)
        {
            var camera = frame.Camera;
            frame.ViewProjection = GL.GetGPUProjectionMatrix(camera.projectionMatrix, true) * camera.worldToCameraMatrix;
            foreach (var pass in frame.Passes)
            {
                if (pass.draws.Count == 0)
                {
                    commands.SetRenderTarget(pass.texture);
                    commands.ClearRenderTarget(false, true, pass.definition.Clear);
                    if (pass.game) commands.Blit(pass.texture, pass.game);
                    continue;
                }
                pass.depthTest = pass.definition.DepthTest && depthTexture;
                if (pass.depth)
                {
                    commands.SetRenderTarget(pass.texture, pass.depth);
                    if (pass.clear) commands.ClearRenderTarget(false, true, pass.definition.Clear);
                    FillDepth(commands, pass);
                    commands.SetViewProjectionMatrices(camera.worldToCameraMatrix, camera.projectionMatrix);
                }
                else
                {
                    // Without a word about depth Unity may bind the screen's, and each of the two is a pipeline of its own (#579).
                    commands.SetRenderTarget(pass.texture, BuiltinRenderTextureType.None);
                    if (pass.clear) commands.ClearRenderTarget(false, true, pass.definition.Clear);
                }
                foreach (var draw in pass.draws) draw.Record(commands, pass, frame);
                if (pass.game) commands.Blit(pass.texture, pass.game);
            }
        }

        // The pass's depth buffer: the scene depth under each slot texel when the slot depth-tests, else far.
        static void FillDepth(CommandBuffer commands, LiberaFxRenderTargetFrame.Pass pass)
        {
            if (pass.depthTest && !depthMaterial)
            {
                var shader = Resources.Load<Shader>("LiberaRenderTargetDepth");
                if (shader && shader.isSupported)
                    depthMaterial = new Material(shader) { hideFlags = HideFlags.DontSave, name = "LIBERA FX render target depth" };
            }
            if (!pass.depthTest || !depthMaterial)
            {
                commands.ClearRenderTarget(true, false, Color.clear, 1f);
                return;
            }
            depthProperties.SetVector(DepthMapId, new Vector4(1f / pass.texture.width, 1f / pass.texture.height, 0, 0));
            commands.DrawProcedural(Matrix4x4.identity, depthMaterial, 0, MeshTopology.Triangles, 3, 1, depthProperties);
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
                    foreach (var texture in textures.Values)
                    {
                        Release(texture.texture);
                        Release(texture.depth);
                    }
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

    /// <summary>One camera's slot passes for one render (LiberaFxRenderTargetDraw.Prepare / Record).</summary>
    internal sealed class LiberaFxRenderTargetFrame
    {
        internal sealed class Pass
        {
            internal LiberaFxRenderTargetSlotDefinition definition;
            // depth: the slot-sized depth buffer when a draw uses its own shader, else null.
            internal RenderTexture texture, depth, game;
            internal bool clear, depthTest;
            internal readonly List<LiberaFxRenderTargetDraw> draws = new List<LiberaFxRenderTargetDraw>();

            internal bool UsesDepthBuffer
            {
                get
                {
                    foreach (var draw in draws)
                        if (draw.UsesDepthBuffer) return true;
                    return false;
                }
            }
        }

        readonly List<Pass> pool = new List<Pass>();
        internal readonly List<Pass> Passes = new List<Pass>();
        internal Camera Camera { get; private set; }
        // World to clip for the slot textures (render into texture), set when the frame is recorded.
        internal Matrix4x4 ViewProjection { get; set; }
        // The slot that the module Distortion reads, when something draws into it (its RG are screen UV offsets).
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
            pass.depth = null;
            pass.clear = true;
            pass.depthTest = false;
            pass.draws.Clear();
            return pass;
        }

        internal void Commit(Pass pass) => Passes.Add(pass);
    }
}
