using System;
using System.Collections.Generic;
using System.Linq;
using UnityEngine;

namespace LiberaFx.Unity
{
    // A CPU Sprite Renderer (sprite-materials.md): every live particle (and every part of a Sprite editor
    // composition) is one instance of the built-in unit quad, drawn by procedural instancing with the
    // sprite's material. The Render Graph places it in effect world (position, right, up, size, color);
    // each instance carries four affine rows (Unity world, colour in the fourth) in _LiberaSpriteInstances
    // and the system custom-data channels 4-19 in _LiberaSpriteCustom: current rect, next rect,
    // (blend, frame position, frame count, phase), (age, normalized age, lifetime, random). A procedural
    // material also reads _LiberaSpriteMaterial (custom 0-15 and the particle index, channel 20).
    internal sealed unsafe partial class LiberaFxCpuParticleRenderInstance : IDisposable, ILiberaPostponedCard
    {
        internal static readonly int MaterialValuesId = Shader.PropertyToID("_LiberaSpriteMaterial");
        private static readonly int RowsId = Shader.PropertyToID("_Rows");
        private readonly LiberaFxPreparedCpuParticleRenderer definition;
        private readonly NativeCpuParticleMaterialValues[] materialBatch = new NativeCpuParticleMaterialValues[256];
        private uint[] extraSlots;
        private float[] extraBatch, extraPixels;
        private Texture2D extraTexture;
        private readonly Transform parent;
        private readonly LiberaFxRenderStatisticsCounter statistics;
        private LiberaFxRenderSubmission submission;
        private LiberaFxDrawPropertyState propertyState;
        private LiberaFxSpriteMaterialInstance spriteMaterial;
        // A sprite with a Procedural or default material under a Render Texture target draws into its slot instead of the
        // scene (LiberaFxRenderTargetSprites); an Engine Material sprite there draws its submission into the slot with its
        // own shader (the submission's sort carries the slot, LiberaFxRenderTargetMeshDraw).
        private LiberaFxRenderTargetSprites slotDraw;
        private LiberaFxSpriteQuad quad;
        private ComputeBuffer instanceBuffer, customBuffer, materialBuffer, rowsStandIn;
        private Vector4[] instances = Array.Empty<Vector4>(), custom = Array.Empty<Vector4>(), materialData = Array.Empty<Vector4>();
        private Matrix4x4[] places; // of a material that does not read our rows
        private readonly float[] flipbook = new float[12];
        private bool disposed;
        // #300: the draw has material parameters and its material reads them; the CPU path's rows.
        private bool readsParameters;
        private LiberaFxParameterRows parameterRows;
        // A CPU Model Renderer draws through its own submissions instead of the sprite quads.
        private LiberaFxCpuModelRenderer modelRenderer;
        // A CPU Metaball Renderer draws one Marching Cubes surface mesh instead of the sprite quads.
        private LiberaFxCpuMetaballRenderer metaballRenderer;
        // #171 a CPU Decal Renderer places one URP DecalProjector per particle instead of the sprite quads.
        private LiberaFxCpuDecalRenderer decalRenderer;
        // #150 a Light Renderer gives its particles to the cameras' fake lights or to point lights instead.
        private LiberaFxCpuLightRenderer lightRenderer;
        // #302 a renderer of the project: its own code draws the particles.
        private LiberaFxProjectRenderer projectRenderer;
        // Render Graph inputs and outputs for every live particle (grown on demand).
        private LiberaFxRenderGraph renderGraph;
        private int positionSlot, rightSlot, upSlot, sizeSlot, colorSlot;
        private uint[] drawOrder = Array.Empty<uint>(); // #168
        private NativeRenderParticle[] renderParticles = Array.Empty<NativeRenderParticle>();
        private NativeCpuParticleMaterialValues[] materialValues = Array.Empty<NativeCpuParticleMaterialValues>();
        private double[] renderCustom = Array.Empty<double>(), renderOutputs = Array.Empty<double>();

