using System;
using System.Collections.Generic;
using System.Linq;
using UnityEngine;

namespace LiberaFx.Unity
{
    // GPU programs of a package scope (#139): Core reads and checks the scope's GPU JSON once (libera_gpu_payload_*,
    // liberafx/engine/Gpu/LbGpuPayload.h). Unity only applies what is its own: one renderer per program, its GPU program and
    // texture bindings, the identity strings resolved into Unity assets and the project's render target slots.
    internal sealed partial class LiberaFxUnityBindingLookup
    {
        private unsafe LiberaFxPreparedGpuProgram ResolveGpuProgram(NativeGpuPayload payload, uint index, string renderView)
        {
            var info = payload.Program(index);
            var nodeId = NativeDescriptions.Guid(info.nodeId);
            // Unity runs one renderer per GPU program (Spawn, Update, RenderSprite).
            if (info.rendererCount != 1)
                throw new NotSupportedException("The Unity GPU backend requires exactly one sprite renderer per GPU node.");
            var renderer = payload.Renderer(index, 0);
            var gpuProgram = LiberaGpuProgram.FromCore(payload, index, 0, effectName);
            LiberaFxProjectShaders.Require(gpuProgram); // #327
            var metadata = gpuProgram.Metadata;
            var isModel = gpuProgram.IsModel;
            var isMetaball = gpuProgram.IsMetaball;
            var isDecal = gpuProgram.IsDecal;
            // #509: the package says all that a program needs, so it plays without an entry in a binding asset.
            if (!gpuPrograms.TryGetValue(nodeId, out var configured))
                configured = new LiberaFxUnityGpuProgramBinding { nodeId = nodeId, spawnRate = 100, sizeScale = isModel ? 1 : (float)renderer.sizeScale };
            if (float.IsNaN(configured.spawnRate) || float.IsInfinity(configured.spawnRate) || configured.spawnRate < 0 ||
                float.IsNaN(configured.sizeScale) || float.IsInfinity(configured.sizeScale) ||
                configured.sizeScale <= 0 || configured.sizeScale > 10000)
                throw new InvalidOperationException("Unity GPU spawn rate or size scale is invalid for " + nodeId + ".");
            if (!isModel && Math.Abs(renderer.sizeScale - configured.sizeScale) > 0.0001)
                throw new InvalidOperationException("Unity GPU renderer size binding is mismatched for " + nodeId + ".");
            var generated = GeneratedResources(payload, index, info.resourceCount);
            var generatedIds = new HashSet<string>(generated.Select(reference => reference.resourceId), StringComparer.Ordinal);
            var programTextures = WithNamedTextures(metadata, configured.textures, nodeId);
            ValidateGpuTextures(metadata, programTextures, nodeId, generatedIds, gpuProgram);
            var materials = RendererMaterials(payload, index, NativeDescriptions.ListMaterials, renderer.materialCount);
            var textures = RendererTextures(payload, index, NativeDescriptions.ListTextures, renderer.textureCount);
            var inputs = RendererInputs(payload, index, NativeDescriptions.ListInputs, renderer.inputCount);
            var proceduralMaterial = (renderer.flags & NativeDescriptions.RendererHasProceduralMaterial) != 0
                ? NativeDescriptions.Guid(renderer.proceduralMaterial) : null;
            var sizeScale = 1f;
            LiberaFxPreparedSpriteMaterial spriteMaterial = null;
            LiberaFxPreparedRenderNode model = null;
            LiberaFxPreparedMetaballMaterial metaballMaterial = null, decalMaterial = null;
            ParticleSpriteAnimation spriteAnimation = null;
            // #181: a Procedural Model on the Model pin: the scope's mesh, drawn with its Procedural Material or white, or with an
            // Engine Material (#380): then model has the material and no mesh.
            var proceduralModel = isModel && (renderer.flags & NativeDescriptions.RendererHasProceduralModel) != 0
                ? NativeDescriptions.Guid(renderer.proceduralModel) : null;
            if (isModel && (proceduralModel == null || renderer.modelMaterialCount != 0))
            {
                // A GPU Model Renderer draws its model (after Core's Material pin merge) with the model's materials.
                model = ResolveRenderNode(new LiberaFxRenderNodePayload
                {
                    nodeId = nodeId, kind = "model",
                    assetPath = payload.String(NativeDescriptions.StringRendererModelAsset, index, 0),
                    billboard = (renderer.flags & NativeDescriptions.RendererModelBillboard) != 0,
                    materials = RendererMaterials(payload, index, NativeDescriptions.ListModelMaterials, renderer.modelMaterialCount),
                    textures = RendererTextures(payload, index, NativeDescriptions.ListModelTextures, renderer.modelTextureCount),
                    inputs = RendererInputs(payload, index, NativeDescriptions.ListModelInputs, renderer.modelInputCount)
                }, false, proceduralModel != null);
                if (model.mesh == null && proceduralModel == null)
                    throw new InvalidOperationException("Unity GPU model renderer " + nodeId + " requires a bound Unity Mesh.");
            }
            else if (isMetaball)
            {
                // Its own material (docs/design/metaball-renderer.md): Engine Material, Procedural Material or the
                // built-in default lit vertex-colour material; never a sprite material.
                sizeScale = (float)renderer.sizeScale;
                metaballMaterial = ResolveMetaballMaterial(nodeId, proceduralMaterial, materials, textures, inputs, null,
                    "GPU Metaball Renderer " + nodeId);
            }
            else if (isDecal)
            {
                // #175: the decal's Engine Material (a URP decal material), or none for URP's default decal.
                decalMaterial = materials.Length == 0 ? null : ResolveMetaballMaterial(nodeId, null, materials, textures, inputs, null,
                    "GPU Decal Renderer " + nodeId);
            }
            else if (!isModel)
            {
                sizeScale = (float)renderer.sizeScale;
                spriteMaterial = ResolveSpriteMaterial(payload.String(NativeDescriptions.StringRendererMaterial, index, 0),
                    proceduralMaterial, materials, textures, inputs, "GPU Renderer " + nodeId,
                    new Vector3((float)renderer.softDistance, (float)renderer.cameraFadeStart, (float)renderer.cameraFadeLength));
                if ((renderer.flags & NativeDescriptions.RendererHasSpriteAnimation) != 0)
                {
                    spriteAnimation = new ParticleSpriteAnimation
                    {
                        version = (int)renderer.spriteAnimationVersion, partCount = (int)renderer.spriteAnimationPartCount,
                        values = payload.Values<double>(NativeDescriptions.ValuesRendererSpriteAnimation, index, 0)
                    };
                    spriteAnimation.Validate();
                    var atlas = spriteMaterial.FirstTexture;
                    if (atlas && !spriteAnimation.TextureMatches(atlas.width, atlas.height))
                        throw new InvalidOperationException("GPU particle sprite source image dimensions do not match its authored cells.");
                }
            }
            try
            {
                LiberaGpuParticleRuntime.ValidateSpawnableConfiguration(gpuProgram,
                    isModel || isMetaball || isDecal ? null : spriteMaterial.engineMaterial, programTextures, generatedIds);
            }
            catch (ArgumentException error)
            {
                throw new InvalidOperationException("Unity GPU binding " + nodeId + " is invalid: " + error.Message, error);
            }
            var topologyDraws = new LiberaGpuTopologyDrawPayload[info.topologyDrawCount];
            var topologyMaterials = new LiberaFxPreparedMetaballMaterial[topologyDraws.Length];
            for (var draw = 0u; draw < topologyDraws.Length; ++draw)
            {
                // A Ribbon renderer under a Render Texture target draws into its slot (LiberaGpuParticleRuntime.Topology.cs).
                var topology = TopologyDraw(payload, index, draw, renderView, scopeLevels);
                topologyDraws[draw] = topology;
                // #140: a publish-only topology is built for Topology Points and never drawn. #181: a ribbon takes its
                // texture only through its Material pin: a Procedural Material's texture or an Engine Material's surface.
                if (topology.publishOnly || topology.material == "builtin:default-ribbon") continue;
                var described = payload.Topology(index, draw);
                var procedural = (described.flags & NativeDescriptions.TopologyHasProceduralMaterial) != 0
                    ? NativeDescriptions.Guid(described.proceduralMaterial) : null;
                topologyMaterials[draw] = ResolveMetaballMaterial(nodeId, procedural,
                    TopologyMaterials(payload, index, draw, described.materialCount),
                    TopologyTextures(payload, index, draw, described.textureCount),
                    TopologyInputs(payload, index, draw, described.inputCount), null, "GPU Ribbon Renderer " + topology.nodeId);
            }
            LiberaGpuFieldSourcePayload fieldSource = null;
            if ((info.flags & NativeDescriptions.ProgramHasFieldSource) != 0)
                fieldSource = new LiberaGpuFieldSourcePayload
                {
                    tags = Enumerable.Range(0, (int)info.fieldSourceTagCount)
                        .Select(tag => payload.String(NativeDescriptions.StringFieldSourceTag, index, 0, (uint)tag)).ToArray(),
                    cell = info.fieldSourceCell
                };
            var particleFields = new LiberaGpuParticleFieldPayload[info.particleFieldCount];
            for (var field = 0u; field < particleFields.Length; ++field)
            {
                var value = payload.ParticleField(index, field);
                particleFields[field] = new LiberaGpuParticleFieldPayload
                {
                    field = (int)value.field, cell = value.cell, channel = (int)value.channel,
                    customOffset = (int)value.customOffset, customWidth = (int)value.customWidth,
                    boxMin = new[] { value.boxMin[0], value.boxMin[1], value.boxMin[2] },
                    dims = new[] { (int)value.dims[0], (int)value.dims[1], (int)value.dims[2] }
                };
            }
            // #140: the Point Sets this program publishes (particles or a publish-only topology), checked by Core.
            var pointSetPublishes = new LiberaGpuPointSetPublishPayload[info.pointSetPublishCount];
            for (var publish = 0u; publish < pointSetPublishes.Length; ++publish)
                pointSetPublishes[publish] = LiberaGpuPointSetPublishPayload.FromCore(payload.PointSetPublish(index, publish),
                    topologyDraws.Length);
            static byte[] OptionalId(uint flags, uint flag, byte* id) => (flags & flag) != 0 ? NativeDescriptions.Bytes(id) : null;
            return new LiberaFxPreparedGpuProgram
            {
                fieldSource = fieldSource,
                particleFields = particleFields,
                pointSetPublishes = pointSetPublishes,
                // #212: K children per event of an Event Points set, decided on the GPU (perEvent 0: none).
                eventSpawnSet = (info.flags & NativeDescriptions.ProgramHasEventSpawn) != 0 ? info.eventSpawnSet : 0u,
                eventSpawnPerEvent = (info.flags & NativeDescriptions.ProgramHasEventSpawn) != 0 ? info.eventSpawnPerEvent : 0u,
                sort = Sort(renderer.targetKind, renderer.slotBlend, renderer.sortGroup, renderer.globalOrder, renderer.order,
                    payload.String(NativeDescriptions.StringRendererTargetSlot, index, 0),
                    (renderer.flags & NativeDescriptions.RendererHasBounds) != 0, renderer.boundsMode, renderer.boundsPadding,
                    renderer.boundsCenter, renderer.boundsExtent).InView(renderView)
                    .WithLevels(scopeLevels, payload.LevelsEntry(index, 0, 0)), // #146/#185
                topologyDraws = topologyDraws,
                topologyMaterials = topologyMaterials,
                nodeId = nodeId, nodeIdBytes = NativeDescriptions.Bytes(info.nodeId),
                rendererId = payload.String(NativeDescriptions.StringRendererFlowId, index, 0),
                textures = programTextures,
                program = gpuProgram,
                packageMetadata = metadata,
                spawnRate = metadata.AuthoredSpawnRate ? metadata.spawnRate : configured.spawnRate,
                sizeScale = sizeScale,
                spriteMaterial = spriteMaterial,
                frameBlend = !isModel && !isMetaball && !isDecal && (renderer.flags & NativeDescriptions.RendererFrameBlend) != 0,
                spriteAnimation = spriteAnimation,
                metaballMaterial = metaballMaterial,
                decal = isDecal,
                decalMaterial = decalMaterial,
                metaballIsoLevel = (float)renderer.metaballIsoLevel,
                metaballVoxelSize = (float)renderer.metaballVoxelSize,
                metaballMaxGridResolution = (int)renderer.metaballMaxGridResolution,
                generatedResources = generated,
                model = model, // null for a Procedural Model without an Engine Material
                proceduralModel = proceduralModel,
                proceduralModelMaterial = proceduralModel != null ? proceduralMaterial : null,
                // The render configuration's bindings of this program, matched to it by Core.
                drawMatrixRowNodeBytes = (info.flags & NativeDescriptions.ProgramHasDrawMatrix) != 0
                    ? NativeDescriptions.Rows(info.drawMatrixRows, 4) : null,
                emitterMatrixRowNodeBytes = (info.flags & NativeDescriptions.ProgramHasEmitterMatrix) != 0
                    ? NativeDescriptions.Rows(info.emitterMatrixRows, 4) : null,
                discontinuityRowNodeBytes = (info.flags & NativeDescriptions.ProgramHasDiscontinuity) != 0
                    ? NativeDescriptions.Rows(info.discontinuityRows, LiberaGpuParticleRuntime.EffectValueRowCount) : null,
                burstCountNodeBytes = OptionalId(info.flags, NativeDescriptions.ProgramHasBurstTrigger, info.burstCountNode),
                burstValueNodeBytes = OptionalId(info.flags, NativeDescriptions.ProgramHasBurstTrigger, info.burstValueNode),
                spawnRateNodeBytes = OptionalId(info.flags, NativeDescriptions.ProgramDynamicSpawnRate, info.spawnRateSource),
                spawnRateComponent = (int)info.spawnRateComponent
            };
        }

