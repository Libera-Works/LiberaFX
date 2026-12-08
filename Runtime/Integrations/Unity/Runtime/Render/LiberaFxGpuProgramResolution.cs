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
    // GPU programs of a package: manifest parsing, Unity association and texture binding.
    internal sealed partial class LiberaFxUnityBindingLookup
    {
        private LiberaFxPreparedGpuProgram ResolveGpuProgram(LiberaFxGpuManifestProgram program,
            Dictionary<string, LiberaFxGpuDrawTransformPayload> drawTransforms)
        {
            var nodeId = CanonicalGuid(program.nodeId);
            if (!gpuPrograms.TryGetValue(nodeId, out var binding))
                throw new InvalidOperationException("No Unity GPU binding exists for node " + nodeId + ".");
            var delivery = program.delivery;
            if (delivery == null || delivery.metadata == null)
                throw new InvalidOperationException("GPU executable payload is missing its delivery for " + nodeId + ".");
            var renderBindings = delivery.rendererBindings ?? Array.Empty<LiberaFxGpuRendererBinding>();
            if (renderBindings.Length != 1 || renderBindings[0] == null)
                throw new NotSupportedException("The Unity GPU backend requires exactly one sprite renderer per GPU node.");
            // A GPU Model Renderer draws its model with the model's own materials: no billboard Material.
            var isModel = renderBindings[0].renderer == "builtin:model";
            if (!isModel && !binding.billboardMaterial)
                throw new InvalidOperationException("Unity GPU binding " + nodeId + " requires a billboard Material.");
            LiberaGpuProgram gpuProgram;
            try
            {
                gpuProgram = LiberaGpuProgram.Create(delivery.canonicalJson, delivery.metadata, delivery.registerKernels,
                    delivery.rendererBindingsVersion, renderBindings[0].flowId, renderBindings[0].renderGraph, isModel);
            }
            catch (ArgumentException error)
            {
                throw new InvalidOperationException("GPU program " + nodeId + " is invalid: " + error.Message, error);
            }
            var packageMetadata = gpuProgram.Metadata;

            var configured = gpuPrograms[nodeId];
            if (float.IsNaN(configured.spawnRate) || float.IsInfinity(configured.spawnRate) || configured.spawnRate < 0 ||
                float.IsNaN(configured.sizeScale) || float.IsInfinity(configured.sizeScale) ||
                configured.sizeScale <= 0 || configured.sizeScale > 10000)
                throw new InvalidOperationException("Unity GPU spawn rate or size scale is invalid for " + nodeId + ".");
            drawTransforms.TryGetValue(nodeId, out var drawTransform);
            var generated = program.generatedResources ?? Array.Empty<LiberaFxGeneratedGpuResource>();
            var generatedIds = new HashSet<string>(generated.Select(reference => reference.resourceId), StringComparer.Ordinal);
            ValidateGpuTextures(packageMetadata, configured.textures, nodeId, generatedIds, gpuProgram);
            foreach (var reference in generated)
                if (!packageMetadata.resources.Any(resource => resource.id == reference.resourceId &&
                    ((reference.outputId == "DyeOutput" || reference.outputId == "ColorOutput" || reference.outputId == "FieldOutput") && resource.kind == "Texture2D" ||
                     reference.outputId == "FieldOutput" && resource.kind == "Field2D" && !resource.fieldVolume ||
                     reference.outputId == "VolumeOutput" && resource.kind == "Field2D" && resource.fieldVolume)))
                    throw new InvalidOperationException("Generated output does not match the declared texture/sampling encoding: " + reference.resourceId);
            var sizeScale = 1f;
            Material customGpuMaterial = null;
            string gpuProceduralTexture = null;
            string gpuProceduralMaterial = null;
            LiberaFxPreparedRenderNode model = null;
            if (isModel)
            {
                // Validated like a model draw of a render configuration (JsonUtility materializes nulls).
                var node = renderBindings[0].model;
                if (node == null || node.kind != "model" || !TryCanonicalGuid(node.nodeId, out var modelId) ||
                    string.IsNullOrWhiteSpace(node.assetPath) || node.assetPath.Length > 512)
                    throw new InvalidOperationException("Unity GPU model renderer " + nodeId + " has an invalid model draw.");
                node.nodeId = modelId;
                node.spriteAnimation = null;
                foreach (var input in node.inputs ?? Array.Empty<LiberaFxRenderInputPayload>())
                    if (input?.materialParameter != null && string.IsNullOrEmpty(input.materialParameter.name) &&
                        string.IsNullOrEmpty(input.materialParameter.kind))
                        input.materialParameter = null;
                ValidateInputs(node);
                model = ResolveRenderNode(node, false);
                if (model.isSprite || model.mesh == null)
                    throw new InvalidOperationException("Unity GPU model renderer " + nodeId + " requires a bound Unity Mesh.");
            }
            foreach (var renderer in isModel ? Array.Empty<LiberaFxGpuRendererBinding>() : renderBindings)
            {
                if (renderer!=null)
                {
                    if (!renderer.__liberafxHasSpriteAnimation) renderer.spriteAnimation=null;
                    renderer.spriteAnimation?.Validate();
                    gpuProceduralTexture = renderer.proceduralTexture;
                    gpuProceduralMaterial = renderer.proceduralMaterial;
                    if (renderer.materials != null && renderer.materials.Length > 0)
                    {
                        if (renderer.materials.Length > 1 || renderer.materials[0] == null || renderer.materials[0].slot != 0)
                            throw new InvalidOperationException("Unity GPU particle rendering supports only material slot zero.");
                        if (!materials.TryGetValue(renderer.materials[0].path, out var gpuMatBinding) || !gpuMatBinding.material)
                            throw new InvalidOperationException("No Unity Material binding exists for GPU particle material '" + renderer.materials[0].path + "'.");
                        customGpuMaterial = gpuMatBinding.material;
                    }
                }
                if (renderer == null || renderer.renderer != "builtin:sprite" ||
                    (customGpuMaterial == null &&
                     (renderer.material != configured.rendererMaterialIdentity ||
                      (renderer.material != "builtin:unlit-alpha" && renderer.material != "builtin:unlit-additive" &&
                       renderer.material != "builtin:procedural-material" && renderer.material != "builtin:procedural-texture"))) ||
                    double.IsNaN(renderer.sizeScale) || double.IsInfinity(renderer.sizeScale) ||
                    renderer.sizeScale <= 0 ||
                    renderer.sizeScale > 10000 || Math.Abs(renderer.sizeScale - configured.sizeScale) > 0.0001)
                    throw new InvalidOperationException("Unity GPU renderer material/size binding is unsupported or mismatched for " + nodeId + ".");
                sizeScale = (float)renderer.sizeScale;
                var firstSprite = renderBindings[0].spriteAnimation;
                if ((renderer.spriteAnimation == null) != (firstSprite == null) ||
                    renderer.spriteAnimation != null &&
                    (renderer.spriteAnimation.partCount != firstSprite.partCount ||
                     !renderer.spriteAnimation.values.SequenceEqual(firstSprite.values)))
                {
                    throw new InvalidOperationException("Unity GPU billboard renderers in one program must share the same Sprite editor animation.");
                }
            }
            try
            {
                LiberaGpuParticleRuntime.ValidateSpawnableConfiguration(gpuProgram,
                    isModel ? null : customGpuMaterial ? customGpuMaterial : configured.billboardMaterial, configured.textures, generatedIds);
            }
            catch (ArgumentException error)
            {
                throw new InvalidOperationException("Unity GPU binding " + nodeId + " is invalid: " + error.Message, error);
            }
            var topologyDraws = delivery.topologyDraws ?? Array.Empty<LiberaGpuTopologyDrawPayload>();
            if (topologyDraws.Length > 8)
                throw new InvalidOperationException("Invalid GPU topology draws: at most 8 per program (" + nodeId + ").");
            var topologyTextures = new Texture[topologyDraws.Length];
            for (var index = 0; index < topologyDraws.Length; ++index)
            {
                var draw = topologyDraws[index] ?? throw new InvalidOperationException("Invalid GPU topology draw.");
                draw.Validate(packageMetadata.capacity);
                if (draw.texture == "builtin:white") continue;
                if (!renderAssets.TryGetValue(draw.texture, out var asset) || !asset.texture)
                    throw new InvalidOperationException("No Unity Texture binding exists for GPU topology texture '" + draw.texture + "'.");
                topologyTextures[index] = asset.texture;
            }
            var fieldSource = delivery.fieldSource != null && delivery.fieldSource.IsSource ? delivery.fieldSource : null;
            fieldSource?.Validate();
            return new LiberaFxPreparedGpuProgram
            {
                fieldSource = fieldSource,
                topologyDraws = topologyDraws,
                topologyTextures = topologyTextures,
                nodeId = nodeId,
                binding = configured,
                program = gpuProgram,
                packageMetadata = packageMetadata,
                spawnRate = packageMetadata.AuthoredSpawnRate ? packageMetadata.spawnRate : configured.spawnRate,
                sizeScale = sizeScale,
                additiveBlend = renderBindings.Length > 0 && renderBindings[0].material == "builtin:unlit-additive",
                spriteAnimation=renderBindings.Length==0 || isModel ? null : renderBindings[0].spriteAnimation,
                generatedResources = generated,
                drawMatrixRowNodeBytes = drawTransform?.rowNodeBytes,
                proceduralTexture = gpuProceduralTexture,
                proceduralMaterial = gpuProceduralMaterial,
                customMaterial = customGpuMaterial,
                model = model
            };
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
            // A model program's unsampled Texture2D: nothing reads it, so nothing binds it.
            foreach (var resource in program?.UnboundModelTextures() ?? Array.Empty<string>())
                if (!byId.ContainsKey(resource)) generated.Add(resource);
            if (generated.Any(byId.ContainsKey) || metadata.resources.Length != byId.Count + generated.Count)
                throw new InvalidOperationException("Unity GPU texture binding count does not match metadata for " + nodeId + ".");
            foreach (var resource in metadata.resources)
                if (!byId.ContainsKey(resource.id) && !generated.Contains(resource.id))
                    throw new InvalidOperationException("Unity GPU resource '" + resource.id + "' is unbound for " + nodeId + ".");
        }

        private static HashSet<string> ParseGpuContainerIds(byte[] bytes)
        {
            var ids = new HashSet<string>(StringComparer.Ordinal);
            if (bytes == null || bytes.Length == 0) return ids;
            if (bytes.Length > 4 * 1024 * 1024) throw new InvalidOperationException("GPU authored snapshot exceeds 4 MiB.");
            var json = Encoding.UTF8.GetString(bytes);
            LiberaFxGpuContainerSnapshotList wrapper;
            try { wrapper = JsonUtility.FromJson<LiberaFxGpuContainerSnapshotList>("{\"items\":" + json + "}"); }
            catch (Exception error) { throw new InvalidOperationException("GPU authored snapshot JSON is malformed.", error); }
            if (wrapper == null || wrapper.items == null || wrapper.items.Length > 16)
                throw new InvalidOperationException("GPU authored snapshot count is invalid.");
            foreach (var snapshot in wrapper.items)
                if (snapshot == null || !TryCanonicalGuid(snapshot.id, out var id) || !ids.Add(id))
                    throw new InvalidOperationException("GPU authored snapshot has an invalid or duplicate node GUID.");
            return ids;
        }

        internal static bool HasGpuContainers(byte[] bytes) => ParseGpuContainerIds(bytes).Count != 0;

        private LiberaFxGpuManifestProgram[] ParseGpuPrograms(byte[] bytes, HashSet<string> authoredIds,
            LiberaFxGpuDrawTransformPayload[] drawTransforms, out LiberaFxFluidManifestProgram[] fluids,
            out LiberaFxGeneratedRenderTexturePayload[] generatedDrawBindings, out string[] parentScopes,
            out LiberaFxFluid3DManifestProgram[] volumes)
        {
            parentScopes = null;
            volumes = Array.Empty<LiberaFxFluid3DManifestProgram>();
            fluids = Array.Empty<LiberaFxFluidManifestProgram>();
            generatedDrawBindings = Array.Empty<LiberaFxGeneratedRenderTexturePayload>();
            var transformIds = new HashSet<string>(
                (drawTransforms ?? Array.Empty<LiberaFxGpuDrawTransformPayload>()).Select(transform => transform.nodeId),
                StringComparer.Ordinal);
            if (transformIds.Any(id => !authoredIds.Contains(id)))
                throw new InvalidOperationException("GPU draw Matrix binding does not match an authored GPU container.");
            if (bytes == null || bytes.Length == 0)
            {
                if (authoredIds.Count != 0)
                    throw new InvalidOperationException("GPU authored nodes have no executable GpuPrograms payload.");
                return Array.Empty<LiberaFxGpuManifestProgram>();
            }
            if (bytes.Length > 16 * 1024 * 1024)
                throw new InvalidOperationException("GPU executable payload exceeds 16 MiB.");
            LiberaFxGpuManifestPayload manifest;
            var json = Encoding.UTF8.GetString(bytes);
            json=System.Text.RegularExpressions.Regex.Replace(json,@"""spriteAnimation""\s*:\s*\{",
                "\"__liberafxHasSpriteAnimation\":true,\"spriteAnimation\":{",
                System.Text.RegularExpressions.RegexOptions.CultureInvariant,TimeSpan.FromSeconds(1));
            try { manifest = JsonUtility.FromJson<LiberaFxGpuManifestPayload>(json); }
            catch (Exception error) { throw new InvalidOperationException("GPU executable payload JSON is malformed.", error); }
            if (manifest == null || manifest.version != 4 ||
                manifest.programs == null || manifest.programs.Length > 16)
                throw new InvalidOperationException("GPU executable payload must use the current manifest schema.");
            var resources = LiberaFluid2DManifestValidation.Read(json);
            generatedDrawBindings = resources.drawBindings;
            parentScopes = resources.parentScopes;
            volumes = resources.volumes.ToArray();
            foreach (var program in manifest.programs)
                program.generatedResources = resources.generated.TryGetValue(CanonicalGuid(program.nodeId), out var generated)
                    ? generated : Array.Empty<LiberaFxGeneratedGpuResource>();
            fluids = manifest.fluidPrograms ?? Array.Empty<LiberaFxFluidManifestProgram>();
            if (fluids.Length + manifest.programs.Length > 16)
                throw new InvalidOperationException("GPU fluid program count is invalid.");
            foreach (var fluid in fluids)
            {
                fluid.automaticPlane = resources.automaticPlanes.TryGetValue(CanonicalGuid(fluid.nodeId), out var automaticPlane)
                    ? automaticPlane : true;
                if (fluid.settings == null) throw new InvalidOperationException("Missing fluid settings.");
                if (resources.models.TryGetValue(CanonicalGuid(fluid.nodeId), out var model))
                    fluid.settings.ApplyModel(model);
            }
            var programs = new Dictionary<string, LiberaFxGpuManifestProgram>(StringComparer.Ordinal);
            foreach (var program in manifest.programs)
            {
                if (program == null || !TryCanonicalGuid(program.nodeId, out var id) ||
                    programs.ContainsKey(id))
                    throw new InvalidOperationException("GPU executable payload has an invalid or duplicate node GUID.");
                program.nodeId = id;
                programs.Add(id, program);
            }
            var ids = new HashSet<string>(programs.Keys, StringComparer.Ordinal);
            foreach (var fluid in fluids)
            {
                if (fluid == null || !TryCanonicalGuid(fluid.nodeId, out var id) || !ids.Add(id) ||
                    fluid.settings == null || fluid.renderer == null || fluid.renderer.material != LiberaFluid2DSettings.MaterialFor(fluid.settings.ModelId) ||
                    float.IsNaN(fluid.renderer.sizeScale) || float.IsInfinity(fluid.renderer.sizeScale) ||
                    fluid.renderer.sizeScale <= 0 || fluid.renderer.sizeScale > 10000)
                    throw new InvalidOperationException("GPU fluid program is invalid or duplicated.");
                fluid.nodeId = id;
                fluid.settings.Validate();
            }
            foreach (var volume in volumes)
                if (!ids.Add(volume.nodeId)) throw new InvalidOperationException("GPU Fluid 3D program is duplicated.");
            if (ids.Count != authoredIds.Count || authoredIds.Any(id => !ids.Contains(id)))
                throw new InvalidOperationException("GPU authored node IDs do not match compiled executable programs.");
            if (fluids.Length != 0) LiberaFluid2DInstance.ValidateAssets();
            if (volumes.Length != 0) LiberaFluid3DInstance.ValidateAssets();
            return programs.OrderBy(pair => pair.Key, StringComparer.Ordinal).Select(pair => pair.Value).ToArray();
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