        private LiberaFxCpuParticleRenderInstance(Transform parent,
            LiberaFxPreparedCpuParticleRenderer definition,
            LiberaFxRenderStatisticsCounter statistics)
        {
            this.parent = parent;
            this.definition = definition;
            this.statistics = statistics;
        }

        internal Material Material => metaballRenderer?.Material ?? spriteMaterial?.material;

        // #135: whether a camera saw any of this card's submissions since the last call (clears the flags). Slot
        // draws, and cards with nothing submitted yet, count as seen.
        internal bool TakeSeen()
        {
            if (!string.IsNullOrEmpty(definition.sort.slot)) return true;
            var any = false;
            var submitted = false;
            void Take(LiberaFxRenderSubmission item)
            {
                if (item == null || !item.enabled) return;
                submitted = true;
                any |= item.seen;
                item.seen = false;
            }
            if (modelRenderer != null) foreach (var item in modelRenderer.Submissions) Take(item);
            else if (metaballRenderer != null) Take(metaballRenderer.Submission);
            else Take(submission);
            any |= !submitted;
            foreach (var copy in viewCopies) any |= copy.TakeSeen(); // #307: a further camera's copy counts too
            return any;
        }

        internal string VisibilityKind => modelRenderer != null ? "cpuModel" : metaballRenderer != null ? "cpuMetaball" : "cpuSprite";
        internal uint VisibilityKindIndex => modelRenderer != null ? 2u : metaballRenderer != null ? 3u : 1u;
        internal byte[] NodeIdBytes => definition.nodeIdBytes;
        internal string NodeId => definition.nodeId;
        // A CPU Metaball Renderer's surface (null for sprites and models).
        internal LiberaFxCpuMetaballRenderer Metaball => metaballRenderer;
        // A CPU Model Renderer (null for sprites and metaballs).
        internal LiberaFxCpuModelRenderer Model => modelRenderer;
        // A CPU Decal Renderer, a Light Renderer or one of the project: not drawn per camera, it follows LOD itself (LiberaFxLodViews.DrawnAnywhere).
        internal bool IsDecal => decalRenderer != null || lightRenderer != null || projectRenderer != null;
        internal LiberaFxCpuLightRenderer Light => lightRenderer;
        // #285: before Builds: a material that reads LOD Fade keeps its card drawing through a transition window.
        internal void MarkLodFade()
        {
            if (IsDecal) return; // scene objects, not per camera
            if (modelRenderer != null)
                foreach (var material in modelRenderer.Materials) LiberaFxLodFade.Mark(material, definition.sort);
            else LiberaFxLodFade.Mark(Material, definition.sort);
        }
        internal int InstanceCount => submission?.proceduralInstances ?? 0;
        // The sprites or model copies of the last frame; the scope sets 0 before each, as not every frame builds the card.
        internal int Drawn { get; set; }
        // #515: the picture of its scope that it was built from (LiberaScopePause), or 0.
        internal ulong Picture { get; set; }
        // Draw order and bounds from the package (#130, #133).
        internal LiberaFxDrawSort Sort => definition.sort;