        // Resource slots a fluid output of this scope (or an ancestor scope) feeds; Core matched kinds and producers.
        private static LiberaFxGeneratedGpuResource[] GeneratedResources(NativeGpuPayload payload, uint program, uint count)
        {
            var generated = new List<LiberaFxGeneratedGpuResource>();
            for (var slot = 0u; slot < count; ++slot)
            {
                var resource = payload.Resource(program, slot);
                if ((resource.flags & NativeDescriptions.ResourceGenerated) == 0) continue;
                unsafe
                {
                    generated.Add(new LiberaFxGeneratedGpuResource
                    {
                        resourceId = payload.String(NativeDescriptions.StringResourceId, program, slot),
                        producerNodeId = NativeDescriptions.Guid(resource.producer),
                        output = resource.output
                    });
                }
            }
            return generated.ToArray();
        }

        private static LiberaFxRenderMaterialPayload[] RendererMaterials(NativeGpuPayload payload, uint program, uint list, uint count)
        {
            var materials = new LiberaFxRenderMaterialPayload[count];
            for (var index = 0u; index < count; ++index)
                materials[index] = new LiberaFxRenderMaterialPayload
                {
                    slot = payload.RendererResource(program, 0, list, index).slot,
                    path = payload.RendererListString(program, 0, list, index, 0)
                };
            return materials;
        }

