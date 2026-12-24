using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // GPU sprites (sprite-materials.md): after the Render Graph, the shader SDK's gpu-sprite-instances kernel
    // (Resources/LiberaGpuSpriteInstances.compute) writes one instance per particle slot and composition part:
    // four affine rows (Unity world, colour in the fourth) in _LiberaSpriteInstances and the system channels
    // 4-19 in _LiberaSpriteCustom, the same layout CPU sprites upload. The built-in unit quad is then drawn by
    // procedural instancing with the sprite's material: the built-in default sprite material, a Procedural
    // Material (Resources/LiberaSprite.shader) or an Engine Material whose shader includes LiberaSprite.hlsl.
    // Dead slots write zero rows, so their triangles collapse. No readback.
    public sealed partial class LiberaGpuParticleRuntime
    {
        static readonly int SpriteTimelineId = Shader.PropertyToID("_Timeline"), SpriteCustomId = Shader.PropertyToID("_Custom"),
            SpriteInstancesId = Shader.PropertyToID("_Instances"), SpriteSlotsId = Shader.PropertyToID("_Slots"),
            SpriteMoreSlotsId = Shader.PropertyToID("_MoreSlots"), SpriteInfoId = Shader.PropertyToID("_SpriteInfo"),
            SpritePartsId = Shader.PropertyToID("_LiberaSpriteParts");
        LiberaFxSpriteMaterialInstance spriteMaterial;
        LiberaFxPreparedSpriteMaterial spritePrepared;
        ComputeShader spriteKernel;
        int spriteKernelIndex, spriteParts = 1;
        ComputeBuffer spriteInstances, spriteCustom;
        // #168: the particle slot each quad instance draws (gpu-sprite-instances DrawnSlots); the material reads it when sorted.
        ComputeBuffer spriteDrawnSlots;
        LiberaFxParameterRows parameterRows; // #300: the sprite's or model's material parameters (null: none, or unread)
        bool spriteFrameBlend;
        readonly Vector4[] spriteRows = new Vector4[6];

        // The Procedural Material of the sprite, when its material is one.
        LiberaFxProceduralResource proceduralMaterial => spriteMaterial?.procedural;

        internal Material SpriteMaterial => spriteMaterial?.material;
        internal int SpriteInstanceCount => program == null ? 0 : program.capacity * spriteParts;

        // The sprite's material (built-in default, procedural or Engine Material) and frame blending.
        internal void ConfigureSprite(LiberaFxPreparedSpriteMaterial prepared,
            IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources, bool frameBlend = false, float metresPerUnit = 1f)
        {
            RejectSelectedMutation();
            if (!IsConfigured || gpuProgram.IsModel) throw new InvalidOperationException("Configure a GPU sprite program first.");
            if (prepared == null) throw new ArgumentNullException(nameof(prepared));
            var atlas = prepared.FirstTexture;
            if (spriteAnimation != null && atlas && !spriteAnimation.TextureMatches(atlas.width, atlas.height))
                throw new InvalidOperationException("GPU particle sprite source image dimensions do not match its authored cells.");
            var next = new LiberaFxSpriteMaterialInstance(prepared, true, proceduralResources, metresPerUnit);
            resources?.InvalidateScope();
            spriteMaterial?.Dispose();
            spriteMaterial = next;
            spritePrepared = prepared;
            spriteFrameBlend = frameBlend;
            ConfigureParameters(new[] { next.material });
        }

        // #300: only a draw with parameters writes and binds their rows.
        void ConfigureParameters(Material[] materials)
        {
            LiberaFxMaterialParameters.WarnUnread(gpuProgram.materialParameters, materials, "GPU Particle " + name);
            parameterRows?.Dispose();
            parameterRows = gpuProgram.materialParameters != null ? new LiberaFxParameterRows(gpuProgram.materialParameters) : null;
        }

        // After the instance kernel, over the same outputs and order.
        void DispatchParameters(int parts) =>
            parameterRows?.Write(renderOutputs, gpuProgram.renderStride, IsSorted ? sortOrder : null, program.capacity, parts, false,
                effectToWorld);

        // The Sprite editor timeline (null: one whole-texture quad per particle) and the quad presentation.
        internal void ConfigureSpriteAnimation(ParticleSpriteAnimation animation)
        {
            RejectSelectedMutation();
            animation?.ValidateGpuPrecision();
            var atlas = spritePrepared?.FirstTexture;
            if (animation != null && atlas && !animation.TextureMatches(atlas.width, atlas.height))
                throw new InvalidOperationException("GPU particle sprite source image dimensions do not match its authored cells.");
            var values = animation?.values;
            var data = new Vector4[Math.Max(1, (values?.Length ?? 0) / 4)];
            for (var i = 0; i < (values?.Length ?? 0); i += 4)
                data[i / 4] = new Vector4((float)values[i], (float)values[i + 1], (float)values[i + 2], (float)values[i + 3]);
            var parts = Math.Max(1, animation?.partCount ?? 1);
            var instanceCount = checked(program.capacity * parts);
            var next = new ComputeBuffer(data.Length, 16, ComputeBufferType.Structured);
            Mesh nextQuad = null;
            ComputeBuffer nextArgs = null, nextInstances = null, nextCustom = null, nextDrawnSlots = null;
            ComputeShader nextKernel = null;
            try
            {
                next.SetData(data);
                nextQuad = CreateQuad();
                nextArgs = new ComputeBuffer(1, 5 * sizeof(uint), ComputeBufferType.IndirectArguments);
                nextArgs.SetData(new uint[] { nextQuad.GetIndexCount(0), (uint)instanceCount, nextQuad.GetIndexStart(0), nextQuad.GetBaseVertex(0), 0 });
                if (!gpuProgram.IsModel)
                {
                    var source = Resources.Load<ComputeShader>("LiberaGpuSpriteInstances");
                    if (source == null || !source.HasKernel("Instances"))
                        throw new InvalidOperationException("The GPU sprite instance shader is missing from Resources.");
                    nextKernel = LiberaComputeClone.Of(source);
                    nextInstances = new ComputeBuffer(instanceCount * 4, 16);
                    nextInstances.SetData(new Vector4[instanceCount * 4]);
                    nextCustom = new ComputeBuffer(instanceCount * 4, 16);
                    nextCustom.SetData(new Vector4[instanceCount * 4]);
                    nextDrawnSlots = new ComputeBuffer(instanceCount, 4);
                    nextDrawnSlots.SetData(new uint[instanceCount]);
                }
            }
            catch
            {
                next.Release();
                nextArgs?.Release();
                nextInstances?.Release();
                nextCustom?.Release();
                nextDrawnSlots?.Release();
                if (nextQuad != null) DestroyOwnedObject(nextQuad);
                if (nextKernel != null) DestroyOwnedObject(nextKernel);
                throw;
            }
            resources.ReplacePresentation(new LiberaGpuParticleResources.Presentation(nextArgs, next, nextQuad));
            ReleaseSpriteInstances();
            spriteAnimation = animation;
            spriteParts = parts;
            spriteKernel = nextKernel;
            spriteInstances = nextInstances;
            spriteCustom = nextCustom;
            spriteDrawnSlots = nextDrawnSlots;
            if (spriteKernel == null) return;
            spriteKernelIndex = spriteKernel.FindKernel("Instances");
            var slots = gpuProgram.renderSlots;
            spriteKernel.SetBuffer(spriteKernelIndex, OutputsId, renderOutputs);
            spriteKernel.SetBuffer(spriteKernelIndex, SpriteInstancesId, spriteInstances);
            spriteKernel.SetBuffer(spriteKernelIndex, SpriteCustomId, spriteCustom);
            spriteKernel.SetBuffer(spriteKernelIndex, DrawnSlotsId, spriteDrawnSlots);
            spriteKernel.SetInt(CapacityId, program.capacity);
            spriteKernel.SetInt(OutputStrideId, gpuProgram.renderStride);
            spriteKernel.SetInts(SpriteSlotsId, slots[0], slots[1], slots[2], 0);
            spriteKernel.SetInts(SpriteMoreSlotsId, slots[3], slots[4], 0, 0);
        }

        // After EvaluateRenderGraph: the quad instances of state, placed by worldMatrix (effect world to
        // Unity world). The quad keeps the Render Graph axes, so the model-space basis rows are identity.
        void DispatchSprites(LiberaGpuParticleResources state, LiberaGpuParticleResources.Presentation presentation, Matrix4x4 worldMatrix,
            bool sortDone = false)
        {
            for (var row = 0; row < 3; ++row)
            {
                spriteRows[row] = worldMatrix.GetRow(row);
                spriteRows[3 + row] = Matrix4x4.identity.GetRow(row);
            }
            spriteKernel.SetBuffer(spriteKernelIndex, ParticlesId, DrawParticles(state)); // #250
            spriteKernel.SetInt(ParticleBaseId, DrawBase(state)); // #278
            spriteKernel.SetBuffer(spriteKernelIndex, SpriteTimelineId, presentation.sprite);
            // #168: rank r draws slot Order[r].y when sorted (SpriteInfo.w).
            spriteKernel.SetBuffer(spriteKernelIndex, OrderId, sortDone ? sortOrder : DispatchSort(state));
            spriteKernel.SetInts(SpriteInfoId, spriteParts, spriteFrameBlend ? 1 : 0, spriteAnimation != null ? 1 : 0, IsSorted ? 1 : 0);
            spriteKernel.SetVectorArray(RowsId, spriteRows);
            state.MarkSubmitted();
            spriteKernel.Dispatch(spriteKernelIndex, (SpriteInstanceCount + 63) / 64, 1, 1);
            MeasureParticles(spriteInstances, SpriteInstanceCount, presentation.quad); // #413
            DispatchParameters(spriteParts);
        }

        void BindSpriteProperties(LiberaGpuParticleResources state)
        {
            properties.SetBuffer(LiberaFxSpriteMaterialInstance.InstancesId, spriteInstances);
            properties.SetBuffer(LiberaFxSpriteMaterialInstance.CustomId, spriteCustom);
            properties.SetBuffer(DrawParticlesId, DrawParticles(state));
            properties.SetInt(DrawParticleBaseId, DrawBase(state)); // #278
            properties.SetBuffer("LiberaGpuCustomBuffer", DrawCustom(state));
            properties.SetInt(SpritePartsId, spriteParts);
            properties.SetBuffer(MaterialSlotsId, spriteDrawnSlots);
            properties.SetInt(MaterialSortedId, IsSorted ? 1 : 0);
            parameterRows?.Bind(properties); // #300
            if (spritePrepared != null) LiberaFxSpriteMaterialInstance.Apply(spritePrepared, properties);
            if (proceduralMaterial != null) spriteMaterial.Refresh(properties);
            else if (rowsStandIn != null) properties.SetBuffer("_Rows", rowsStandIn);
        }

        void DrawSprites(LiberaGpuParticleResources state, LiberaGpuParticleResources.Presentation presentation, Camera camera,
            Vector3 emitterPosition, Matrix4x4 worldMatrix, Material material, bool dispatched = false)
        {
            if (spriteKernel == null || material == null) return;
            if (!dispatched) DispatchSprites(state, presentation, worldMatrix); // else the stages did (#336)
            BindSpriteProperties(state);
            var bounds = drawTransformConnected
                ? TransformBounds(new Bounds(Vector3.zero, boundsSize), effectToWorld * drawRows)
                : new Bounds(emitterPosition, boundsSize);
            LiberaFxLodFade.Apply(properties, material, camera, drawSort, transform); // #285
            Graphics.DrawMeshInstancedIndirect(presentation.quad, 0, drawSort.Prioritized(material),
                SortedBounds(drawSort, bounds, camera, material), presentation.args, 0, properties,
                ShadowCastingMode.Off, false, gameObject.layer, camera);
            DrawCount++;
        }

        // A sprite with a Procedural or default material under a Render Texture target (sort.slot): drawn into its slot by
        // LiberaFxRenderTargetSprites, which asks for this camera's instances when it records the slot (PrepareSlotSprites);
        // null draws into the scene (LiberaGpuParticleRuntime.Slots.cs).
        LiberaFxRenderTargetSprites slotSprites;

        // The slot draw's per-camera instances: this camera's Render Graph and sprite instances (part-minor), bound with
        // the particle buffers the material reads. False when there is nothing to draw for camera.
        bool PrepareSlotSprites(Camera camera)
        {
            if (!IsConfigured || selectedFrame != null || spriteKernel == null || spriteAnimation?.partCount == 0 ||
                billboardSubmission == null || !billboardSubmission.Accepts(camera))
                return false;
            var draw = slotSprites;
            var staged = billboardSubmission.TakeSlot(camera); // #336
            if (staged == LiberaGpuStagedState.Skipped) return false;
            using (var consumer = resources.AcquireLegacyConsumer())
            {
                var state = consumer.Owner;
                if (staged != LiberaGpuStagedState.Ready)
                {
                    if (!EvaluateRenderGraph(state, camera, elapsed, billboardSizeScale, effectToWorld, drawRows)) return false;
                    DispatchSprites(state, consumer.Draw, effectToWorld);
                }
                draw.SetBuffers(spriteInstances, spriteCustom);
                draw.properties.SetBuffer(DrawParticlesId, DrawParticles(state));
                draw.properties.SetInt(DrawParticleBaseId, DrawBase(state)); // #278
                draw.properties.SetBuffer("LiberaGpuCustomBuffer", DrawCustom(state));
                draw.properties.SetInt("LiberaGpuCustomStride", program.customFloatStride);
                draw.properties.SetInt(SpritePartsId, spriteParts);
                draw.properties.SetBuffer(MaterialSlotsId, spriteDrawnSlots);
                draw.properties.SetInt(MaterialSortedId, IsSorted ? 1 : 0);
            }
            draw.instanceCount = SpriteInstanceCount;
            draw.particlesPerPart = 0;
            draw.particleValues = true;
            DrawCount++;
            return true;
        }

        // Explicit diagnostics only: the sprite instances for camera, four rows (rows 0-2, colour) and four
        // channel vectors (4-19) per instance, part-minor (instance = slot * parts + part).
        public void ReadSpriteInstancesForDiagnostics(Camera camera, out Vector4[] rows, out Vector4[] channels)
        {
            if (!IsConfigured || gpuProgram.IsModel || spriteKernel == null)
                throw new InvalidOperationException("No GPU sprite is configured.");
            using (var consumer = resources.AcquireLegacyConsumer())
            {
                if (!EvaluateRenderGraph(consumer.Owner, camera, elapsed, billboardSizeScale, effectToWorld, drawRows))
                    throw new InvalidOperationException("No Render Graph is configured.");
                DispatchSprites(consumer.Owner, consumer.Draw, effectToWorld);
            }
            rows = new Vector4[SpriteInstanceCount * 4];
            channels = new Vector4[SpriteInstanceCount * 4];
            spriteInstances.GetData(rows);
            spriteCustom.GetData(channels);
        }

        void ReleaseSpriteInstances()
        {
            spriteInstances?.Release();
            spriteCustom?.Release();
            spriteDrawnSlots?.Release();
            spriteInstances = spriteCustom = spriteDrawnSlots = null;
            if (spriteKernel != null) DestroyOwnedObject(spriteKernel);
            spriteKernel = null;
        }

        void ReleaseSprite()
        {
            ReleaseRenderTarget();
            ReleaseSpriteInstances();
            spriteMaterial?.Dispose();
            spriteMaterial = null;
            spritePrepared = null;
            spriteParts = 1;
            spriteFrameBlend = false;
            parameterRows?.Dispose();
            parameterRows = null;
        }
    }
}
