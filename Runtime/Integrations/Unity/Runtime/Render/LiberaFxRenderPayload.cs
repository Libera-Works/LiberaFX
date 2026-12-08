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
            var renderNodes = renderConfiguration.nodes;
            var cpuParticles = ResolveCpuParticles(renderConfiguration.cpuParticles, renderNodes);
            var authoredGpuIds = ParseGpuContainerIds(gpuContainerBytes);
            var gpuPrograms = ParseGpuPrograms(gpuProgramBytes, authoredGpuIds,
                renderConfiguration.gpuDrawTransforms, out var fluidPrograms, out var generatedDrawBindings, out var parentScopes,
                out var volumePrograms);
            if ((renderConfiguration.gpuSpawnRates ?? Array.Empty<LiberaFxGpuSpawnRatePayload>())
                .Any(rate => !gpuPrograms.Any(program => program.nodeId == rate.nodeId)))
                throw new InvalidOperationException("GPU spawn rate binding does not match an executable particle.");
            var renderIds = renderNodes.ToDictionary(node => CanonicalGuid(node.nodeId), StringComparer.Ordinal);
            foreach (var binding in generatedDrawBindings)
                if (!renderIds.ContainsKey(binding.nodeId)) throw new InvalidOperationException("Generated texture target is outside this render scope.");
            foreach (var node in renderNodes)
                node.generatedTextures = generatedDrawBindings.Where(binding => binding.nodeId == CanonicalGuid(node.nodeId)).ToArray();
            var transforms = (renderConfiguration.gpuDrawTransforms ?? Array.Empty<LiberaFxGpuDrawTransformPayload>())
                .ToDictionary(transform => transform.nodeId, StringComparer.Ordinal);
            return new LiberaFxPreparedScope
            {
                templateId = templateId,
                parentScopes = parentScopes,
                proceduralResources = renderConfiguration.proceduralResources,
                renderNodes = renderNodes.Select(ResolveRenderNode).ToArray(),
                cpuParticles = cpuParticles,
                gpuPrograms = gpuPrograms.Select(program =>
                {
                    var prepared = ResolveGpuProgram(program, transforms);
                    prepared.emitterMatrixRowNodeBytes = renderConfiguration.gpuEmitterTransforms?
                        .SingleOrDefault(transform => transform.nodeId == prepared.nodeId)?.rowNodeBytes;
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
                        drawMatrixRowNodeBytes = transform?.rowNodeBytes
                    };
                }).ToArray(),
                fluid3DPrograms = volumePrograms.Select(program =>
                {
                    transforms.TryGetValue(program.nodeId, out var transform);
                    return new LiberaFxPreparedFluid3DProgram
                    {
                        nodeId = program.nodeId, settings = program.settings, fieldSource = program.fieldSource,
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
                if (item?.kind == "model")
                {
                    result[index] = ResolveCpuModel(item, ids);
                    continue;
                }
                if (item == null || !TryCanonicalGuid(item.nodeId, out var nodeId) ||
                    ids.Contains(nodeId) || string.IsNullOrWhiteSpace(item.assetPath) ||
                    item.assetPath.Length > 512 || item.blendMode != "Alpha" && item.blendMode != "Additive" ||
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
                Texture texture;
                if (item.assetPath is "builtin:white" or "builtin:procedural-material" or "builtin:procedural-texture")
                    texture = Texture2D.whiteTexture;
                else if (item.assetPath == "builtin:radial-glow")
                    texture = LiberaFxBuiltinParticleTextures.RadialGlow;
                else if (!renderAssets.TryGetValue(item.assetPath, out var asset) || !asset.texture)
                    throw new InvalidOperationException(
                        "No Unity Texture binding exists for CPU particle asset '" + item.assetPath + "'.");
                else texture = asset.texture;

                Material customMaterial = null;
                var texturePropertyIds = Array.Empty<int>();
                var textureValues = Array.Empty<Texture>();
                var materialParameterPropertyIds = Array.Empty<int>();
                var materialParameterDefaults = Array.Empty<float[]>();
                if (item.materials != null && item.materials.Length > 0)
                {
                    if (item.materials.Length > 1 || item.materials[0] == null || item.materials[0].slot != 0)
                        throw new InvalidOperationException("Unity CPU particle rendering supports only material slot zero.");
                    if (!materials.TryGetValue(item.materials[0].path, out var matBinding) || !matBinding.material)
                        throw new InvalidOperationException("No Unity Material binding exists for CPU particle material '" + item.materials[0].path + "'.");
                    customMaterial = matBinding.material;
                    var texList = new List<int>();
                    var texValList = new List<Texture>();
                    foreach (var texParam in item.textures ?? Array.Empty<LiberaFxRenderTexturePayload>())
                    {
                        if (texParam == null) continue;
                        ValidateUnityAssociation(texParam.association, texParam.index);
                        var propName = ResolveMappedProperty(matBinding, texParam.name, texParam.slot, "texture");
                        ValidateMappedPropertyType(customMaterial, propName, texParam.name, "texture");
                        if (!renderAssets.TryGetValue(texParam.path, out var texAsset) || !texAsset.texture)
                            throw new InvalidOperationException("No Unity Texture binding exists for CPU particle material texture '" + texParam.path + "'.");
                        texList.Add(Shader.PropertyToID(propName));
                        texValList.Add(texAsset.texture);
                    }
                    texturePropertyIds = texList.ToArray();
                    textureValues = texValList.ToArray();
                    var paramIds = new List<int>();
                    var paramDefaults = new List<float[]>();
                    foreach (var input in item.inputs ?? Array.Empty<LiberaFxRenderInputPayload>())
                    {
                        if (input?.materialParameter == null) continue;
                        var kind = input.defaults != null && input.defaults.Length == 1 ? "scalar" : "vector";
                        ValidateUnityAssociation(input.materialParameter.association, input.materialParameter.index);
                        var propName = ResolveMappedProperty(matBinding, input.materialParameter.name, input.materialParameter.slot, kind);
                        ValidateMappedPropertyType(customMaterial, propName, input.materialParameter.name, kind);
                        paramIds.Add(Shader.PropertyToID(propName));
                        paramDefaults.Add((input.defaults ?? new[] { 0d }).Select(value =>
                        {
                            if (!IsFiniteFloat(value)) throw new InvalidOperationException("CPU particle material default exceeds finite float range.");
                            return (float)value;
                        }).ToArray());
                    }
                    materialParameterPropertyIds = paramIds.ToArray();
                    materialParameterDefaults = paramDefaults.ToArray();
                }

                if (item.spriteAnimation!=null && !item.spriteAnimation.TextureMatches(texture.width,texture.height))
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
                    texture = texture,
                    additive = item.blendMode == "Additive",
                    drawScale = (float)item.drawScale,
                    renderGraph = renderGraph,
                    proceduralTexture = item.proceduralTexture,
                    proceduralMaterial = item.proceduralMaterial,
                    customMaterial = customMaterial,
                    texturePropertyIds = texturePropertyIds,
                    textureValues = textureValues,
                    materialParameterPropertyIds = materialParameterPropertyIds,
                    materialParameterDefaults = materialParameterDefaults
                    // JsonUtility can materialize an omitted optional array as
                    // an empty array. Both represent the default owner frame.
                    , drawRows = item.drawMatrixRowNodeIds == null || item.drawMatrixRowNodeIds.Length == 0 ? null : item.drawMatrixRowNodeIds.Length == 4
                        ? item.drawMatrixRowNodeIds.Select(id => TryCanonicalGuid(id, out var canonical)
                            ? new NativeSignal(canonical).Id : throw new InvalidOperationException("Invalid CPU Draw Matrix row.")).ToArray()
                        : throw new InvalidOperationException("CPU Draw Matrix requires four rows.")
                };
            }
            return result;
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
            var model = ResolveRenderNode(item.model, false);
            if (model.isSprite || model.mesh == null)
                throw new InvalidOperationException("CPU model renderer requires a bound Unity Mesh.");
            return new LiberaFxPreparedCpuParticleRenderer
            {
                nodeId = nodeId,
                nodeIdBytes = new NativeSignal(nodeId).Id,
                drawScale = 1,
                renderGraph = renderGraph,
                model = model,
                drawRows = item.drawMatrixRowNodeIds == null || item.drawMatrixRowNodeIds.Length == 0 ? null : item.drawMatrixRowNodeIds.Length == 4
                    ? item.drawMatrixRowNodeIds.Select(id => TryCanonicalGuid(id, out var canonical)
                        ? new NativeSignal(canonical).Id : throw new InvalidOperationException("Invalid CPU Draw Matrix row.")).ToArray()
                    : throw new InvalidOperationException("CPU Draw Matrix requires four rows.")
            };
        }
    }
}