        private static LiberaFxRenderTexturePayload[] RendererTextures(NativeGpuPayload payload, uint program, uint list, uint count)
        {
            var textures = new LiberaFxRenderTexturePayload[count];
            for (var index = 0u; index < count; ++index)
                textures[index] = Texture(payload.RendererResource(program, 0, list, index),
                    payload.RendererListString(program, 0, list, index, 0), payload.RendererListString(program, 0, list, index, 1));
            return textures;
        }

        // #181: a GPU Ribbon Renderer's Engine Material lists.
        private static LiberaFxRenderMaterialPayload[] TopologyMaterials(NativeGpuPayload payload, uint program, uint draw, uint count)
        {
            var materials = new LiberaFxRenderMaterialPayload[count];
            for (var index = 0u; index < count; ++index)
                materials[index] = new LiberaFxRenderMaterialPayload
                {
                    slot = payload.TopologyResource(program, draw, NativeDescriptions.ListMaterials, index).slot,
                    path = payload.TopologyListString(program, draw, NativeDescriptions.ListMaterials, index, 0)
                };
            return materials;
        }

        private static LiberaFxRenderTexturePayload[] TopologyTextures(NativeGpuPayload payload, uint program, uint draw, uint count)
        {
            var textures = new LiberaFxRenderTexturePayload[count];
            const uint list = NativeDescriptions.ListTextures;
            for (var index = 0u; index < count; ++index)
                textures[index] = Texture(payload.TopologyResource(program, draw, list, index),
                    payload.TopologyListString(program, draw, list, index, 0), payload.TopologyListString(program, draw, list, index, 1));
            return textures;
        }