        public static LiberaFxCpuParticleRenderInstance Create(
            Transform parent, LiberaFxPreparedCpuParticleRenderer definition,
            LiberaFxRenderStatisticsCounter statistics,
            IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources = null,
            Func<string, uint, Texture> resolveGenerated = null, float metresPerUnit = 1f)
        {
            var instance = new LiberaFxCpuParticleRenderInstance(parent, definition, statistics);
            instance.proceduralResources = proceduralResources; // #249: for the copies of other groups of cameras
            instance.resolveGenerated = resolveGenerated;
            instance.metresPerUnit = metresPerUnit;
            try
            {
                if (definition.model != null)
                {
                    instance.modelRenderer = new LiberaFxCpuModelRenderer(parent, definition, statistics, proceduralResources, resolveGenerated);
                    return instance;
                }
                if (definition.decal)
                {
                    instance.decalRenderer = new LiberaFxCpuDecalRenderer(parent, definition, proceduralResources, resolveGenerated);
                    return instance;
                }
                if (definition.project != null)
                {
                    instance.projectRenderer = new LiberaFxProjectRenderer(parent, definition);
                    return instance;
                }
                if (definition.description != null)
                {
                    instance.lightRenderer = new LiberaFxCpuLightRenderer(parent, definition, metresPerUnit);
                    return instance;
                }
                if (definition.metaball)
                {
                    instance.metaballRenderer = new LiberaFxCpuMetaballRenderer(parent, definition, statistics, proceduralResources, resolveGenerated);
                    return instance;
                }
                if (!SystemInfo.supportsComputeShaders || !SystemInfo.supportsInstancing)
                    throw new NotSupportedException("CPU sprites require compute buffers and GPU instancing.");
                instance.renderGraph = new LiberaFxRenderGraph(definition.renderGraph);
                instance.positionSlot = instance.renderGraph.Require("position", 3);
                instance.rightSlot = instance.renderGraph.Require("right", 3);
                instance.upSlot = instance.renderGraph.Require("up", 3);
                instance.sizeSlot = instance.renderGraph.Require("size", 2);
                instance.colorSlot = instance.renderGraph.Require("color", 4);
                instance.spriteMaterial = new LiberaFxSpriteMaterialInstance(definition.spriteMaterial, false, proceduralResources);
                instance.spriteMaterial.TellUnread();
                instance.readsParameters = definition.materialParameters != null;
                LiberaFxMaterialParameters.WarnUnread(definition.materialParameters, new[] { instance.spriteMaterial.material }, "Sprite " + definition.nodeId);
                instance.quad = definition.quad?.Lease() ?? new LiberaFxSpriteQuad();
                var prepared = definition.spriteMaterial;
                instance.propertyState = new LiberaFxDrawPropertyState(
                    1 + prepared.texturePropertyIds.Length + prepared.parameterPropertyIds.Length);
                LiberaFxSpriteMaterialInstance.Apply(prepared, instance.propertyState.block);
                instance.submission = new LiberaFxRenderSubmission(instance.propertyState, statistics);
                instance.submission.owner = parent;
                instance.submission.sort = definition.sort;
                instance.submission.useMeshRendererLighting = prepared.engineMaterial;
                instance.submission.Configure(instance.quad.Mesh, instance.spriteMaterial.material, 0,
                    parent.gameObject.layer, statistics);
                if (!string.IsNullOrEmpty(definition.sort.slot) && !definition.spriteMaterial.engineMaterial)
                    instance.slotDraw = new LiberaFxRenderTargetSprites(definition.sort, parent, instance.spriteMaterial.procedural, false);
                instance.CreateGpuSprites();
                return instance;
            }
            catch
            {
                instance.Dispose();
                throw;
            }
        }

        /// <summary>#388: a card of sprites that shows nothing of this play in the next one. Not with a copy of a project's material: the game can
        /// have changed the original meanwhile, and the next play shows it as it is then. Models, metaballs, decals and lights are made again.</summary>
        internal bool CanRest => !disposed && parent && submission != null && string.IsNullOrEmpty(definition.sort.slot) &&
            (!definition.spriteMaterial.engineMaterial || ReferenceEquals(spriteMaterial.material, definition.spriteMaterial.engineMaterial));

        /// <summary>The play is over. The buffers stay, for PlayAgain.</summary>
        internal void Rest()
        {
            ForgetPostponed();
            LiberaFxCpuSpriteBatches.Leave(batchMember);
            foreach (var copy in viewCopies) copy.Dispose();
            viewCopies.Clear();
            submission.Rest();
            gpuSprites?.ForgetReach();
            viewGroup = -1;
            drawnOnGpu = false;
            Drawn = 0;
            Picture = 0;
        }

