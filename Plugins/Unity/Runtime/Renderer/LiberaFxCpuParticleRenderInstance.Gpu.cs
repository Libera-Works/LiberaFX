using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #151 fix 2b (docs/design/cpu-particle-speed.md): a CPU Sprite Renderer with a GPU program draws through the GPU
    // sprite chain (LiberaFxCpuSpriteGpu). The particles read for the CPU path are packed by Core and uploaded with the
    // CPU evaluator's view, projection and draw context; the instance buffers the sprite material reads are then written
    // on the GPU. Render Texture slots stay on the CPU path.
    internal sealed partial class LiberaFxCpuParticleRenderInstance
    {
        private static readonly int SpriteSlotsId = Shader.PropertyToID("_LiberaSpriteSlots"),
            SpriteSortedId = Shader.PropertyToID("_LiberaSpriteSorted");
        private LiberaFxCpuSpriteGpu gpuSprites;
        private ComputeBuffer slotsStandIn;
        private bool drawnOnGpu;
        private float[] randoms = Array.Empty<float>();
        private readonly double[] gpuProjection = new double[4];

        // Whether this sprite draws through the GPU sprite chain this frame (diagnostics and tests).
        internal bool DrawnOnGpu => drawnOnGpu;

        private void CreateGpuSprites()
        {
            if (definition.cpuSpriteGpu == null) return;
            // #285 stage 1: under a Render Texture target too. A sorted Procedural Material sprite there stays on the CPU
            // path: the slot draw reads particle values per instance (part-major), which sorted GPU instances are not in.
            if (slotDraw != null && spriteMaterial.procedural != null && definition.sortMode != 0) return;
            try
            {
                gpuSprites = new LiberaFxCpuSpriteGpu(definition.cpuSpriteGpu, definition.spriteAnimation, definition.frameBlend,
                    definition.sortMode, definition.sortMethod, definition.sortResolution, definition.sortBox,
                    definition.sortBoxCenter, definition.sortBoxExtent, materialParameters: definition.materialParameters,
                    readsParameters: readsParameters);
            }
            catch (Exception exception) when (exception is InvalidOperationException || exception is NotSupportedException)
            {
                // A device or timeline the GPU chain cannot take: this sprite draws on the CPU path.
                Debug.LogWarning("LiberaFX: CPU sprite " + definition.nodeId + " stays on the CPU path: " + exception.Message);
                gpuSprites = null;
            }
        }

        private unsafe void UpdateOnGpu(NativeInstance.NativeSpawnableHostBase host, float time, int total, int parts, bool procedural, int extraCount,
            Camera cam, Matrix4x4 effectToWorld, Matrix4x4 drawMatrix)
        {
            var program = definition.cpuSpriteGpu;
            var instanceCount = checked(total * parts);
            Reserve(procedural ? total * parts : 1, procedural);
            // A Procedural Material sprite's random is its material value standard.w, as on the CPU path.
            if (procedural)
            {
                if (randoms.Length < total) randoms = new float[total];
                for (var index = 0; index < total; ++index) randoms[index] = materialValues[index].standard.w;
            }
            var view = LiberaGpuParticleRuntime.RenderView(cam, effectToWorld);
            LiberaGpuParticleRuntime.RenderProjection(cam, effectToWorld, gpuProjection);
            var quality = host.HostQuality;
            var tier = quality.Availability == HostQualityAvailability.Known ? (int)quality.Tier + 1 : 0;
            var finish = host.FinishState.ShaderValues(); // #290
            // Auto bounds from this frame's CPU positions (cpu-particle-speed.md, "Bounds"): through the Draw Matrix when the
            // Render Graph's Position is drawn, then effect world to Unity world.
            var mode = definition.sort.mode;
            var measure = (mode == LiberaFxBoundsMode.Auto || mode == LiberaFxBoundsMode.Engine) &&
                program.positionSource != NativeCpuSpriteGpu.PositionNone;
            var positions = default(NativeCpuSpriteGpuBox);
            var estimate = -1.0;
            if (measure)
            {
                var toWorld = program.positionSource == NativeCpuSpriteGpu.PositionDrawnParticle ? effectToWorld * drawMatrix : effectToWorld;
                positions = gpuSprites.PositionBox(renderParticles, total, toWorld);
                estimate = gpuSprites.SizeReach(renderParticles, total, definition.drawScale, Math.Max(Axes(effectToWorld), Axes(toWorld)));
            }
            var customSlots = renderGraph.CustomSlotCount;
            // #265: in the shared simulation's completion the draw joins its batch instead of drawing alone.
            if (BatchesOnGpu(procedural, extraCount))
            {
                var member = batchMember ??= new LiberaFxCpuSpriteBatches.Member();
                member.sprites = gpuSprites;
                member.material = spriteMaterial.material;
                member.prepared = definition.spriteMaterial;
                member.quad = quad;
                member.owner = parent;
                member.layer = parent.gameObject.layer;
                member.sort = definition.sort;
                member.statistics = statistics;
                member.particles = renderParticles;
                member.count = total;
                member.custom = renderCustom;
                member.customSlots = customSlots;
                member.randoms = procedural ? randoms : null;
                member.materialValues = materialValues;
                member.procedural = procedural;
                member.view = view;
                member.drawMatrix = drawMatrix;
                member.effectToWorld = effectToWorld;
                Array.Copy(gpuProjection, member.projection, 4);
                member.drawScale = definition.drawScale;
                member.tier = tier;
                member.finish = finish;
                member.time = time;
                member.camera = cam ? cam.transform.position : Vector3.zero;
                member.viewGroup = viewGroup;
                member.viewCamera = viewGroup >= 0 ? cam : null;
                member.measure = measure;
                member.positions = positions;
                member.estimate = estimate;
                if (procedural && LiberaFxCpuSpriteBatches.Diagnostics) member.materialDescription = spriteMaterial.procedural.FragmentDescription();
                member.fragment = procedural ? spriteMaterial.procedural : null; // the flush works the key out
                // A member alone in its key at the last build (or new) draws itself and only enrols.
                member.drew = member.alone;
                LiberaFxCpuSpriteBatches.Submit(member);
                if (!member.drew)
                {
                    submission.enabled = false; // the batch draws it
                    drawnOnGpu = true;
                    return;
                }
            }
            else LiberaFxCpuSpriteBatches.Leave(batchMember);
            gpuSprites.Draw(renderParticles, total, renderCustom, customSlots, procedural ? randoms : null, view, time, gpuProjection,
                drawMatrix, definition.drawScale, tier, finish, effectToWorld);
            if (measure) gpuSprites.Measure(total, positions, effectToWorld);
            drawnOnGpu = true;
            if (procedural)
            {
                // Sorted, the values are per particle (read by the slot each instance draws); else per instance, part-major.
                var perInstance = !gpuSprites.Sorted;
                var rows = perInstance ? instanceCount : total;
                var programTime = spriteMaterial.procedural.FragmentTime; // one per effect: read outside the loop
                for (var instance = 0; instance < rows; ++instance)
                {
                    var index = instance % total;
                    var values = materialValues[index];
                    var m = instance * 5;
                    materialData[m] = Vector(values.custom0);
                    materialData[m + 1] = Vector(values.custom1);
                    materialData[m + 2] = Vector(values.custom2);
                    materialData[m + 3] = Vector(values.custom3);
                    materialData[m + 4] = new Vector4(index, programTime, 0, 0);
                }
                BindInstances(gpuSprites.Instances, gpuSprites.Channels, gpuSprites.Sorted ? gpuSprites.DrawnSlots : null, true,
                    extraCount, rows * 5, gpuSprites.Parameters);
            }
            else BindInstances(gpuSprites.Instances, gpuSprites.Channels, null, false, extraCount, 0, gpuSprites.Parameters);
            // Bounds (bounds.md): Fixed and Camera boxes come from the package (the submission resolves them); Auto is this
            // frame's position box grown by the reach; else (a Position that is not the particle position, or the reach not
            // known yet) the scene-wide box.
            Bounds bounds;
            if (measure && positions.valid != 0 && gpuSprites.ReachMargin(estimate, out var margin))
            {
                var low = new Vector3((float)(positions.min[0] - margin), (float)(positions.min[1] - margin), (float)(positions.min[2] - margin));
                var high = new Vector3((float)(positions.max[0] + margin), (float)(positions.max[1] + margin), (float)(positions.max[2] + margin));
                bounds = new Bounds();
                bounds.SetMinMax(low, high);
            }
            else
            {
                var extent = 1.0e5f * LiberaFxDrawSort.UnitsPerMetre(effectToWorld);
                bounds = new Bounds(Vector3.zero, 2 * new Vector3(extent, extent, extent));
            }
            submission.layer = parent.gameObject.layer;
            submission.effectToWorld = effectToWorld;
            submission.SetProceduralInstances(instanceCount, bounds);
            submission.enabled = slotDraw == null;
            if (slotDraw != null)
            {
                // #285 stage 1: the GPU-written instance buffers (world rows, channels), drawn into the slot as the CPU
                // path's; instances are part-major (particle = instance % total), unsorted (see CreateGpuSprites).
                slotDraw.SetBuffers(gpuSprites.Instances, gpuSprites.Channels);
                slotDraw.properties.SetBuffer(MaterialValuesId, materialBuffer);
                slotDraw.instanceCount = instanceCount;
                slotDraw.particlesPerPart = total;
                slotDraw.particleValues = procedural;
                if (procedural)
                {
                    slotDraw.material.SetInt("_ParticleExtraCount", extraCount);
                    if (extraCount > 0)
                    {
                        slotDraw.material.SetTexture("_ParticleExtraValues", extraTexture);
                        slotDraw.material.SetInt("_ParticleExtraWidth", extraTexture.width);
                    }
                }
                slotDraw.active = true;
            }
            statistics?.GeometryUpload(total);
        }

        // #265: this draw's member of its batch (LiberaFxCpuSpriteBatches) while it batches.
        private LiberaFxCpuSpriteBatches.Member batchMember;

        /// <summary>#265: set by the scope: it also draws ribbons or GPU particles, or another CPU card shares this card's
        /// Sort Group (a draw stack keeps its own submissions: a batch per card would interleave overlapping stacks).</summary>
        internal bool Stacked;

        // Whether this frame's draw joins a batch: the shared simulation is collecting, and nothing views hide per effect
        // (LOD entry) and it is not in a draw stack; a Position output carries the members' places. A card split per camera
        // joins with each camera's copy (#307): 16 effects seen by two cameras are two batches, not 32 draws.
        private bool BatchesOnGpu(bool procedural, int extraCount)
        {
            var sort = definition.sort;
            return LiberaFxCpuSpriteBatches.Collecting && !Stacked && slotDraw == null && extraCount == 0 && sort.order == 0 &&
                (sort.lod == null || sort.lodEntry < 0) &&
                definition.cpuSpriteGpu.slots[0] >= 0 && (!procedural || spriteMaterial.procedural != null);
        }

        private static float Axes(Matrix4x4 matrix) => Mathf.Max(((Vector3)matrix.GetColumn(0)).magnitude,
            Mathf.Max(((Vector3)matrix.GetColumn(1)).magnitude, ((Vector3)matrix.GetColumn(2)).magnitude));
    }
}
