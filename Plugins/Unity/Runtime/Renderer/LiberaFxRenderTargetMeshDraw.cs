using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// A renderer under a Render Texture target that draws with its own material's shader (#132, post-process.md §5 R4):
    /// models, ribbons and metaballs (CPU, Direct and GPU), GPU Ribbon Renderers and Engine Material sprites. The slot pass
    /// (LiberaFxRenderTargetDraw) binds the slot texture with a slot-sized depth buffer (the scene depth when the slot
    /// depth-tests) and the camera's view and projection; record then issues the renderer's draw on the command buffer
    /// with Blended(material): a per-draw copy of the material whose blend properties carry the slot's blend (shared
    /// Engine Materials are never changed) and Pass(material): its forward pass.
    /// Limits (Unity): the slot blend replaces the material's own blend only through the blend properties its shader
    /// exposes (_SrcBlend / _DstBlend / _BlendOp and their alpha forms as URP and the built-in shaders use them, or the
    /// _Libera* forms of Libera's own shaders); a shader with a fixed blend keeps it. Max needs a _BlendOp property.
    /// The depth test is the shader's own ZTest against the scene depth, so a shader with ZTest Always ignores it.
    /// </summary>
    internal sealed class LiberaFxRenderTargetMeshDraw : LiberaFxRenderTargetDraw
    {
        static readonly ShaderTagId LightMode = new ShaderTagId("LightMode");

        readonly Transform owner;
        readonly Func<Camera, bool> prepare;
        readonly Action<CommandBuffer, LiberaFxRenderTargetMeshDraw> record;
        readonly Func<bool> inUse;
        // Source material -> its blended copy and forward pass (rebuilt when the source's shader changes).
        readonly Dictionary<Material, (Material copy, int pass)> copies = new Dictionary<Material, (Material, int)>();
        LiberaFxRenderTargetBlend mode;

        /// <summary>
        /// owner: the renderer's object (layer, scene, active), or null when prepare checks visibility itself; prepare:
        /// false when there is nothing to draw for the camera (GPU renderers build their per-camera data here); record:
        /// issues the draw on the command buffer; inUse: the renderer has something for its slot.
        /// </summary>
        internal LiberaFxRenderTargetMeshDraw(LiberaFxDrawSort sort, Transform owner, Func<Camera, bool> prepare,
            Action<CommandBuffer, LiberaFxRenderTargetMeshDraw> record, Func<bool> inUse) : base(sort)
        {
            this.owner = owner;
            this.prepare = prepare ?? throw new ArgumentNullException(nameof(prepare));
            this.record = record ?? throw new ArgumentNullException(nameof(record));
            this.inUse = inUse ?? (() => true);
        }

        internal override bool UsesDepthBuffer => true;
        internal override bool InUse => !Disposed && inUse();

        /// <summary>The camera the slot pass records for (valid inside record).</summary>
        internal Camera Camera { get; private set; }

        /// <summary>World to clip for the slot texture (render into texture; valid inside record).</summary>
        internal Matrix4x4 ViewProjection { get; private set; }

        protected override Transform LodOwner => owner;

        protected override bool PrepareFor(Camera camera) => (ReferenceEquals(owner, null) || Visible(owner, camera)) && prepare(camera);

        internal override void Record(CommandBuffer commands, LiberaFxRenderTargetFrame.Pass pass, LiberaFxRenderTargetFrame frame)
        {
            mode = Mode(pass.definition);
            Camera = frame.Camera;
            ViewProjection = frame.ViewProjection;
            record(commands, this);
        }

        /// <summary>The slot-blended copy of source for the current record.</summary>
        internal Material Blended(Material source) => Entry(source).copy;

        /// <summary>The forward pass of source's shader (what the camera's own render would draw).</summary>
        internal int Pass(Material source) => Entry(source).pass;

        static readonly int FogId = Shader.PropertyToID("_LiberaFog");

        (Material copy, int pass) Entry(Material source)
        {
            if (!copies.TryGetValue(source, out var entry) || !entry.copy || entry.copy.shader != source.shader)
            {
                if (entry.copy) Destroy(entry.copy);
                entry = (new Material(source) { hideFlags = HideFlags.DontSave, name = source.name + " (LIBERA FX slot " + slot + ")" },
                    ForwardPass(source));
                copies[source] = entry;
            }
            else entry.copy.CopyPropertiesFromMaterial(source);
            LiberaFxRenderTargetBlending.SetBlend(entry.copy, mode);
            entry.copy.SetFloat(FogId, 0); // a slot is no scene
            return entry;
        }

        // URP: UniversalForward / UniversalForwardOnly / SRPDefaultUnlit / untagged; built-in: ForwardBase / Always /
        // untagged. Shadow, depth, meta and additive light passes never draw into a slot.
        static int ForwardPass(Material material)
        {
            var shader = material.shader;
            var scriptable = GraphicsSettings.currentRenderPipeline != null;
            for (var index = 0; index < material.passCount; ++index)
            {
                var tag = shader.FindPassTagValue(index, LightMode).name ?? "";
                if (scriptable ? tag is "" or "UniversalForward" or "UniversalForwardOnly" or "SRPDefaultUnlit"
                    : tag is "" or "ForwardBase" or "Always")
                    return index;
            }
            return 0;
        }

        public override void Dispose()
        {
            if (Disposed) return;
            base.Dispose();
            foreach (var entry in copies.Values)
                if (entry.copy) Destroy(entry.copy);
            copies.Clear();
        }

        static void Destroy(UnityEngine.Object value)
        {
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }
    }

    /// <summary>
    /// A slot's blend as Unity blend state (post-process.md §1.3): Add One One; Max BlendOp Max, One One; Alpha SrcAlpha
    /// OneMinusSrcAlpha (alpha One OneMinusSrcAlpha); Multiply Zero SrcColor (alpha Zero SrcAlpha), destination x source.
    /// </summary>
    internal static class LiberaFxRenderTargetBlending
    {
        static readonly int[] LiberaIds =
        {
            Shader.PropertyToID("_LiberaBlendOp"), Shader.PropertyToID("_LiberaSrcBlend"), Shader.PropertyToID("_LiberaDstBlend"),
            Shader.PropertyToID("_LiberaSrcBlendAlpha"), Shader.PropertyToID("_LiberaDstBlendAlpha")
        };
        static readonly int[] CommonIds =
        {
            Shader.PropertyToID("_BlendOp"), Shader.PropertyToID("_SrcBlend"), Shader.PropertyToID("_DstBlend"),
            Shader.PropertyToID("_SrcBlendAlpha"), Shader.PropertyToID("_DstBlendAlpha")
        };

        internal static void Factors(LiberaFxRenderTargetBlend mode, out BlendOp op, out BlendMode source, out BlendMode destination,
            out BlendMode sourceAlpha, out BlendMode destinationAlpha)
        {
            op = mode == LiberaFxRenderTargetBlend.Max ? BlendOp.Max : BlendOp.Add;
            source = mode == LiberaFxRenderTargetBlend.Alpha ? BlendMode.SrcAlpha : mode == LiberaFxRenderTargetBlend.Multiply ? BlendMode.Zero : BlendMode.One;
            destination = mode == LiberaFxRenderTargetBlend.Alpha ? BlendMode.OneMinusSrcAlpha
                : mode == LiberaFxRenderTargetBlend.Multiply ? BlendMode.SrcColor : BlendMode.One;
            sourceAlpha = mode == LiberaFxRenderTargetBlend.Multiply ? BlendMode.Zero : BlendMode.One;
            destinationAlpha = mode == LiberaFxRenderTargetBlend.Alpha ? BlendMode.OneMinusSrcAlpha
                : mode == LiberaFxRenderTargetBlend.Multiply ? BlendMode.SrcAlpha : BlendMode.One;
        }

        /// <summary>The Shader SDK's dynamic blend properties (_LiberaBlendOp and the four _Libera* factors).</summary>
        internal static void SetLiberaBlend(Material material, LiberaFxRenderTargetBlend mode) => Set(material, mode, LiberaIds, false);

        /// <summary>Every blend property material's shader exposes: the _Libera* forms and the common _BlendOp / _SrcBlend forms.</summary>
        internal static void SetBlend(Material material, LiberaFxRenderTargetBlend mode)
        {
            Set(material, mode, LiberaIds, true);
            Set(material, mode, CommonIds, true);
        }

        static void Set(Material material, LiberaFxRenderTargetBlend mode, int[] ids, bool onlyExisting)
        {
            Factors(mode, out var op, out var source, out var destination, out var sourceAlpha, out var destinationAlpha);
            var values = new[] { (float)op, (float)source, (float)destination, (float)sourceAlpha, (float)destinationAlpha };
            for (var index = 0; index < ids.Length; ++index)
                if (!onlyExisting || material.HasProperty(ids[index])) material.SetFloat(ids[index], values[index]);
        }
    }
}