        private static LiberaFxRenderInputPayload[] TopologyInputs(NativeGpuPayload payload, uint program, uint draw, uint count)
        {
            var inputs = new LiberaFxRenderInputPayload[count];
            const uint list = NativeDescriptions.ListInputs;
            for (var index = 0u; index < count; ++index)
            {
                var input = payload.TopologyInput(program, draw, list, index);
                inputs[index] = Input(input, payload.TopologyListString(program, draw, list, index, 0),
                    input.hasParameter != 0 ? payload.TopologyListString(program, draw, list, index, 1) : null);
            }
            return inputs;
        }

        private static LiberaFxRenderInputPayload[] RendererInputs(NativeGpuPayload payload, uint program, uint list, uint count)
        {
            var inputs = new LiberaFxRenderInputPayload[count];
            for (var index = 0u; index < count; ++index)
            {
                var input = payload.RendererInput(program, 0, list, index);
                inputs[index] = Input(input, payload.RendererListString(program, 0, list, index, 0),
                    input.hasParameter != 0 ? payload.RendererListString(program, 0, list, index, 1) : null);
            }
            return inputs;
        }

        // A Ribbon renderer of the program's particles (GpuProgramDelivery.topologyDraws), built and drawn on the GPU.
        private static unsafe LiberaGpuTopologyDrawPayload TopologyDraw(NativeGpuPayload payload, uint program, uint index,
            string renderView, LiberaFxLodLevels levels)
        {
            var info = payload.Topology(program, index);
            var draw = new LiberaGpuTopologyDrawPayload
            {
                nodeId = NativeDescriptions.Guid(info.nodeId),
                material = payload.String(NativeDescriptions.StringTopologyMaterial, program, index),
                surfaceVertices = info.surfaceVertices,
                viewDependent = info.viewDependent,
                rule = info.rule, trailPoints = info.trailPoints, subdivisions = info.subdivisions, curve = info.curve, maxNeighbors = info.maxNeighbors,
                metric = info.metric, falloff = info.falloff, aggregate = info.aggregate, passes = info.passes, uvMode = info.uvMode,
                radius = info.radius, maxDistance = info.maxDistance, blendWeight = info.blendWeight, filterLength = info.filterLength,
                maxAge = info.maxAge, maxSegment = info.maxSegment, tailWidth = info.tailWidth, tailAlpha = info.tailAlpha,
                minDistance = info.minDistance, width = info.width, sizeScale = info.sizeScale, maxLength = info.maxLength,
                exposureCompensation = info.exposureCompensation,
                uvParams = new[] { info.uv[0], info.uv[1], info.uv[2], info.uv[3] },
                center = new[] { info.center[0], info.center[1], info.center[2] },
                up = new[] { info.up[0], info.up[1], info.up[2] },
                tint = new[] { info.tint[0], info.tint[1], info.tint[2], info.tint[3] },
                includeSelf = (info.flags & NativeDescriptions.TopologyIncludeSelf) != 0,
                cameraFacing = (info.flags & NativeDescriptions.TopologyCameraFacing) != 0,
                crossRibbon = (info.flags & NativeDescriptions.TopologyCrossRibbon) != 0,
                loop = (info.flags & NativeDescriptions.TopologyLoop) != 0,
                direct = (info.flags & NativeDescriptions.TopologyDirect) != 0,
                publishOnly = (info.flags & NativeDescriptions.TopologyPublishOnly) != 0,
                links = (info.flags & NativeDescriptions.TopologyLinks) == 0 ? 0u : (info.flags & NativeDescriptions.TopologyLinksBend) != 0 ? 2u : 1u,
                DrawRowBytes = (info.flags & NativeDescriptions.TopologyHasDrawMatrix) != 0 ? NativeDescriptions.Rows(info.drawMatrixRows, 4) : null,
                sort = Sort(info.targetKind, info.slotBlend, info.sortGroup, info.globalOrder, info.order,
                    payload.String(NativeDescriptions.StringTopologyTargetSlot, program, index),
                    (info.flags & NativeDescriptions.TopologyHasBounds) != 0, info.boundsMode, info.boundsPadding, info.boundsCenter,
                    info.boundsExtent).InView(renderView).WithLevels(levels, payload.LevelsEntry(program, 1, index)) // #146/#185
            };
            if ((info.flags & NativeDescriptions.TopologyHasCustom) != 0)
            {
                var custom = new LiberaGpuTopologyCustomPayload
                {
                    stride = info.customStride, linkTo = info.customLinkTo, width = info.customWidth, color = info.customColor,
                    wrap = (info.flags & NativeDescriptions.TopologyCustomWrap) != 0, Registers = info.customRegisters,
                    InputCount = (int)info.customInputCount,
                    Words = LiberaGpuProgram.Words(payload.Values<byte>(NativeDescriptions.ValuesTopologyCustomPacket, program, index))
                };
                var lanes = payload.Values<float>(NativeDescriptions.ValuesTopologyCustomInputs, program, index);
                for (var input = 0; input < custom.InputCount; ++input)
                    custom.Inputs[input] = new Vector4(lanes[input * 4], lanes[input * 4 + 1], lanes[input * 4 + 2], lanes[input * 4 + 3]);
                draw.custom = custom;
            }
            if ((info.flags & NativeDescriptions.TopologyHasRenderGraph) != 0)
            {
                draw.RenderWords = LiberaGpuProgram.Words(payload.Values<byte>(NativeDescriptions.ValuesTopologyRenderGraph, program, index));
                draw.RenderRegisters = info.renderRegisters;
                draw.RenderStride = info.renderStride;
            }
            return draw;
        }