        internal void PlayAgain()
        {
            if (batchMember != null) batchMember.alone = true;
            submission.Configure(quad.Mesh, spriteMaterial.material, 0, parent.gameObject.layer, statistics);
        }

        void UpdateCore(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId)
        {
            if (disposed || !parent)
            {
                throw new ObjectDisposedException(nameof(LiberaFxCpuParticleRenderInstance));
            }
            if (modelRenderer != null)
            {
                modelRenderer.Update(host, containerId, instanceId);
                Drawn = modelRenderer.Drawn;
                return;
            }
            if (metaballRenderer != null)
            {
                metaballRenderer.Update(host, containerId, instanceId);
                return;
            }
            if (decalRenderer != null)
            {
                decalRenderer.Update(host, containerId, instanceId);
                return;
            }
            if (lightRenderer != null)
            {
                lightRenderer.Update(host, containerId, instanceId);
                return;
            }
            if (projectRenderer != null)
            {
                projectRenderer.Update(host, containerId, instanceId);
                return;
            }
            var result = host.CpuParticleCount(containerId, instanceId, definition.systemIdBytes, out var count);
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("Could not read CPU particle count for " + definition.nodeId + ": " + result);
            var parts = definition.spriteAnimation?.partCount ?? 1;
            if (count == 0 || parts == 0)
            {
                LiberaFxCpuSpriteBatches.Leave(batchMember); // #265
                submission.enabled = false;
                if (slotDraw != null) slotDraw.active = false;
                return;
            }
            Drawn = checked((int)count * parts);
            spriteMaterial.Refresh(propertyState.block);
            var procedural = spriteMaterial.procedural != null;
            var extraCount = Math.Max(0, (definition.materialCustomSlots?.Length ?? 0) - 16);
            if (procedural && extraCount > 0)
            {
                extraSlots ??= definition.materialCustomSlots.Skip(16).ToArray();
                extraBatch ??= new float[checked(256 * extraCount)];
                if (LiberaNative.libera_particle_custom_texture_layout(count, (uint)extraCount, (uint)SystemInfo.maxTextureSize,
                    out var width, out var height, out _) != NativeResult.Ok)
                    throw new InvalidOperationException("Particle custom data exceeds this graphics device's texture limits.");
                if (!extraTexture || extraTexture.width != (int)width || extraTexture.height != (int)height)
                {
                    if (extraTexture) DestroyOwned(extraTexture);
                    extraTexture = new Texture2D((int)width, (int)height, TextureFormat.RGBAFloat, false, true)
                        { hideFlags = HideFlags.DontSave, filterMode = FilterMode.Point, wrapMode = TextureWrapMode.Clamp };
                    extraPixels = new float[checked((int)(width * height * 4))];
                }
                if (particleSource != null) extraPixels = particleSource.extraPixels; // #303: the same layout, filled by the card
                else Array.Clear(extraPixels, 0, extraPixels.Length);
            }
            // Effect world is the host world under the coordinate basis, relative to O (#144 stage 5); an unconnected Draw Matrix is identity
            // (the owner's transform is applied only when the graph wires Owner Matrix).
            var effectToWorld = host.EffectToHostMatrix();
            var drawMatrix = definition.drawRows != null
                ? LiberaFxRenderScope.ReadDrawTransform(host, containerId == null, containerId, instanceId, definition.drawRows)
                : Matrix4x4.identity;
            if (effectToWorld.determinant == 0)
                throw new InvalidOperationException("CPU particle batch cannot use a singular coordinate basis.");
            var total = (int)count;
            var customStride = renderGraph.CustomSlotCount;
            if (particleSource != null) // #303: a camera's copy
            {
                renderParticles = particleSource.renderParticles;
                renderCustom = particleSource.renderCustom;
                materialValues = particleSource.materialValues;
            }
            else
            {
                ReadParticles(host, containerId, instanceId, definition.systemIdBytes, total, ref renderParticles, ref renderCustom, customStride);
                if (procedural) LiberaFxReusedArrays.Grow(ref materialValues, total);
            }
            for (var first = 0; procedural && particleSource == null && first < total; first += 256)
            {
                var chunk = Math.Min(256, total - first);
                result = host.CpuParticleReadMaterial(containerId, instanceId, definition.systemIdBytes, (uint)first, materialBatch, out var written, definition.materialCustomSlots);
                if (result != NativeResult.Ok || written != chunk)
                    throw new InvalidOperationException("Could not read CPU particle material attributes: " + result);
                Array.Copy(materialBatch, 0, materialValues, first, chunk);
                if (extraCount > 0)
                {
                    result = host.CpuParticleReadMaterialCustom(containerId, instanceId, definition.systemIdBytes, (uint)first, extraSlots, extraBatch, out written);
                    if (result != NativeResult.Ok || written != chunk)
                        throw new InvalidOperationException("Could not read CPU particle custom data: " + result);
                    Array.Copy(extraBatch, 0, extraPixels, checked(first * extraCount), checked((int)written * extraCount));
                }
            }
            // #285: a card split per camera builds this copy for its camera; else the camera that draws the scope's Render View (#128).
            var own = LiberaFxLodViews.BuildCamera(definition.sort, parent);
            var cam = own ? own : LiberaFxRenderViewFilter.EffectCamera(definition.sort.renderView, parent, definition.viewDependent,
                    once: !string.IsNullOrEmpty(definition.sort.slot));
            drawnOnGpu = false;
            if (gpuSprites == null || !LiberaFxCpuSpriteGpu.Enabled) LiberaFxCpuSpriteBatches.Leave(batchMember); // #265
            if (gpuSprites != null && LiberaFxCpuSpriteGpu.Enabled)
            {
                UpdateOnGpu(host, renderGraph.ClockOf(host, containerId, instanceId), total, parts, procedural, extraCount, cam,
                    effectToWorld, drawMatrix);
                return;
            }
            // #285: the Render Graph outputs and the instance arrays below exist only on the CPU path (no compute, a
            // compiler fallback, or the parity reference); the GPU sprite chain above never allocates them.
            LiberaFxReusedArrays.Grow(ref renderOutputs, checked(total * renderGraph.Stride));
            renderGraph.SetContext(drawMatrix, definition.drawScale);
            renderGraph.SetView(cam, effectToWorld);
            renderGraph.SetHost(host, containerId, instanceId);
            renderGraph.Evaluate(renderParticles, total, renderCustom, customStride, renderOutputs);
            renderGraph.Sort(definition.sortMode, definition.sortMethod, definition.sortResolution, renderParticles, total, positionSlot, renderOutputs, ref drawOrder); // #168
            var stride = renderGraph.Stride;
            var instanceCount = checked(total * parts);
            Reserve(instanceCount);
            var placed = !spriteMaterial.ReadsInstances;
            if (placed) LiberaFxReusedArrays.Grow(ref places, instanceCount);
            ReserveMaterial(instanceCount, procedural);
            var minimum = new Vector3(float.PositiveInfinity, float.PositiveInfinity, float.PositiveInfinity);
            var maximum = new Vector3(float.NegativeInfinity, float.NegativeInfinity, float.NegativeInfinity);
            float extent = 0f, vertexReach = 0f;
            var written4 = 0;
            if (readsParameters) (parameterRows ??= new LiberaFxParameterRows(definition.materialParameters)).Begin(instanceCount, effectToWorld);
            var programTime = procedural ? spriteMaterial.procedural.FragmentTime : 0f; // one per effect: read outside the loop
            // Part-major instances preserve the Sprite editor's layer order; each part's particles in the draw order (#168).
            for (var part = 0; part < parts; ++part)
            for (var rank = 0; rank < total; ++rank)
            {
                var index = (int)drawOrder[rank];
                var particle = renderParticles[index];
                if (particle.id == 0)
                    throw new InvalidOperationException("Could not read a live CPU particle snapshot.");
                var row = index * stride;
                var center = Vector3At(row + positionSlot);
                var axisX = Vector3At(row + rightSlot);
                var axisY = Vector3At(row + upSlot);
                var width = ToFloat(renderOutputs[row + sizeSlot]);
                var height = ToFloat(renderOutputs[row + sizeSlot + 1]);
                var color = new Vector4(ToFloat(renderOutputs[row + colorSlot]), ToFloat(renderOutputs[row + colorSlot + 1]),
                    ToFloat(renderOutputs[row + colorSlot + 2]), ToFloat(renderOutputs[row + colorSlot + 3]));
                flipbook[0] = flipbook[1] = flipbook[4] = flipbook[5] = 0;
                flipbook[2] = flipbook[3] = flipbook[6] = flipbook[7] = 1;
                flipbook[8] = flipbook[9] = flipbook[11] = 0;
                flipbook[10] = 1;
                if (definition.spriteAnimation != null)
                {
                    var sprite = definition.spriteAnimation.Sample(part, particle.age);
                    definition.spriteAnimation.Flipbook(part, particle.age, definition.frameBlend, flipbook, 0);
                    // The part's placement on the quad: offset in units of size, then scale and turn.
                    center += axisX * (float)(width * sprite.x) + axisY * (float)(height * sprite.y);
                    width *= (float)sprite.scaleX;
                    height *= (float)sprite.scaleY;
                    var cosine = (float)Math.Cos(sprite.rotation);
                    var sine = (float)Math.Sin(sprite.rotation);
                    var turned = axisX * cosine + axisY * sine;
                    axisY = axisY * cosine - axisX * sine;
                    axisX = turned;
                }
                var normal = Vector3.Cross(axisX, axisY).normalized;
                if (normal == Vector3.zero) normal = Vector3.forward;
                var local = new Matrix4x4(axisX * width, axisY * height, normal, new Vector4(center.x, center.y, center.z, 1));
                var world = effectToWorld * local;
                instances[written4] = world.GetRow(0);
                instances[written4 + 1] = world.GetRow(1);
                instances[written4 + 2] = world.GetRow(2);
                instances[written4 + 3] = color;
                if (placed) places[written4 / 4] = world;
                if (readsParameters)
                {
                    parameterRows.Set(written4 / 4, renderOutputs, row);
                    vertexReach = Mathf.Max(vertexReach, parameterRows.Reach(written4 / 4));
                }
                var worldCenter = (Vector3)world.GetColumn(3);
                minimum = Vector3.Min(minimum, worldCenter);
                maximum = Vector3.Max(maximum, worldCenter);
                extent = Mathf.Max(extent, 0.5f * (((Vector3)world.GetColumn(0)).magnitude + ((Vector3)world.GetColumn(1)).magnitude));
                var random = (float)particle.random;
                custom[written4] = new Vector4(flipbook[0], flipbook[1], flipbook[2], flipbook[3]);
                custom[written4 + 1] = new Vector4(flipbook[4], flipbook[5], flipbook[6], flipbook[7]);
                custom[written4 + 2] = new Vector4(flipbook[8], flipbook[9], flipbook[10], flipbook[11]);
                custom[written4 + 3] = new Vector4((float)particle.age,
                    particle.life > 0 ? (float)Math.Max(0, Math.Min(1, particle.age / particle.life)) : 0f, (float)particle.life, random);
                if (procedural)
                {
                    var values = materialValues[index];
                    var m = (written4 / 4) * 5;
                    materialData[m] = *(Vector4*)values.custom;
                    materialData[m + 1] = *(Vector4*)(values.custom + 4);
                    materialData[m + 2] = *(Vector4*)(values.custom + 8);
                    materialData[m + 3] = *(Vector4*)(values.custom + 12);
                    materialData[m + 4] = new Vector4(index, programTime, 0, 0);
                }
                written4 += 4;
            }
            instanceBuffer.SetData(instances, 0, 0, written4);
            customBuffer.SetData(custom, 0, 0, written4);
            if (readsParameters) parameterRows.Upload(instanceCount);
            BindInstances(instanceBuffer, customBuffer, null, procedural, extraCount, instanceCount * 5, parameterRows);
            var bounds = new Bounds();
            extent += vertexReach; // #375
            bounds.SetMinMax(minimum - Vector3.one * extent, maximum + Vector3.one * extent);
            submission.layer = parent.gameObject.layer;
            submission.effectToWorld = effectToWorld;
            if (placed) submission.SetPlacedInstances(places, instanceCount, bounds);
            else submission.SetProceduralInstances(instanceCount, bounds);
            submission.enabled = slotDraw == null;
            if (slotDraw != null)
            {
                // The same instance buffers, drawn into the slot; instances are part-major (particle = instance % total).
                slotDraw.SetBuffers(instanceBuffer, customBuffer);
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
            statistics?.GeometryUpload(instanceCount * 4);
        }

        // Binds the instance buffers (rows, channels), the slot each instance draws (null: its own values) and the
        // Procedural Material's values (materialCount float4 of materialData) and extra custom data.
        private void BindInstances(ComputeBuffer rows, ComputeBuffer channels, ComputeBuffer drawnSlots, bool procedural,
            int extraCount, int materialCount, LiberaFxParameterRows parameters)
        {
            var block = propertyState.block;
            parameters?.Bind(block); // #300
            block.SetBuffer(LiberaFxSpriteMaterialInstance.InstancesId, rows);
            block.SetBuffer(LiberaFxSpriteMaterialInstance.CustomId, channels);
            block.SetBuffer(MaterialValuesId, materialBuffer);
            // #151 fix 2b: sorted on the GPU, an instance reads its particle's values by the slot it draws; D3D12 skips a
            // draw whose declared buffer is unbound, so the CPU path binds a stand-in.
            slotsStandIn ??= new ComputeBuffer(1, 4);
            block.SetBuffer(SpriteSlotsId, drawnSlots ?? slotsStandIn);
            block.SetInt(SpriteSortedId, drawnSlots != null ? 1 : 0);
            if (!procedural)
            {
                // A shader without a program declares _Rows too (an Engine Material that includes ours); a Procedural Material's are in
                // the block already (Refresh).
                rowsStandIn ??= new ComputeBuffer(1, 16);
                block.SetBuffer(RowsId, rowsStandIn);
                return;
            }
            materialBuffer.SetData(materialData, 0, 0, materialCount);
            block.SetInt("_ParticleExtraCount", extraCount);
            if (extraCount > 0)
            {
                extraTexture.SetPixelData(extraPixels, 0); extraTexture.Apply(false, false);
                block.SetTexture("_ParticleExtraValues", extraTexture);
                block.SetInt("_ParticleExtraWidth", extraTexture.width);
            }
        }

        // Grows the instance buffers (powers of two) to hold count instances. Of the CPU path alone: on the GPU chain the kernels write their own.
        private void Reserve(int count)
        {
            if (instanceBuffer == null || instanceBuffer.count < count * LiberaGpuLayout.InstanceRows)
            {
                var capacity = Mathf.NextPowerOfTwo(Math.Max(64, count));
                instanceBuffer?.Release();
                customBuffer?.Release();
                instanceBuffer = new ComputeBuffer(capacity * LiberaGpuLayout.InstanceRows, LiberaGpuLayout.RowStride);
                customBuffer = new ComputeBuffer(capacity * LiberaGpuLayout.SpriteChannelsRows, LiberaGpuLayout.RowStride);
                instances = new Vector4[capacity * LiberaGpuLayout.InstanceRows];
                custom = new Vector4[capacity * LiberaGpuLayout.SpriteChannelsRows];
            }
        }

        private void ReserveMaterial(int count, bool procedural)
        {
            // The sprite shader declares _LiberaSpriteMaterial in every variant; D3D12 skips a draw whose
            // declared buffer is unbound, so a non-procedural sprite still binds a minimal one.
            if (materialBuffer == null || procedural && materialBuffer.count < count * 5)
            {
                var capacity = procedural ? Mathf.NextPowerOfTwo(Math.Max(64, count)) : 1;
                materialBuffer?.Release();
                materialBuffer = new ComputeBuffer(capacity * 5, 16);
                materialData = new Vector4[capacity * 5];
            }
        }

        private Vector3 Vector3At(int offset) =>
            new Vector3(ToFloat(renderOutputs[offset]), ToFloat(renderOutputs[offset + 1]), ToFloat(renderOutputs[offset + 2]));

        private static float ToFloat(double value)
        {
            if (double.IsNaN(value) || double.IsInfinity(value) ||
                value < -float.MaxValue || value > float.MaxValue)
                throw new InvalidOperationException(
                    "CPU particle snapshot cannot be represented as finite Unity floats.");
            return (float)value;
        }

        /// <summary>Tests (#307): LiberaFxCpuSpriteGpu.ReachForDiagnostics of this sprite or model on the GPU chain.</summary>
        internal void ReachForDiagnostics(out double measured, out double reference)
        {
            if (modelRenderer != null) modelRenderer.ReachForDiagnostics(out measured, out reference);
            else gpuSprites.ReachForDiagnostics(InstanceCount / gpuSprites.Parts, out measured, out reference);
        }

        // Explicit diagnostics only: the last uploaded instances (rows and colour) and their channels 4-19.
        internal void ReadInstancesForDiagnostics(out Vector4[] rows, out Vector4[] channels)
        {
            if (drawnOnGpu)
            {
                gpuSprites.ReadInstances(InstanceCount / gpuSprites.Parts, out rows, out channels);
                return;
            }
            rows = new Vector4[InstanceCount * LiberaGpuLayout.InstanceRows];
            channels = new Vector4[InstanceCount * LiberaGpuLayout.SpriteChannelsRows];
            Array.Copy(instances, rows, Math.Min(rows.Length, instances.Length));
            Array.Copy(custom, channels, Math.Min(channels.Length, custom.Length));
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            slotDraw?.Dispose();
            slotDraw = null;
            LiberaFxCpuSpriteBatches.Leave(batchMember); // #265
            batchMember = null;
            modelRenderer?.Dispose();
            modelRenderer = null;
            metaballRenderer?.Dispose();
            metaballRenderer = null;
            decalRenderer?.Dispose();
            decalRenderer = null;
            lightRenderer?.Dispose();
            projectRenderer?.Dispose();
            projectRenderer = null;
            lightRenderer = null;
            if (submission != null) submission.Dispose();
            submission = null;
            foreach (var copy in viewCopies) copy.Dispose(); // #285
            viewCopies.Clear();
            renderGraph?.Dispose();
            renderGraph = null;
            gpuSprites?.Dispose();
            gpuSprites = null;
            slotsStandIn?.Release();
            slotsStandIn = null;
            parameterRows?.Dispose();
            parameterRows = null;
            instanceBuffer?.Release();
            customBuffer?.Release();
            materialBuffer?.Release();
            rowsStandIn?.Release();
            instanceBuffer = customBuffer = materialBuffer = rowsStandIn = null;
            spriteMaterial?.Dispose();
            spriteMaterial = null;
            quad?.Dispose();
            quad = null;
            if (extraTexture) DestroyOwned(extraTexture);
        }

        private static void DestroyOwned(UnityEngine.Object value)
        {
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }
    }
}
