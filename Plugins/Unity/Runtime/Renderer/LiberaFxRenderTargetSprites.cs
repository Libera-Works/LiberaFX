using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// One sprite renderer with a Procedural or default material under a Render Texture target (docs/design/post-process.md
    /// §1.2–§1.4, §2.1, #112; the slot pass is LiberaFxRenderTargetDraw): its quads are drawn into the camera's slot
    /// texture, depth-tested against the camera depth texture in the pixel shader, by the Shader SDK module
    /// RenderTargetSprite (Resources/LiberaRenderTargetSprite.shader) with the slot's blend or the renderer's override.
    /// The material is the sprite's Procedural Material (its pixel program, bound like the sprite material's) or the
    /// default sprite material (the instance colour). CPU and Direct Draw sprites bind their uploaded instance buffers;
    /// GPU sprites build their instances for each camera (prepare).
    /// </summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    internal sealed class LiberaFxRenderTargetSprites : LiberaFxRenderTargetDraw
    {
        static readonly int InstancesId = Shader.PropertyToID("_Instances"), CustomId = Shader.PropertyToID("_Custom"),
            ViewProjectionId = Shader.PropertyToID("_ViewProjection"), OriginId = Shader.PropertyToID("_Origin"),
            InfoId = Shader.PropertyToID("_Info"), ProgramInfoId = Shader.PropertyToID("_ProgramInfo"),
            OptionsId = Shader.PropertyToID("_Options"), DepthMapId = Shader.PropertyToID("_DepthMap"),
            RowsId = Shader.PropertyToID("_Rows"), StepCountId = Shader.PropertyToID("_StepCount"),
            LocalTimeId = Shader.PropertyToID("_LocalTime"), EmissionId = Shader.PropertyToID("_Emission");

        static ComputeBuffer rowsStandIn;
        static Shader shader;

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

        /// <summary>
        /// owner: the renderer's object (layer, scene, active); procedural: the sprite's Procedural Material or null for
        /// the default sprite; gpu: the shader variant that reads GPU particle slots; prepare (GPU): builds the instances
        /// for a camera and returns false when there is nothing to draw.
        /// </summary>
        internal LiberaFxRenderTargetSprites(LiberaFxDrawSort sort, Transform owner, LiberaFxProceduralResource procedural, bool gpu,
            Func<Camera, bool> prepare = null) : base(Supported(sort))
        {
            this.owner = owner;
            this.procedural = procedural;
            this.prepare = prepare;
            material = new Material(shader) { hideFlags = HideFlags.DontSave, name = "LIBERA FX render target sprite (" + slot + ")" };
            if (gpu) material.EnableKeyword("LIBERA_GPU_SPRITE");
            if (procedural == null)
            {
                if (rowsStandIn == null)
                {
                    rowsStandIn = new ComputeBuffer(1, 16);
                    LiberaGpuRetirement.Ending += rowsStandIn.Release;
                }
                properties.SetBuffer(RowsId, rowsStandIn);
            }
        }

        static LiberaFxDrawSort Supported(LiberaFxDrawSort sort)
        {
            if (!shader) shader = Resources.Load<Shader>("LiberaRenderTargetSprite");
            if (!shader || !shader.isSupported)
                throw new NotSupportedException("Render target sprites need Resources/LiberaRenderTargetSprite.shader (Shader Model 5).");
            return sort;
        }

        internal override bool InUse => active || prepare != null;

        protected override Transform LodOwner => owner;

        protected override bool PrepareFor(Camera camera)
        {
            if (!Visible(owner, camera)) return false;
            if (prepare != null) active = prepare(camera);
            return active && instanceCount > 0;
        }

        internal override void Record(CommandBuffer commands, LiberaFxRenderTargetFrame.Pass pass, LiberaFxRenderTargetFrame frame)
        {
            Apply(pass.definition, frame.ViewProjection, pass.depthTest, new Vector2(pass.texture.width, pass.texture.height));
            commands.DrawProcedural(Matrix4x4.identity, material, 0, MeshTopology.Triangles, checked(instanceCount * 6), 1, properties);
        }

        // The per-camera values: copied by the command buffer when the draw is recorded.
        void Apply(LiberaFxRenderTargetSlotDefinition definition, Matrix4x4 viewProjection, bool depthTest, Vector2 slotSize)
        {
            LiberaFxRenderTargetBlending.SetLiberaBlend(material, Mode(definition));
            var program = 0;
            float time = 0, emission = 1, surface = -2;
            if (procedural != null)
            {
                procedural.BindFragment(properties);
                program = 1;
                time = procedural.FragmentTime;
                emission = (float)procedural.definition.emission;
                surface = procedural.definition.Surface;
            }
            properties.SetMatrix(ViewProjectionId, viewProjection);
            properties.SetVector(OriginId, Vector4.zero);
            properties.SetVector(InfoId, new Vector4(instanceCount, 4, particlesPerPart, (depthTest ? 1 : 0) | (particleValues && procedural != null ? 2 : 0)));
            properties.SetVector(ProgramInfoId, new Vector4(program, 0, 0, 0));
            // Depth sign +1: a larger device z is nearer (reversed z).
            properties.SetVector(OptionsId, new Vector4(time, emission, SystemInfo.usesReversedZBuffer ? 1 : -1, surface));
            properties.SetVector(DepthMapId, new Vector4(1f / slotSize.x, 1f / slotSize.y, 0, 0));
        }

        internal void SetBuffers(ComputeBuffer instances, ComputeBuffer custom)
        {
            properties.SetBuffer(InstancesId, instances);
            properties.SetBuffer(CustomId, custom);
        }

        public override void Dispose()
        {
            if (Disposed) return;
            base.Dispose();
            if (!material) return;
            if (Application.isPlaying) UnityEngine.Object.Destroy(material);
            else UnityEngine.Object.DestroyImmediate(material);
        }
    }
}
