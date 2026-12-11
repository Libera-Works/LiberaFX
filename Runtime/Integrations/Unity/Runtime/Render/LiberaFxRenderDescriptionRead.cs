using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #139: a scope's render configuration as Core describes it (libera_render_describe): every engine-neutral rule
    // (ids, inputs, targets, bounds, Render Graph outputs, ribbon settings, the Material pin merge) is Core's. Unity
    // only resolves the identity strings into its assets. Procedural resources and their Procedural Model draws are
    // not part of the description yet and are still read here (docs/site/custom-engine.md, Known gaps).
    internal sealed partial class LiberaFxUnityBindingLookup
    {
        // A draw read from Core: its info and the lists every kind shares.
        private sealed class DescribedDraw
        {
            internal uint index;
            internal NativeDrawInfo info;
            internal string nodeId;
            internal LiberaFxDrawSort sort;
            internal LiberaFxRenderMaterialPayload[] materials;
            internal LiberaFxRenderTexturePayload[] textures;
            internal LiberaFxRenderInputPayload[] inputs;
            internal byte[][] drawRows;
        }

        private static unsafe DescribedDraw Describe(NativeRenderDescription description, uint index, string renderView)
        {
            var info = description.Draw(index);
            var draw = new DescribedDraw
            {
                index = index, info = info, nodeId = NativeDescriptions.Guid(info.nodeId),
                materials = Materials(description, index, NativeDescriptions.ListMaterials),
                textures = Textures(description, index, NativeDescriptions.ListTextures),
                inputs = Inputs(description, index, NativeDescriptions.ListInputs),
                drawRows = (info.flags & NativeDescriptions.DrawHasDrawMatrix) != 0 ? NativeDescriptions.Rows(info.drawMatrixRows, 4) : null
            };
            if (info.kind != NativeDescriptions.DrawDebugText && info.kind != NativeDescriptions.DrawDebugModel)
                draw.sort = LiberaFxDrawSort.FromCore(info.targetKind, info.slotBlend, info.sortGroup, info.globalOrder, info.order,
                    description.DrawString(index, NativeDescriptions.DrawStringTargetSlot), true, info.boundsMode, info.boundsPadding,
                    new double[] { info.boundsCenter[0], info.boundsCenter[1], info.boundsCenter[2] },
                    new double[] { info.boundsExtent[0], info.boundsExtent[1], info.boundsExtent[2] }).InView(renderView);
            return draw;
        }

        private static unsafe LiberaFxRenderInputPayload[] Inputs(NativeRenderDescription description, uint draw, uint list)
        {
            var count = description.ListCount(draw, list);
            var inputs = new LiberaFxRenderInputPayload[count];
            for (var index = 0u; index < count; ++index)
            {
                var input = new NativeDrawInput { structSize = (uint)sizeof(NativeDrawInput) };
                NativeDescriptions.Require(NativeDescriptions.libera_render_description_draw_input(description.Handle, draw, list, index,
                    ref input), "libera_render_description_draw_input");
                inputs[index] = Input(input, description.ListString(draw, list, index, 0),
                    input.hasParameter != 0 ? description.ListString(draw, list, index, 1) : null);
            }
            return inputs;
        }

        private static unsafe LiberaFxRenderMaterialPayload[] Materials(NativeRenderDescription description, uint draw, uint list)
        {
            var count = description.ListCount(draw, list);
            var materials = new LiberaFxRenderMaterialPayload[count];
            for (var index = 0u; index < count; ++index)
            {
                var resource = new NativeDrawResource { structSize = (uint)sizeof(NativeDrawResource) };
                NativeDescriptions.Require(NativeDescriptions.libera_render_description_draw_resource(description.Handle, draw, list,
                    index, ref resource), "libera_render_description_draw_resource");
                materials[index] = new LiberaFxRenderMaterialPayload { slot = resource.slot, path = description.ListString(draw, list, index, 0) };
            }
            return materials;
        }

        private static unsafe LiberaFxRenderTexturePayload[] Textures(NativeRenderDescription description, uint draw, uint list)
        {
            var count = description.ListCount(draw, list);
            var textures = new LiberaFxRenderTexturePayload[count];
            for (var index = 0u; index < count; ++index)
            {
                var resource = new NativeDrawResource { structSize = (uint)sizeof(NativeDrawResource) };
                NativeDescriptions.Require(NativeDescriptions.libera_render_description_draw_resource(description.Handle, draw, list,
                    index, ref resource), "libera_render_description_draw_resource");
                textures[index] = Texture(resource, description.ListString(draw, list, index, 0), description.ListString(draw, list, index, 1));
            }
            return textures;
        }

        // A LiberaDrawInput with its id and material parameter name (render description and GPU renderer lists alike).
        internal static unsafe LiberaFxRenderInputPayload Input(NativeDrawInput input, string id, string parameterName)
        {
            var result = new LiberaFxRenderInputPayload
            {
                id = id, width = (int)input.width, sourceComponent = (int)input.sourceComponent,
                defaults = new double[input.width]
            };
            for (var lane = 0; lane < result.defaults.Length; ++lane) result.defaults[lane] = input.defaults[lane];
            if (input.hasSource != 0)
            {
                result.sourceNodeId = NativeDescriptions.Guid(input.source);
                result.sourceNodeBytes = NativeDescriptions.Bytes(input.source);
            }
            if (input.hasParameter != 0)
                result.materialParameter = new LiberaFxMaterialParameterPayload
                {
                    name = parameterName, kind = input.parameterVector != 0 ? "vector" : "scalar", slot = input.parameterSlot,
                    association = input.parameterAssociation, index = input.parameterIndex
                };
            return result;
        }

        internal static LiberaFxRenderTexturePayload Texture(NativeDrawResource resource, string name, string path) =>
            new LiberaFxRenderTexturePayload { name = name, path = path, slot = resource.slot, association = resource.association, index = resource.index };

        private static unsafe string OptionalId(uint flags, uint flag, byte* id) => (flags & flag) != 0 ? NativeDescriptions.Guid(id) : null;

        /// <summary>The scope's draws: CPU renderers and scene nodes (Ribbon, preview Debug), resolved to Unity assets.</summary>
        private unsafe void ReadRender(byte[] bytes, LiberaFxGeneratedRenderTexturePayload[] generated,
            out string renderView, out LiberaFxPreparedCpuParticleRenderer[] cpuParticles, out List<LiberaFxRenderNodePayload> nodes)
        {
            renderView = LiberaFxRenderViewFilter.Game;
            cpuParticles = Array.Empty<LiberaFxPreparedCpuParticleRenderer>();
            nodes = new List<LiberaFxRenderNodePayload>();
            if (bytes == null || bytes.Length == 0) return;
            using var description = NativeRenderDescription.Describe(bytes, true);
            // #128: the Render View the scope's renderers draw into; every renderer's sort carries it.
            renderView = LiberaFxDrawSort.ReadRenderView(description.RenderView());
            var particles = new List<LiberaFxPreparedCpuParticleRenderer>();
            for (var index = 0u; index < description.Info.drawCount; ++index)
            {
                var draw = Describe(description, index, renderView);
                var own = generated.Where(binding => binding.nodeId == draw.nodeId).ToArray();
                switch (draw.info.kind)
                {
                    case NativeDescriptions.DrawSprite: particles.Add(ResolveCpuSprite(description, draw)); break;
                    case NativeDescriptions.DrawMetaball: particles.Add(ResolveCpuMetaball(description, draw, own)); break;
                    case NativeDescriptions.DrawModel: particles.Add(ResolveCpuModel(description, draw, own)); break;
                    case NativeDescriptions.DrawRibbon: nodes.Add(RibbonNode(description, draw, own)); break;
                    default: nodes.Add(DebugNode(description, draw)); break;
                }
            }
            cpuParticles = particles.ToArray();
        }

        private unsafe LiberaFxPreparedCpuParticleRenderer ResolveCpuSprite(NativeRenderDescription description, DescribedDraw draw)
        {
            var info = draw.info;
            var spriteMaterial = ResolveSpriteMaterial(description.DrawString(draw.index, NativeDescriptions.DrawStringMaterial),
                info.blend == NativeDescriptions.BlendAdditive,
                OptionalId(info.flags, NativeDescriptions.DrawHasProceduralMaterial, info.proceduralMaterial),
                draw.materials, draw.textures, draw.inputs, "CPU Sprite " + draw.nodeId);
            ParticleSpriteAnimation animation = null;
            if ((info.flags & NativeDescriptions.DrawHasSpriteAnimation) != 0)
            {
                animation = new ParticleSpriteAnimation
                {
                    version = (int)info.spriteAnimationVersion, partCount = (int)info.spriteAnimationPartCount,
                    values = description.Values<double>(draw.index, NativeDescriptions.ListSpriteAnimation)
                };
                animation.Validate();
                var atlas = spriteMaterial.FirstTexture;
                if (atlas && !animation.TextureMatches(atlas.width, atlas.height))
                    throw new InvalidOperationException("CPU particle sprite source image dimensions do not match its authored cells.");
            }
            var custom = description.Values<int>(draw.index, NativeDescriptions.ListMaterialCustomSlots);
            return new LiberaFxPreparedCpuParticleRenderer
            {
                materialCustomSlots = custom.Length == 0 ? null : custom.Select(slot => (uint)slot).ToArray(),
                spriteAnimation = animation,
                nodeId = draw.nodeId,
                nodeIdBytes = NativeDescriptions.Bytes(info.nodeId),
                drawScale = (float)info.drawScale,
                renderGraph = description.RenderGraph(draw.index),
                spriteMaterial = spriteMaterial,
                frameBlend = (info.flags & NativeDescriptions.DrawFrameBlend) != 0,
                drawRows = draw.drawRows,
                sort = draw.sort
            };
        }

        // A CPU Metaball Renderer: its Render Graph outputs position, radius, weight and color.
        private unsafe LiberaFxPreparedCpuParticleRenderer ResolveCpuMetaball(NativeRenderDescription description, DescribedDraw draw,
            LiberaFxGeneratedRenderTexturePayload[] generated)
        {
            var info = draw.info;
            return new LiberaFxPreparedCpuParticleRenderer
            {
                nodeId = draw.nodeId,
                nodeIdBytes = NativeDescriptions.Bytes(info.nodeId),
                drawScale = 1f,
                renderGraph = description.RenderGraph(draw.index),
                drawRows = draw.drawRows,
                sort = draw.sort,
                metaball = true,
                metaballIsoLevel = info.metaballIsoLevel,
                metaballVoxelSize = info.metaballVoxelSize,
                metaballMaxGridResolution = (int)info.metaballMaxGridResolution,
                metaballMaterial = ResolveMetaballMaterial(draw.nodeId,
                    OptionalId(info.flags, NativeDescriptions.DrawHasProceduralMaterial, info.proceduralMaterial),
                    draw.materials, draw.textures, draw.inputs, generated, "CPU Metaball Renderer " + draw.nodeId)
            };
        }

        // A CPU Model Renderer: its Render Graph places each particle's model; the model draw (after Core's Material
        // pin merge) supplies mesh and materials. A Procedural Model replaces the model asset.
        private unsafe LiberaFxPreparedCpuParticleRenderer ResolveCpuModel(NativeRenderDescription description, DescribedDraw draw,
            LiberaFxGeneratedRenderTexturePayload[] generated)
        {
            var info = draw.info;
            var proceduralModel = OptionalId(info.flags, NativeDescriptions.DrawHasProceduralModel, info.proceduralModel);
            var asset = description.DrawString(draw.index, NativeDescriptions.DrawStringModelAsset);
            var node = new LiberaFxRenderNodePayload
            {
                nodeId = draw.nodeId, kind = "model",
                assetPath = asset.Length == 0 && proceduralModel != null ? "builtin:procedural-model" : asset,
                billboard = (info.flags & NativeDescriptions.DrawModelBillboard) != 0,
                materials = Materials(description, draw.index, NativeDescriptions.ListModelMaterials),
                textures = Textures(description, draw.index, NativeDescriptions.ListModelTextures),
                inputs = Inputs(description, draw.index, NativeDescriptions.ListModelInputs),
                generatedTextures = generated
            };
            var model = ResolveRenderNode(node, false, proceduralModel != null);
            if (model.mesh == null && proceduralModel == null)
                throw new InvalidOperationException("CPU model renderer requires a bound Unity Mesh.");
            return new LiberaFxPreparedCpuParticleRenderer
            {
                nodeId = draw.nodeId,
                nodeIdBytes = NativeDescriptions.Bytes(info.nodeId),
                drawScale = 1,
                renderGraph = description.RenderGraph(draw.index),
                model = model,
                proceduralModel = proceduralModel,
                proceduralMaterial = OptionalId(info.flags, NativeDescriptions.DrawHasProceduralMaterial, info.proceduralMaterial),
                generatedTextures = model.generatedTextures,
                drawRows = draw.drawRows,
                sort = draw.sort
            };
        }

        private unsafe LiberaFxRenderNodePayload RibbonNode(NativeRenderDescription description, DescribedDraw draw,
            LiberaFxGeneratedRenderTexturePayload[] generated)
        {
            var native = new NativeDrawRibbon { structSize = (uint)sizeof(NativeDrawRibbon) };
            NativeDescriptions.Require(NativeDescriptions.libera_render_description_draw_ribbon(description.Handle, draw.index, ref native),
                "libera_render_description_draw_ribbon");
            var info = draw.info;
            return new LiberaFxRenderNodePayload
            {
                nodeId = draw.nodeId, kind = "ribbon",
                assetPath = description.DrawString(draw.index, NativeDescriptions.DrawStringMaterial),
                proceduralTexture = OptionalId(info.flags, NativeDescriptions.DrawHasProceduralTexture, info.proceduralTexture),
                proceduralMaterial = OptionalId(info.flags, NativeDescriptions.DrawHasProceduralMaterial, info.proceduralMaterial),
                materials = draw.materials, textures = draw.textures, inputs = draw.inputs,
                generatedTextures = generated,
                sort = draw.sort,
                ribbon = new LiberaFxRibbonDescription
                {
                    history = native.history != 0, particles = native.particles != 0, crossRibbon = native.crossRibbon != 0,
                    capacity = (int)native.capacity, field = native.field, maxAge = native.maxAge,
                    sourceNodeId = NativeDescriptions.Guid(native.source), sourceBytes = NativeDescriptions.Bytes(native.source),
                    sourceDrawRows = native.hasSourceDrawRows != 0 ? NativeDescriptions.Rows(native.sourceDrawRows, 4) : null,
                    drawRows = draw.drawRows,
                    options = native.options, topology = native.topology,
                    points = description.Values<LiberaFxRibbonPoint>(draw.index, NativeDescriptions.ListRibbonPoints),
                    program = native.particles != 0 ? description.Values<byte>(draw.index, NativeDescriptions.ListRibbonProgram) : null,
                    renderGraph = description.RenderGraph(draw.index)
                }
            };
        }

        private static LiberaFxRenderNodePayload DebugNode(NativeRenderDescription description, DescribedDraw draw) =>
            new LiberaFxRenderNodePayload
            {
                nodeId = draw.nodeId,
                kind = draw.info.kind == NativeDescriptions.DrawDebugText ? "debugText" : "debugModel",
                assetPath = description.DrawString(draw.index, NativeDescriptions.DrawStringMaterial),
                text = description.DrawString(draw.index, NativeDescriptions.DrawStringText),
                size = draw.info.textSize,
                previewOnly = true,
                inputs = draw.inputs,
                materials = draw.materials,
                textures = draw.textures
            };

        // Procedural resources and Procedural Model draws (not in Core's description yet).
        [Serializable] private sealed class ProceduralPayload
        {
            public int proceduralVersion;
            public LiberaFxProceduralResourcePayload[] proceduralResources;
            public LiberaFxRenderNodePayload[] nodes;
        }

        private static LiberaFxProceduralResourcePayload[] ReadProcedural(byte[] bytes, List<LiberaFxRenderNodePayload> nodes)
        {
            if (bytes == null || bytes.Length == 0) return Array.Empty<LiberaFxProceduralResourcePayload>();
            ProceduralPayload payload;
            try { payload = JsonUtility.FromJson<ProceduralPayload>(Encoding.UTF8.GetString(bytes)); }
            catch (Exception error) { throw new InvalidOperationException("Render configuration JSON is malformed.", error); }
            var resources = payload?.proceduralResources ?? Array.Empty<LiberaFxProceduralResourcePayload>();
            if (payload == null || payload.proceduralVersion != 1 && (payload.proceduralVersion != 0 || resources.Length != 0) ||
                resources.Length > 64)
                throw new NotSupportedException("Unsupported procedural resource metadata version or count.");
            var resourceIds = new HashSet<string>(StringComparer.Ordinal);
            foreach (var resource in resources)
            {
                var recipe = resource?.recipe;
                if (resource == null || !TryCanonicalGuid(resource.nodeId, out var resourceId) || !resourceIds.Add(resourceId) ||
                    recipe == null || recipe.version != 1 ||
                    resource.kind != "ProceduralModel" && resource.kind != "ProceduralTexture" && resource.kind != "ProceduralMaterial" ||
                    recipe.modifiers == null || recipe.modifiers.Length > 16 || recipe.operations == null || recipe.operations.Length > 32 ||
                    recipe.resolution < 16 || recipe.resolution > 1024 || (recipe.resolution & (recipe.resolution - 1)) != 0 ||
                    recipe.blend != "alpha" && recipe.blend != "additive" || !IsFiniteFloat(recipe.emission) || recipe.emission < 0 || recipe.emission > 64 ||
                    recipe.modifiers.Any(m => m == null) || recipe.operations.Any(op => op == null))
                    throw new InvalidOperationException("Invalid procedural resource recipe.");
                resource.nodeId = resourceId;
                ProceduralInputs(resource.inputs);
                var textureSlots = new HashSet<int>();
                foreach (var reference in resource.textures ?? Array.Empty<LiberaFxProceduralTextureReference>())
                {
                    if (reference == null || resource.kind != "ProceduralMaterial" || reference.slot < 0 || reference.slot > 3 ||
                        !textureSlots.Add(reference.slot) || !TryCanonicalGuid(reference.producerNodeId, out var source))
                        throw new InvalidOperationException("Invalid procedural texture binding.");
                    reference.producerNodeId = source;
                }
            }
            foreach (var draw in payload.nodes ?? Array.Empty<LiberaFxRenderNodePayload>())
            {
                if (draw?.kind != "proceduralModel") continue;
                if (!TryCanonicalGuid(draw.nodeId, out var id) || !TryCanonicalGuid(draw.proceduralModel, out var source) ||
                    !resourceIds.Contains(source))
                    throw new InvalidOperationException("Procedural draw is missing its scoped producer.");
                draw.nodeId = id;
                draw.proceduralModel = source;
                foreach (var key in new[] { "texture", "material" })
                {
                    var value = key == "texture" ? draw.proceduralTexture : draw.proceduralMaterial;
                    if (string.IsNullOrEmpty(value)) continue;
                    if (!TryCanonicalGuid(value, out var producer) || !resourceIds.Contains(producer))
                        throw new InvalidOperationException("Procedural draw " + key + " is missing its scoped producer.");
                    if (key == "texture") draw.proceduralTexture = producer; else draw.proceduralMaterial = producer;
                }
                ProceduralInputs(draw.inputs);
                nodes.Add(draw);
            }
            return resources;
        }

        // JsonUtility materializes an absent material parameter as an empty one; sources become Core's id bytes.
        private static void ProceduralInputs(LiberaFxRenderInputPayload[] inputs)
        {
            if (inputs == null || inputs.Length > 256) throw new InvalidOperationException("Procedural input count is invalid.");
            var ids = new HashSet<string>(StringComparer.Ordinal);
            foreach (var input in inputs)
            {
                if (input == null || string.IsNullOrWhiteSpace(input.id) || !ids.Add(input.id) || input.width < 1 || input.width > 4 ||
                    input.defaults == null || input.defaults.Length != input.width || input.sourceComponent < 0 ||
                    input.sourceComponent + input.width > 4 || input.defaults.Any(lane => !IsFiniteFloat(lane)))
                    throw new InvalidOperationException("Invalid procedural input.");
                if (input.materialParameter != null && string.IsNullOrEmpty(input.materialParameter.name)) input.materialParameter = null;
                if (string.IsNullOrEmpty(input.sourceNodeId)) continue;
                if (!TryCanonicalGuid(input.sourceNodeId, out var source)) throw new InvalidOperationException("Invalid procedural input source.");
                input.sourceNodeId = source;
                input.sourceNodeBytes = new NativeSignal(source).Id;
            }
        }

        internal static bool IsFiniteFloat(double value) =>
            !double.IsNaN(value) && !double.IsInfinity(value) &&
            value >= -float.MaxValue && value <= float.MaxValue;

        internal static bool TryCanonicalGuid(string value, out string canonical)
        {
            canonical = null;
            if (!Guid.TryParse(value, out var guid)) return false;
            canonical = guid.ToString("D").ToLowerInvariant();
            return true;
        }
    }
}