        // A target, draw order and bounds as Core resolved them (fixed-size native arrays copied out).
        private static unsafe LiberaFxDrawSort Sort(uint targetKind, uint slotBlend, uint sortGroup, int globalOrder, uint order,
            string slot, bool hasBounds, uint boundsMode, double padding, double* center, double* extent) =>
            LiberaFxDrawSort.FromCore(targetKind, slotBlend, sortGroup, globalOrder, order, slot, hasBounds, boundsMode, padding,
                new[] { center[0], center[1], center[2] }, new[] { extent[0], extent[1], extent[2] });

        // The Flow Maps the simulation reads: the entry's own textures first, then what the import, the overrides or the
        // binding asset's Render Assets have for the name in the package.
        private LiberaGpuTextureBinding[] WithNamedTextures(LiberaGpuMetadata metadata, LiberaGpuTextureBinding[] own, string nodeId)
        {
            var textures = new List<LiberaGpuTextureBinding>(own ?? Array.Empty<LiberaGpuTextureBinding>());
            foreach (var resource in metadata.resources)
            {
                if (resource.kind != "FlowMap2D" || textures.Exists(texture => texture?.resourceId == resource.id)) continue;
                if (!renderAssets.TryGetValue(resource.path, out var asset) || !asset.texture)
                    throw new InvalidOperationException("The GPU particles of node " + nodeId + " read the texture '" + resource.path + "' (" +
                        resource.id + "), which Unity does not find. Add an entry with this name as the Asset Identity and your texture to the Resource " +
                        "Overrides in the import settings of the effect, or to the Render Assets of its Engine Bindings.");
                textures.Add(new LiberaGpuTextureBinding { resourceId = resource.id, texture = asset.texture });
            }
            return textures.ToArray();
        }

