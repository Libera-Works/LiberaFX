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
        private readonly Dictionary<string, LiberaFxUnityRenderAssetBinding> renderAssets;
        private readonly LiberaFxTextureBinding[] textureFiles = Array.Empty<LiberaFxTextureBinding>();
        private readonly Dictionary<string, LiberaFxUnityMaterialBinding> materials;
        private readonly Dictionary<string, Dictionary<string, string>> materialPropertyMappings;
        private readonly Dictionary<string, LiberaFxUnityGpuProgramBinding> gpuPrograms;
        internal string effectName = ""; // in the log line about a changed node pack (#327)

        public LiberaFxUnityBindingLookup(LiberaFxUnityBindingAsset source, LiberaFxEffectAsset packageAsset = null)
        {
            renderAssets = new Dictionary<string, LiberaFxUnityRenderAssetBinding>(StringComparer.Ordinal);
            materials = new Dictionary<string, LiberaFxUnityMaterialBinding>(StringComparer.Ordinal);
            materialPropertyMappings = new Dictionary<string, Dictionary<string, string>>(StringComparer.Ordinal);
            gpuPrograms = new Dictionary<string, LiberaFxUnityGpuProgramBinding>(StringComparer.Ordinal);
            if (packageAsset != null)
            {
                AddRenderAssets(packageAsset.AutoResolvedAssets, allowOverride: true, skipEmptyAsset: true);
                AddRenderAssets(packageAsset.ResourceOverrides, allowOverride: true, skipEmptyAsset: true);
                AddMaterials(packageAsset.AutoResolvedMaterials, allowOverride: true, skipMissingMaterial: true);
                AddMaterials(packageAsset.MaterialOverrides, allowOverride: true, skipMissingMaterial: true);
                textureFiles = packageAsset.Textures;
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

        // #141: whether an engine asset (LIBERA_ENGINE_ASSET_* kind) resolves, and adding one a transferred package
        // names that the effect asset's own bindings never saw (LiberaFxAssetOverride.AddMissingBindings).
        internal bool Has(uint kind, string identity) =>
            kind == LiberaFxEngineAssets.MaterialKind
                ? materials.TryGetValue(identity, out var material) && material.material
                : renderAssets.TryGetValue(identity, out var asset) &&
                  (kind == LiberaFxEngineAssets.ModelKind ? (bool)asset.mesh : (bool)asset.texture);

        internal void AddResolved(uint kind, string identity, UnityEngine.Object value)
        {
            if (kind == LiberaFxEngineAssets.MaterialKind)
            {
                if (value is Material material)
                    AddMaterials(new[] { new LiberaFxUnityMaterialBinding { assetIdentity = identity, material = material } },
                        allowOverride: true, skipMissingMaterial: true);
                return;
            }
            renderAssets.TryGetValue(identity, out var existing);
            var binding = new LiberaFxUnityRenderAssetBinding
            {
                assetIdentity = identity, mesh = existing?.mesh, texture = existing?.texture,
                defaultMaterials = existing?.defaultMaterials ?? Array.Empty<Material>(),
                defaultTintPropertyNames = existing?.defaultTintPropertyNames ?? Array.Empty<string>()
            };
            if (kind == LiberaFxEngineAssets.ModelKind && value is Mesh mesh) binding.mesh = mesh;
            else if (kind == LiberaFxEngineAssets.TextureKind && value is Texture texture) binding.texture = texture;
            else return;
            renderAssets[identity] = binding;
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

        /// <summary>
        /// One package scope (#139): Core reads its GPU work (libera_gpu_payload_read: containers, programs, fluids and
        /// the render configuration's GPU bindings) and its draws (libera_render_describe) once, with every
        /// engine-neutral rule applied, for all plays of the effect (#394: host and its scope, 0 the effect, 1 + i template i);
        /// Unity resolves the identity strings into its assets and creates nothing yet. renderBytes: kept for its lights and ribbons.
        /// </summary>
        public LiberaFxPreparedScope Prepare(string templateId, byte[] renderBytes, NativeSpawnableHost host, uint scope) =>
            Prepare(templateId, renderBytes, host.GpuPayload(scope), () => host.RenderDescription(scope, true));

        /// <summary>The same of payloads that no host plays.</summary>
        public LiberaFxPreparedScope Prepare(string templateId, byte[] renderBytes, byte[] gpuBytes, bool isRoot = false) =>
            Prepare(templateId, renderBytes, NativeGpuPayload.Read(gpuBytes, renderBytes),
                () => NativeRenderDescription.Describe(renderBytes, true));

        // describe: with the preview's draws; asked only when there is a render configuration.
        private LiberaFxPreparedScope Prepare(string templateId, byte[] renderBytes, NativeGpuPayload read, Func<NativeRenderDescription> describe)
        {
            using var payload = read;
            if (LiberaFxGraphics.Missing) return LiberaFxPreparedScope.WithoutDraws(templateId, (int)payload.Info.containerCount);
            cannotPass.Clear();
            var generatedDrawBindings = GeneratedDrawBindings(payload);
            ReadRender(renderBytes, describe, generatedDrawBindings, payload.Info.programCount != 0, out var renderView, out var cpuParticles, out var unmerged, out var missingRenderers, out var renderNodes);
            var procedural = renderBytes == null || renderBytes.Length == 0 ? null
                : LiberaFxProceduralDescription.Read(describe());
            LiberaFxTextureBinding.Apply(textureFiles, procedural);
            var info = payload.Info;
            if (info.fluid2DCount != 0) LiberaFluid2DInstance.ValidateAssets();
            if (info.fluid3DCount != 0) LiberaFluid3DInstance.ValidateAssets();
            // Programs in node id order, as the GPU scopes were always created.
            var programs = Enumerable.Range(0, (int)info.programCount)
                .SelectMany(index => Enumerable.Range(0, Math.Max(1, (int)payload.Program((uint)index).rendererCount))
                    .Select(place => ResolveGpuProgram(payload, (uint)index, (uint)place, renderView)))
                .OrderBy(program => program.nodeId, StringComparer.Ordinal).ToArray();
            var nodes = renderNodes.Select(ResolveRenderNode).ToArray();
            for (var index = 0; index < nodes.Length; ++index)
                if (nodes[index].ribbon != null) NoteCannotPass(nodes[index].ribbon.material, "CPU Ribbon Renderer " + nodes[index].nodeId);
            return new LiberaFxPreparedScope
            {
                templateId = templateId,
                levels = scopeLevels,
                renderView = renderView,
                gpuContainerCount = (int)info.containerCount,
                parentScopes = ParentScopes(payload),
                procedural = procedural,
                renderNodes = nodes,
                cpuParticles = cpuParticles,
                unmerged = unmerged.Concat(cannotPass).ToArray(),
                missingRenderers = missingRenderers,
                gpuPrograms = programs,
                fluidPrograms = Enumerable.Range(0, (int)info.fluid2DCount).Select(index => Fluid2D(payload, (uint)index)).ToArray(),
                fluid3DPrograms = Enumerable.Range(0, (int)info.fluid3DCount).Select(index => Fluid3D(payload, (uint)index)).ToArray()
            };
        }

        // #300: Metaball, Ribbon and Decal Renderers have no values per particle to pass to a material that reads parameters;
        // the statistics say so for the scope being prepared.
        private readonly List<string> cannotPass = new List<string>();

        private void NoteCannotPass(Material material, string renderer)
        {
            if (LiberaFxMaterialParameters.Reads(material))
                cannotPass.Add(material.name + ": a " + renderer + " cannot pass material parameters: the material shows their defaults");
        }

        // Draw texture slots fed by a fluid output of this scope (a Ribbon renderer's main texture, a model's Engine Material).
        private static unsafe LiberaFxGeneratedRenderTexturePayload[] GeneratedDrawBindings(NativeGpuPayload payload)
        {
            var bindings = new LiberaFxGeneratedRenderTexturePayload[payload.Info.generatedDrawBindingCount];
            for (var index = 0u; index < bindings.Length; ++index)
            {
                var binding = payload.GeneratedDrawBinding(index);
                bindings[index] = new LiberaFxGeneratedRenderTexturePayload
                {
                    nodeId = NativeDescriptions.Guid(binding.nodeId), producerNodeId = NativeDescriptions.Guid(binding.producer),
                    output = binding.output, slot = binding.slot, association = binding.association,
                    index = binding.index, mainTexture = binding.mainTexture != 0,
                    name = payload.String(LiberaNative.LIBERA_GPU_STRING_GENERATED_DRAW_NAME, 0, index)
                };
            }
            return bindings;
        }

        // Local Field: the scopes above this one, nearest first (null = the root); null when no ancestor fluid is read.
        private static unsafe string[] ParentScopes(NativeGpuPayload payload)
        {
            if (payload.Info.parentScopeCount == 0) return null;
            // One element per scope: 16 id bytes (capacity counts elements, not bytes); System.Guid only carries them.
            var ids = payload.Values<Guid>(LiberaNative.LIBERA_GPU_VALUES_PARENT_SCOPES);
            var scopes = new string[ids.Length];
            fixed (Guid* first = ids)
            {
                var id = (byte*)first;
                for (var index = 0; index < scopes.Length; ++index)
                    scopes[index] = NativeDescriptions.IsZero(id + index * 16) ? null : NativeDescriptions.Guid(id + index * 16);
            }
            return scopes;
        }

        // The texture of a Flow Map; null for a fluid that flows.
        private Texture FlowMapTexture(string identity)
        {
            if (string.IsNullOrEmpty(identity)) return null;
            if (!renderAssets.TryGetValue(identity, out var binding) || !binding.texture)
                throw new InvalidOperationException("No Unity Texture binding exists for the Flow Map texture '" + identity + "'.");
            return binding.texture;
        }

        private unsafe LiberaFxPreparedFluidProgram Fluid2D(NativeGpuPayload payload, uint index)
        {
            var info = payload.Fluid(0, index);
            return new LiberaFxPreparedFluidProgram
            {
                nodeId = NativeDescriptions.Guid(info.nodeId),
                settings = LiberaFluid2DSettings.FromCore(payload.Fluid2DSettings(index)),
                sizeScale = (float)info.sizeScale,
                automaticPlane = (info.flags & LiberaNative.LIBERA_GPU_FLUID_AUTOMATIC_PLANE) != 0,
                drawMatrixRowNodeBytes = (info.flags & LiberaNative.LIBERA_GPU_FLUID_HAS_DRAW_MATRIX) != 0
                    ? NativeDescriptions.Rows(info.drawMatrixRows, 4) : null,
                fluidField = FluidField(payload, info, LiberaNative.LIBERA_GPU_STRING_FLUID2D_FIELD_TAG, index),
                texture = FlowMapTexture(payload.String(LiberaNative.LIBERA_GPU_STRING_FLUID2D_TEXTURE, index))
            };
        }

        private static unsafe LiberaFxPreparedFluid3DProgram Fluid3D(NativeGpuPayload payload, uint index)
        {
            var info = payload.Fluid(1, index);
            return new LiberaFxPreparedFluid3DProgram
            {
                nodeId = NativeDescriptions.Guid(info.nodeId),
                settings = LiberaFluid3DSettings.FromCore(payload.Fluid3DSettings(index)),
                drawMatrixRowNodeBytes = (info.flags & LiberaNative.LIBERA_GPU_FLUID_HAS_DRAW_MATRIX) != 0
                    ? NativeDescriptions.Rows(info.drawMatrixRows, 4) : null,
                fieldSource = (info.flags & LiberaNative.LIBERA_GPU_FLUID_HAS_FIELD_SOURCE) == 0 ? null : new LiberaGpuFieldSourcePayload
                {
                    tags = Enumerable.Range(0, (int)info.fieldSourceTagCount)
                        .Select(tag => payload.String(LiberaNative.LIBERA_GPU_STRING_FLUID3D_SOURCE_TAG, 0, index, (uint)tag)).ToArray(),
                    cell = info.fieldSourceCell
                },
                fluidField = FluidField(payload, info, LiberaNative.LIBERA_GPU_STRING_FLUID3D_FIELD_TAG, index),
                surfaceEvents = SurfaceEvents(payload, index, info.surfaceEventCount)
            };
        }

        private static LiberaFluid3DEventsPayload[] SurfaceEvents(NativeGpuPayload payload, uint fluid, uint count)
        {
            var events = new LiberaFluid3DEventsPayload[count];
            for (var index = 0u; index < count; ++index)
            {
                var publish = payload.Fluid3DEvents(fluid, index, out var amount, out var fromSpeed);
                events[index] = new LiberaFluid3DEventsPayload
                    { publish = LiberaGpuPointSetPublishPayload.FromCore(publish, 0), amount = amount, fromSpeed = fromSpeed };
            }
            return events;
        }

        // A fluid's coarse grid for Collect Libera Fluids Fields (Core checked it against the fluid's settings); null:
        // not a Fluid Field source.
        private static unsafe LiberaFluidFieldGrid FluidField(NativeGpuPayload payload, NativeGpuFluidInfo info, uint tagString, uint index)
        {
            if (info.fieldTagCount == 0) return null;
            var grid = new LiberaFluidFieldGrid
            {
                gpu = new LiberaFluidFieldGrid(),
                factor = (int)info.fieldFactor,
                tags = Enumerable.Range(0, (int)info.fieldTagCount).Select(tag => payload.String(tagString, 0, index, (uint)tag)).ToArray()
            };
            for (var axis = 0; axis < 3; ++axis)
            {
                grid.dims[axis] = info.fieldDims[axis];
                grid.boxMin[axis] = info.fieldBoxMin[axis];
                grid.boxSize[axis] = info.fieldBoxSize[axis];
                grid.gpu.dims[axis] = info.fieldGpuDims[axis];
                grid.gpu.boxMin[axis] = info.fieldGpuBoxMin[axis];
                grid.gpu.boxSize[axis] = info.fieldGpuBoxSize[axis];
            }
            return grid;
        }
    }
}
