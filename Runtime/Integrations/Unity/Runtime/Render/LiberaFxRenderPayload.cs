using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{

    internal sealed partial class LiberaFxUnityBindingLookup
    {
        private const string NullMaterialParameterSentinel = "__LIBERAFX_NULL_MATERIAL_PARAMETER__";
        private readonly Dictionary<string, LiberaFxUnityRenderAssetBinding> renderAssets;
        private readonly Dictionary<string, LiberaFxUnityMaterialBinding> materials;
        private readonly Dictionary<string, Dictionary<string, string>> materialPropertyMappings;
        private readonly Dictionary<string, LiberaFxUnityGpuProgramBinding> gpuPrograms;
        public uint RootGpuSeed { get; }

        public LiberaFxUnityBindingLookup(LiberaFxUnityBindingAsset source, LiberaFxSpawnableAsset packageAsset = null)
        {
            renderAssets = new Dictionary<string, LiberaFxUnityRenderAssetBinding>(StringComparer.Ordinal);
            materials = new Dictionary<string, LiberaFxUnityMaterialBinding>(StringComparer.Ordinal);
            materialPropertyMappings = new Dictionary<string, Dictionary<string, string>>(StringComparer.Ordinal);
            gpuPrograms = new Dictionary<string, LiberaFxUnityGpuProgramBinding>(StringComparer.Ordinal);
            RootGpuSeed = source ? source.RootGpuSeed : 1;
            if (packageAsset != null)
            {
                AddRenderAssets(packageAsset.AutoResolvedAssets, allowOverride: true, skipEmptyAsset: true);
                AddRenderAssets(packageAsset.ResourceOverrides, allowOverride: true, skipEmptyAsset: true);
                AddMaterials(packageAsset.AutoResolvedMaterials, allowOverride: true, skipMissingMaterial: true);
                AddMaterials(packageAsset.MaterialOverrides, allowOverride: true, skipMissingMaterial: true);
            }
            if (!source) return;
            AddRenderAssets(source.RenderAssets, allowOverride: true, skipEmptyAsset: false, rejectDuplicatesInBatch: true);
            AddMaterials(source.Materials, allowOverride: true, skipMissingMaterial: false, rejectDuplicatesInBatch: true);
            foreach (var binding in source.GpuPrograms ?? Array.Empty<LiberaFxUnityGpuProgramBinding>())
            {
                if (binding == null || !TryCanonicalGuid(binding.nodeId, out var key) ||
                    gpuPrograms.ContainsKey(key))
                    throw new InvalidOperationException("Unity GPU bindings contain an invalid or duplicate node GUID.");
                gpuPrograms.Add(key, binding);
            }
        }

        private void AddRenderAssets(LiberaFxUnityRenderAssetBinding[] items, bool allowOverride,
            bool skipEmptyAsset, bool rejectDuplicatesInBatch = false)
        {
            var seen = rejectDuplicatesInBatch ? new HashSet<string>(StringComparer.Ordinal) : null;
            foreach (var binding in items ?? Array.Empty<LiberaFxUnityRenderAssetBinding>())
            {
                if (binding == null || string.IsNullOrWhiteSpace(binding.assetIdentity))
                {
                    if (skipEmptyAsset) continue;
                    throw new InvalidOperationException("Unity render asset bindings contain an empty or duplicate identity.");
                }
                if (skipEmptyAsset && !binding.mesh && !binding.texture) continue;
                if (seen != null && !seen.Add(binding.assetIdentity))
                    throw new InvalidOperationException("Unity render asset bindings contain an empty or duplicate identity.");
                if (!allowOverride && renderAssets.ContainsKey(binding.assetIdentity))
                    throw new InvalidOperationException("Unity render asset bindings contain an empty or duplicate identity.");
                renderAssets[binding.assetIdentity] = binding;
            }
        }

        private void AddMaterials(LiberaFxUnityMaterialBinding[] items, bool allowOverride,
            bool skipMissingMaterial, bool rejectDuplicatesInBatch = false)
        {
            var seen = rejectDuplicatesInBatch ? new HashSet<string>(StringComparer.Ordinal) : null;
            foreach (var binding in items ?? Array.Empty<LiberaFxUnityMaterialBinding>())
            {
                if (binding == null || string.IsNullOrWhiteSpace(binding.assetIdentity) || !binding.material)
                {
                    if (skipMissingMaterial) continue;
                    throw new InvalidOperationException("Unity material bindings contain an empty/duplicate identity or missing Material.");
                }
                if (seen != null && !seen.Add(binding.assetIdentity))
                    throw new InvalidOperationException("Unity material bindings contain an empty/duplicate identity or missing Material.");
                if (!allowOverride && materials.ContainsKey(binding.assetIdentity))
                    throw new InvalidOperationException("Unity material bindings contain an empty/duplicate identity or missing Material.");
                var authoredToUnity = new Dictionary<string, string>(StringComparer.Ordinal);
                var unityTargets = new HashSet<string>(StringComparer.Ordinal);
                var parameterMappings = binding.parameterMappings ?? Array.Empty<LiberaFxUnityMaterialPropertyBinding>();
                if (parameterMappings.Length > 256)
                    throw new InvalidOperationException("Unity material parameter mapping count exceeds 256.");
                foreach (var mapping in parameterMappings)
                {
                    if (mapping == null || string.IsNullOrWhiteSpace(mapping.authoredName) ||
                        mapping.authoredName.Length > 256 || string.IsNullOrWhiteSpace(mapping.unityPropertyName) ||
                        mapping.unityPropertyName.Length > 256)
                        throw new InvalidOperationException("Unity material property mappings contain an empty or oversized name.");
                    if (!authoredToUnity.TryAdd(mapping.authoredName, mapping.unityPropertyName))
                        throw new InvalidOperationException("Unity material property mappings contain duplicate authored name '" +
                            mapping.authoredName + "'.");
                    if (!unityTargets.Add(mapping.unityPropertyName))
                        throw new InvalidOperationException("Unity material property mappings contain duplicate Unity target '" +
                            mapping.unityPropertyName + "'.");
                    if (!binding.material.HasProperty(mapping.unityPropertyName))
                        throw new InvalidOperationException("Mapped Unity shader property '" + mapping.unityPropertyName +
                            "' does not exist on Material binding '" + binding.assetIdentity + "'.");
                }
                materials[binding.assetIdentity] = binding;
                materialPropertyMappings[binding.assetIdentity] = authoredToUnity;
            }
        }

        public LiberaFxPreparedScope Prepare(string templateId, byte[] renderBytes,
            byte[] gpuContainerBytes, byte[] gpuProgramBytes, bool isRoot = false)
        {
            var renderConfiguration = ParseRender(renderBytes);
            // Draw order (#130): each Sort Group's Global Order, read by every renderer entry's target.group.
            var sortGroups = LiberaFxDrawSort.ReadGroups(renderConfiguration.sortGroups);
            // #128: the Render View the scope's renderers draw into; every renderer's sort carries it.
            var renderView = LiberaFxDrawSort.ReadRenderView(renderConfiguration.renderView);
            // Every renderer under a Render Texture target draws into its slot (ValidateRenderTarget, #132).
            foreach (var particle in renderConfiguration.cpuParticles ?? Array.Empty<LiberaFxCpuParticlePayload>())
                ValidateRenderTarget(particle?.target);
            foreach (var node in renderConfiguration.nodes ?? Array.Empty<LiberaFxRenderNodePayload>())
                if (node?.kind == "ribbon") ValidateRenderTarget(node.target);
            var renderNodes = renderConfiguration.nodes;
            var cpuParticles = ResolveCpuParticles(renderConfiguration.cpuParticles, renderNodes);
            for (var index = 0; index < cpuParticles.Length; ++index)
            {
                var entry = renderConfiguration.cpuParticles[index];
                cpuParticles[index].sort = LiberaFxDrawSort.Read(entry.target, entry.bounds, sortGroups, "CPU renderer " + cpuParticles[index].nodeId)
                    .InView(renderView);
            }
            var authoredGpuIds = ParseGpuContainerIds(gpuContainerBytes);
            var gpuPrograms = ParseGpuPrograms(gpuProgramBytes, authoredGpuIds,
                renderConfiguration.gpuDrawTransforms, out var fluidPrograms, out var generatedDrawBindings, out var parentScopes,
                out var volumePrograms);
            if ((renderConfiguration.gpuSpawnRates ?? Array.Empty<LiberaFxGpuSpawnRatePayload>())
                .Any(rate => !gpuPrograms.Any(program => program.nodeId == rate.nodeId)))
                throw new InvalidOperationException("GPU spawn rate binding does not match an executable particle.");
            if ((renderConfiguration.gpuDiscontinuity ?? Array.Empty<LiberaFxGpuDrawTransformPayload>())
                .Any(binding => !gpuPrograms.Any(program => program.nodeId == binding.nodeId)))
                throw new InvalidOperationException("GPU Owner Discontinuity binding does not match an executable particle.");
            var renderIds = renderNodes.ToDictionary(node => CanonicalGuid(node.nodeId), StringComparer.Ordinal);
            // Generated textures bound to a CPU/Direct model card's Engine Material reach it through its own
            // cpuParticles entry (generatedTextures); the rest target render nodes.
            var cpuModelIds = new HashSet<string>(cpuParticles.Where(particle => particle.model != null).Select(particle => particle.nodeId), StringComparer.Ordinal);
            foreach (var binding in generatedDrawBindings)
                if (!renderIds.ContainsKey(binding.nodeId) && !cpuModelIds.Contains(binding.nodeId))
                    throw new InvalidOperationException("Generated texture target is outside this render scope.");
            foreach (var node in renderNodes)
                node.generatedTextures = generatedDrawBindings.Where(binding => binding.nodeId == CanonicalGuid(node.nodeId)).ToArray();
            var transforms = (renderConfiguration.gpuDrawTransforms ?? Array.Empty<LiberaFxGpuDrawTransformPayload>())
                .ToDictionary(transform => transform.nodeId, StringComparer.Ordinal);
            return new LiberaFxPreparedScope
            {
                templateId = templateId,
                renderView = renderView,
                parentScopes = parentScopes,
                proceduralResources = renderConfiguration.proceduralResources,
                renderNodes = renderNodes.Select(node =>
                {
                    var prepared = ResolveRenderNode(node);
                    if (node.kind == "ribbon" && prepared.ribbon != null)
                        prepared.ribbon.sort = LiberaFxDrawSort.Read(node.target, node.bounds, sortGroups, "Ribbon Draw " + node.nodeId)
                            .InView(renderView);
                    return prepared;
                }).ToArray(),
                cpuParticles = cpuParticles,
                gpuPrograms = gpuPrograms.Select(program =>
                {
                    var prepared = ResolveGpuProgram(program, transforms, sortGroups, renderView);
                    prepared.emitterMatrixRowNodeBytes = renderConfiguration.gpuEmitterTransforms?
                        .SingleOrDefault(transform => transform.nodeId == prepared.nodeId)?.rowNodeBytes;
                    prepared.discontinuityRowNodeBytes = renderConfiguration.gpuDiscontinuity?
                        .SingleOrDefault(binding => binding.nodeId == prepared.nodeId)?.rowNodeBytes;
                    var burstTrigger = renderConfiguration.gpuBurstTriggers?
                        .SingleOrDefault(trigger => trigger.nodeId == prepared.nodeId);
                    prepared.burstCountNodeBytes = burstTrigger?.countNodeBytes;
                    prepared.burstValueNodeBytes = burstTrigger?.valueNodeBytes;
                    var rate = renderConfiguration.gpuSpawnRates?
                        .SingleOrDefault(item => item.nodeId == prepared.nodeId);
                    prepared.spawnRateNodeBytes = rate?.sourceNodeBytes;
                    prepared.spawnRateComponent = rate?.sourceComponent ?? 0;
                    if (prepared.packageMetadata.dynamicSpawnRate != (rate != null))
                        throw new InvalidOperationException("GPU spawn rate metadata and scope binding do not match.");
                    if (prepared.packageMetadata.emitterMatrix != (prepared.emitterMatrixRowNodeBytes != null))
                        throw new InvalidOperationException("Emitter Matrix shader and scope binding do not match.");
                    return prepared;
                }).ToArray(),
                fluidPrograms = fluidPrograms.Select(program =>
                {
                    transforms.TryGetValue(program.nodeId, out var transform);
                    return new LiberaFxPreparedFluidProgram
                    {
                        nodeId = program.nodeId, settings = program.settings,
                        sizeScale = program.renderer.sizeScale, automaticPlane = program.automaticPlane,
                        drawMatrixRowNodeBytes = transform?.rowNodeBytes, fluidField = program.fluidField
                    };
                }).ToArray(),
                fluid3DPrograms = volumePrograms.Select(program =>
                {
                    transforms.TryGetValue(program.nodeId, out var transform);
                    return new LiberaFxPreparedFluid3DProgram
                    {
                        nodeId = program.nodeId, settings = program.settings, fieldSource = program.fieldSource, fluidField = program.fluidField,
                        drawMatrixRowNodeBytes = transform?.rowNodeBytes
                    };
                }).ToArray()
            };
        }

        private LiberaFxPreparedCpuParticleRenderer[] ResolveCpuParticles(
            LiberaFxCpuParticlePayload[] payloads, LiberaFxRenderNodePayload[] renderNodes)
        {
            payloads = payloads ?? Array.Empty<LiberaFxCpuParticlePayload>();
            if (payloads.Length > 128)
                throw new InvalidOperationException("CPU particle renderer count exceeds 128.");
            var ids = new HashSet<string>(StringComparer.Ordinal);
            foreach (var node in renderNodes)
                ids.Add(node.nodeId);
            var result = new LiberaFxPreparedCpuParticleRenderer[payloads.Length];
            for (var index = 0; index < payloads.Length; ++index)
            {
                var item = payloads[index];
                if (item?.kind == "metaball")
                {
                    result[index] = ResolveCpuMetaball(item, ids);
                    continue;
                }
                if (item?.kind == "model")
                {
                    result[index] = ResolveCpuModel(item, ids);
                    continue;
                }
                if (item == null || !TryCanonicalGuid(item.nodeId, out var nodeId) ||
                    ids.Contains(nodeId) || item.blendMode != "Alpha" && item.blendMode != "Additive" ||
                    double.IsNaN(item.drawScale) || double.IsInfinity(item.drawScale) ||
                    item.drawScale <= 0 || !IsFiniteFloat(item.drawScale) ||
                    string.IsNullOrEmpty(item.renderGraph) || item.renderGraph.Length > 4 * 1024 * 1024)
                    throw new InvalidOperationException("CPU particle renderer metadata is invalid or unsupported.");
                byte[] renderGraph;
                try { renderGraph = Convert.FromBase64String(item.renderGraph); }
                catch (FormatException error) { throw new InvalidOperationException("CPU particle Render Graph is not Base64.", error); }
                // Every Sprite renderer draws through its Render Graph; validate the binary and its outputs now.
                using (var graph = new LiberaFxRenderGraph(renderGraph))
                {
                    graph.Require("position", 3); graph.Require("right", 3); graph.Require("up", 3);
                    graph.Require("size", 2); graph.Require("color", 4);
                }
                var spriteMaterial = ResolveSpriteMaterial(item.material, item.blendMode == "Additive", item.proceduralMaterial,
                    item.materials, item.textures, item.inputs, "CPU Sprite " + nodeId);
                var atlas = spriteMaterial.FirstTexture;
                if (item.spriteAnimation != null && atlas && !item.spriteAnimation.TextureMatches(atlas.width, atlas.height))
                    throw new InvalidOperationException("CPU particle sprite source image dimensions do not match its authored cells.");
                result[index] = new LiberaFxPreparedCpuParticleRenderer
                {
                    materialCustomSlots = item.materialCustomSlots == null || item.materialCustomSlots.Length == 0 ? null
                        : item.materialCustomSlots.Length >= 16 && item.materialCustomSlots.Length <= 1000000 && item.materialCustomSlots.All(slot => slot >= 0 && slot < 1000000)
                            ? item.materialCustomSlots.Select(slot => (uint)slot).ToArray()
                            : throw new InvalidOperationException("Invalid CPU material custom slot mapping."),
                    spriteAnimation = item.spriteAnimation,
                    nodeId = nodeId,
                    nodeIdBytes = new NativeSignal(nodeId).Id,
                    drawScale = (float)item.drawScale,
                    renderGraph = renderGraph,
                    spriteMaterial = spriteMaterial,
                    frameBlend = item.frameBlend,
                    // JsonUtility can materialize an omitted optional array as
                    // an empty array. Both represent the default owner frame.
                    drawRows = DrawRows(item.drawMatrixRowNodeIds)
                };
            }
            return result;
        }

        // A CPU Metaball Renderer: its Render Graph outputs position, radius, weight and color.
        private LiberaFxPreparedCpuParticleRenderer ResolveCpuMetaball(LiberaFxCpuParticlePayload item, HashSet<string> ids)
        {
            if (!TryCanonicalGuid(item.nodeId, out var nodeId) || ids.Contains(nodeId) ||
                string.IsNullOrEmpty(item.renderGraph) || item.renderGraph.Length > 4 * 1024 * 1024)
                throw new InvalidOperationException("CPU metaball renderer metadata is invalid.");
            byte[] renderGraph;
            try { renderGraph = Convert.FromBase64String(item.renderGraph); }
            catch (FormatException error) { throw new InvalidOperationException("CPU metaball Render Graph is not Base64.", error); }
            using (var graph = new LiberaFxRenderGraph(renderGraph))
            {
                graph.Require("position", 3); graph.Require("radius", 1); graph.Require("weight", 1); graph.Require("color", 4);
            }
            return new LiberaFxPreparedCpuParticleRenderer
            {
                nodeId = nodeId,
                nodeIdBytes = new NativeSignal(nodeId).Id,
                drawScale = 1f,
                renderGraph = renderGraph,
                drawRows = DrawRows(item.drawMatrixRowNodeIds),
                metaball = true,
                metaballIsoLevel = item.isoLevel > 0 ? Mathf.Clamp((float)item.isoLevel, 0.01f, 100f) : 0.5f,
                metaballVoxelSize = item.voxelSize > 0 ? Mathf.Clamp((float)item.voxelSize, 0.005f, 100f) : 0.1f,
                metaballMaxGridResolution = item.maxGridResolution >= 8 ? Mathf.Clamp(item.maxGridResolution, 8, 96) : 48,
                metaballMaterial = ResolveMetaballMaterial(nodeId, item.proceduralMaterial, item.materials, item.textures,
                    item.inputs, item.generatedTextures, "CPU Metaball Renderer " + nodeId)
            };
        }

        // A CPU Model Renderer: its Render Graph places each particle's model, its model draw supplies mesh and materials.
        private LiberaFxPreparedCpuParticleRenderer ResolveCpuModel(LiberaFxCpuParticlePayload item, HashSet<string> ids)
        {
            if (!TryCanonicalGuid(item.nodeId, out var nodeId) || ids.Contains(nodeId) ||
                string.IsNullOrEmpty(item.renderGraph) || item.renderGraph.Length > 4 * 1024 * 1024)
                throw new InvalidOperationException("CPU model renderer metadata is invalid.");
            byte[] renderGraph;
            try { renderGraph = Convert.FromBase64String(item.renderGraph); }
            catch (FormatException error) { throw new InvalidOperationException("CPU model Render Graph is not Base64.", error); }
            using (var graph = new LiberaFxRenderGraph(renderGraph))
            {
                graph.Require("position", 3); graph.Require("xAxis", 3); graph.Require("yAxis", 3);
                graph.Require("zAxis", 3); graph.Require("scale", 3); graph.Require("color", 4);
            }
            // A Procedural Model replaces the model asset (its mesh comes from the scope's procedural resources).
            string proceduralModel = null;
            if (!string.IsNullOrEmpty(item.proceduralModel))
            {
                if (!TryCanonicalGuid(item.proceduralModel, out proceduralModel))
                    throw new InvalidOperationException("CPU model renderer has an invalid Procedural Model.");
                if (item.model != null && string.IsNullOrWhiteSpace(item.model.assetPath)) item.model.assetPath = "builtin:procedural-model";
            }
            if (item.model == null) throw new InvalidOperationException("CPU model renderer is missing its model.");
            // The card's Material pin (an Engine Material's slots, textures and inputs) replaces the model's.
            if (item.materials != null && item.materials.Length > 0)
            {
                item.model.materials = item.materials;
                item.model.textures = item.textures ?? Array.Empty<LiberaFxRenderTexturePayload>();
                item.model.inputs = (item.model.inputs ?? Array.Empty<LiberaFxRenderInputPayload>())
                    .Concat(item.inputs ?? Array.Empty<LiberaFxRenderInputPayload>()).ToArray();
                // The card's inputs were not validated with the model draw: resolve their graph sources here.
                foreach (var input in item.inputs ?? Array.Empty<LiberaFxRenderInputPayload>())
                {
                    if (input == null || string.IsNullOrEmpty(input.sourceNodeId)) continue;
                    if (!TryCanonicalGuid(input.sourceNodeId, out var source) || input.sourceComponent < 0 || input.sourceComponent > 3)
                        throw new InvalidOperationException("CPU model Material pin input has an invalid source.");
                    input.sourceNodeBytes = new NativeSignal(source).Id;
                }
            }
            // JsonUtility materializes an omitted material parameter as an empty one.
            foreach (var input in item.model.inputs ?? Array.Empty<LiberaFxRenderInputPayload>())
                if (input?.materialParameter != null && string.IsNullOrEmpty(input.materialParameter.name)) input.materialParameter = null;
            var generated = item.generatedTextures ?? Array.Empty<LiberaFxGeneratedRenderTexturePayload>();
            foreach (var binding in generated)
                if (binding == null || !TryCanonicalGuid(binding.nodeId, out var target) || target != nodeId ||
                    !TryCanonicalGuid(binding.producerNodeId, out _) || string.IsNullOrEmpty(binding.name) || binding.mainTexture)
                    throw new InvalidOperationException("CPU model renderer generated texture binding is invalid.");
            item.model.generatedTextures = generated;
            var model = ResolveRenderNode(item.model, false, proceduralModel != null);
            if (model.mesh == null && proceduralModel == null)
                throw new InvalidOperationException("CPU model renderer requires a bound Unity Mesh.");
            return new LiberaFxPreparedCpuParticleRenderer
            {
                nodeId = nodeId,
                nodeIdBytes = new NativeSignal(nodeId).Id,
                drawScale = 1,
                renderGraph = renderGraph,
                model = model,
                proceduralModel = proceduralModel,
                proceduralMaterial = TryCanonicalGuid(item.proceduralMaterial, out var procedural) ? procedural : null,
                generatedTextures = model.generatedTextures,
                drawRows = DrawRows(item.drawMatrixRowNodeIds)
            };
        }

        private static byte[][] DrawRows(string[] ids) =>
            ids == null || ids.Length == 0 ? null : ids.Length == 4
                ? ids.Select(id => TryCanonicalGuid(id, out var canonical)
                    ? new NativeSignal(canonical).Id : throw new InvalidOperationException("Invalid CPU Draw Matrix row.")).ToArray()
                : throw new InvalidOperationException("CPU Draw Matrix requires four rows.");
    }
}