        private static void ValidateGpuTextures(LiberaGpuMetadata metadata,
            LiberaGpuTextureBinding[] bindings, string nodeId, ISet<string> generated = null, LiberaGpuProgram program = null)
        {
            var byId = new Dictionary<string, LiberaGpuTextureBinding>(StringComparer.Ordinal);
            foreach (var binding in bindings ?? Array.Empty<LiberaGpuTextureBinding>())
                if (binding == null || string.IsNullOrWhiteSpace(binding.resourceId) || !binding.texture ||
                    byId.ContainsKey(binding.resourceId))
                    throw new InvalidOperationException("Unity GPU texture bindings contain an unresolved or duplicate resource for " + nodeId + ".");
                else byId.Add(binding.resourceId, binding);
            generated = new HashSet<string>(generated ?? new HashSet<string>(), StringComparer.Ordinal);
            // Scene Depth slots (W7c) read the captured depth, never a binding.
            foreach (var resource in metadata.resources)
                if (resource.kind == "SceneDepth" && !byId.ContainsKey(resource.id)) generated.Add(resource.id);
            // An unsampled Texture2D: nothing reads it, so nothing binds it.
            foreach (var resource in program?.UnboundTextures() ?? Array.Empty<string>())
                if (!byId.ContainsKey(resource)) generated.Add(resource);
            if (generated.Any(byId.ContainsKey) || metadata.resources.Length != byId.Count + generated.Count)
                throw new InvalidOperationException("Unity GPU texture binding count does not match metadata for " + nodeId + ".");
            foreach (var resource in metadata.resources)
                if (!byId.ContainsKey(resource.id) && !generated.Contains(resource.id))
                    throw new InvalidOperationException("Unity GPU resource '" + resource.id + "' is unbound for " + nodeId + ".");
        }

        private static void ValidateUnityAssociation(int association, int index)
        {
            // Unity MaterialPropertyBlock addresses shader properties by name only;
            // Unreal Layer/Blend association/index semantics have no Unity equivalent.
            if (association != 2 || index != -1)
                throw new InvalidOperationException("Unity supports only global material parameters (association 2, index -1).");
        }
    }
}
