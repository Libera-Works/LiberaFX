using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #139: a scope's render configuration as Core describes it (libera_render_describe): every engine-neutral rule
    // (ids, inputs, targets, bounds, Render Graph outputs, ribbon settings, the Material pin merge) is Core's. Unity
    // only resolves the identity strings into its assets. Procedural resources come from the same description
    // (LiberaFxProceduralDescription).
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

        private static unsafe DescribedDraw Describe(NativeRenderDescription description, uint index, LiberaFxName renderView,
            LiberaFxLodLevels levels)
        {
            var info = description.Draw(index);
            var draw = new DescribedDraw
            {
                index = index, info = info, nodeId = NativeDescriptions.Guid(info.nodeId),
                materials = Materials(description, index, LiberaNative.LIBERA_DRAW_LIST_MATERIALS),
                textures = Textures(description, index, LiberaNative.LIBERA_DRAW_LIST_TEXTURES),
                inputs = Inputs(description, index, LiberaNative.LIBERA_DRAW_LIST_INPUTS),
                drawRows = (info.flags & LiberaNative.LIBERA_DRAW_HAS_DRAW_MATRIX) != 0 ? NativeDescriptions.Rows(info.drawMatrixRows, 4) : null
            };
            if (info.kind != LiberaNative.LIBERA_DRAW_DEBUG_TEXT && info.kind != LiberaNative.LIBERA_DRAW_DEBUG_MODEL)
                draw.sort = LiberaFxDrawSort.FromCore(info.targetKind, info.slotBlend, info.sortGroup, info.globalOrder, info.order,
                    description.DrawString(index, LiberaNative.LIBERA_DRAW_STRING_TARGET_SLOT), true, info.boundsMode, info.boundsPadding,
                    new double[] { info.boundsCenter[0], info.boundsCenter[1], info.boundsCenter[2] },
                    new double[] { info.boundsExtent[0], info.boundsExtent[1], info.boundsExtent[2] }).InView(renderView)
                    .WithLevels(levels, description.DrawLevelsEntry(index)); // #146/#185
            return draw;
        }

        private static unsafe LiberaFxRenderInputPayload[] Inputs(NativeRenderDescription description, uint draw, uint list)
        {
            var count = description.DrawListCount(draw, list);
            var inputs = new LiberaFxRenderInputPayload[count];
            for (var index = 0u; index < count; ++index)
            {
                var input = new NativeDrawInput { structSize = (uint)sizeof(NativeDrawInput) };
                NativeDescriptions.Require(LiberaNative.libera_render_description_draw_input(description.Handle, draw, list, index,
                    ref input), "libera_render_description_draw_input");
                inputs[index] = Input(input, description.DrawListString(draw, list, index, 0),
                    input.hasParameter != 0 ? description.DrawListString(draw, list, index, 1) : null);
            }
            return inputs;
        }

        private static unsafe LiberaFxRenderMaterialPayload[] Materials(NativeRenderDescription description, uint draw, uint list)
        {
            var count = description.DrawListCount(draw, list);
            var materials = new LiberaFxRenderMaterialPayload[count];
            for (var index = 0u; index < count; ++index)
            {
                var resource = new NativeDrawResource { structSize = (uint)sizeof(NativeDrawResource) };
                NativeDescriptions.Require(LiberaNative.libera_render_description_draw_resource(description.Handle, draw, list,
                    index, ref resource), "libera_render_description_draw_resource");
                materials[index] = new LiberaFxRenderMaterialPayload { slot = resource.slot, path = description.DrawListString(draw, list, index, 0) };
            }
            return materials;
        }

        private static unsafe LiberaFxRenderTexturePayload[] Textures(NativeRenderDescription description, uint draw, uint list)
        {
            var count = description.DrawListCount(draw, list);
            var textures = new LiberaFxRenderTexturePayload[count];
            for (var index = 0u; index < count; ++index)
            {
                var resource = new NativeDrawResource { structSize = (uint)sizeof(NativeDrawResource) };
                NativeDescriptions.Require(LiberaNative.libera_render_description_draw_resource(description.Handle, draw, list,
                    index, ref resource), "libera_render_description_draw_resource");
                textures[index] = Texture(resource, description.DrawListString(draw, list, index, 0), description.DrawListString(draw, list, index, 1));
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
        // #146/#185 the quality / LOD table of the scope being prepared (ReadRender, then ResolveGpuProgram).
        private LiberaFxLodLevels scopeLevels;

        private unsafe void ReadRender(byte[] bytes, Func<NativeRenderDescription> describe, LiberaFxGeneratedRenderTexturePayload[] generated, bool gpuParticles,
            out LiberaFxName renderView, out LiberaFxPreparedCpuParticleRenderer[] cpuParticles, out string[] unmerged, out LiberaFxProjectDraw[] projectDraws, out List<LiberaFxRenderNodePayload> nodes)
        {
            renderView = LiberaFxRenderViewFilter.Game;
            cpuParticles = Array.Empty<LiberaFxPreparedCpuParticleRenderer>();
            unmerged = Array.Empty<string>();
            projectDraws = Array.Empty<LiberaFxProjectDraw>();
            nodes = new List<LiberaFxRenderNodePayload>();
            scopeLevels = null;
            if (bytes == null || bytes.Length == 0) return;
            var description = describe();
            var kept = false; // by a prepared renderer; what throws leaves it to the finalizer
            // #128: the Render View the scope's renderers draw into; every renderer's sort carries it.
            renderView = LiberaFxDrawSort.ReadRenderView(description.RenderView(), playView);
            // #146/#185: the scope's quality / LOD table; every renderer's sort names its entry (GPU programs too).
            scopeLevels = description.Levels();
            var particles = new List<LiberaFxPreparedCpuParticleRenderer>();
            var reasons = new List<string>();
            for (var index = 0u; index < description.Info.drawCount; ++index)
            {
                var draw = Describe(description, index, renderView, scopeLevels);
                var reason = description.DrawString(index, LiberaNative.LIBERA_DRAW_STRING_UNMERGED);
                if (!string.IsNullOrEmpty(reason)) reasons.Add(reason);
                var own = generated.Where(binding => binding.nodeId == draw.nodeId).ToArray();
                switch (draw.info.kind)
                {
                    case LiberaNative.LIBERA_DRAW_SPRITE:
                        var sprite = ResolveCpuSprite(description, draw);
                        sprite.mayShareBatch = description.DrawMayShareBatch(index, gpuParticles ? 1u : 0u) != 0;
                        particles.Add(sprite);
                        break;
                    case LiberaNative.LIBERA_DRAW_METABALL: particles.Add(ResolveCpuMetaball(description, draw, own)); break;
                    case LiberaNative.LIBERA_DRAW_MODEL:
                        var prepared = ResolveCpuModel(description, draw, own);
                        if (prepared.cpuSpriteGpu != null && prepared.proceduralModel == null &&
                            LiberaFxCpuModelExpansion.Unsupported(prepared.model.mesh, prepared.materialParameters != null || prepared.proceduralMaterial != null ||
                                LiberaFxMaterialParameters.Marked(prepared.model.materials)) ==
                            LiberaFxCpuModelExpansion.RowChannelUsed)
                            reasons.Add("Model " + draw.nodeId + ": " + LiberaFxCpuModelExpansion.RowChannelUsed + ": one draw for every particle");
                        prepared.mayShareBatch = description.DrawMayShareBatch(index, gpuParticles ? 1u : 0u) != 0;
                        particles.Add(prepared);
                        break;
                    case LiberaNative.LIBERA_DRAW_DECAL: particles.Add(ResolveCpuDecal(description, draw, own)); break;
                    case LiberaNative.LIBERA_DRAW_RIBBON:
                        nodes.Add(RibbonNode(description, draw, own));
                        kept = true;
                        break;
                    case LiberaNative.LIBERA_DRAW_DEBUG_TEXT:
                    case LiberaNative.LIBERA_DRAW_DEBUG_MODEL: nodes.Add(DebugNode(description, draw)); break;
                    case LiberaNative.LIBERA_DRAW_PROJECT:
                        particles.Add(ProjectRenderer(draw, description));
                        kept = true;
                        break;
                    case LiberaNative.LIBERA_DRAW_RADIAL_BLUR: break; // #556: its places come from Core with those of the Output Properties
                    case LiberaNative.LIBERA_DRAW_LIGHT:
                        particles.Add(CpuLight(draw, description));
                        kept = true;
                        break;
                    default: throw new NotSupportedException("Unknown renderer kind " + draw.info.kind + "."); // #302: never drawn as another kind
                }
            }
            cpuParticles = particles.ToArray();
            unmerged = reasons.ToArray();
            projectDraws = particles.Where(renderer => renderer.project != null).Select(renderer => renderer.project).ToArray();
            if (!kept) description.Dispose();
        }

        private unsafe LiberaFxPreparedCpuParticleRenderer ResolveCpuSprite(NativeRenderDescription description, DescribedDraw draw)
        {
            var info = draw.info;
            var spriteMaterial = ResolveSpriteMaterial(description.DrawString(draw.index, LiberaNative.LIBERA_DRAW_STRING_MATERIAL),
                OptionalId(info.flags, LiberaNative.LIBERA_DRAW_HAS_PROCEDURAL_MATERIAL, info.proceduralMaterial),
                draw.materials, draw.textures, draw.inputs, "CPU Sprite " + draw.nodeId);
            ParticleSpriteAnimation animation = null;
            if ((info.flags & LiberaNative.LIBERA_DRAW_HAS_SPRITE_ANIMATION) != 0)
            {
                animation = new ParticleSpriteAnimation
                {
                    version = (int)info.spriteAnimationVersion, partCount = (int)info.spriteAnimationPartCount,
                    values = description.DrawValues<double>(draw.index, LiberaNative.LIBERA_DRAW_LIST_SPRITE_ANIMATION)
                };
                animation.Validate();
                var atlas = spriteMaterial.FirstTexture;
                if (atlas && !animation.TextureMatches(atlas.width, atlas.height))
                    throw new InvalidOperationException("CPU particle sprite source image dimensions do not match its authored cells.");
            }
            var custom = description.DrawValues<int>(draw.index, LiberaNative.LIBERA_DRAW_LIST_MATERIAL_CUSTOM_SLOTS);
            return new LiberaFxPreparedCpuParticleRenderer
            {
                materialCustomSlots = custom.Length == 0 ? null : custom.Select(slot => (uint)slot).ToArray(),
                spriteAnimation = animation,
                nodeId = draw.nodeId,
                nodeIdBytes = NativeDescriptions.Bytes(info.nodeId),
                systemId = NativeDescriptions.Guid(info.systemNodeId),
                systemIdBytes = NativeDescriptions.Bytes(info.systemNodeId),
                drawScale = (float)info.drawScale,
                sortMode = info.sortMode,
                sortMethod = info.sortMethod,
                sortResolution = info.sortResolution,
                viewDependent = info.viewDependent,
                sortBox = info.boundsMode == LiberaNative.LIBERA_DRAW_BOUNDS_FIXED,
                sortBoxCenter = new double[] { info.boundsCenter[0], info.boundsCenter[1], info.boundsCenter[2] },
                sortBoxExtent = new double[] { info.boundsExtent[0], info.boundsExtent[1], info.boundsExtent[2] },
                cpuSpriteGpu = LiberaFxCpuSpriteGpuProgram.Read(description, draw.index),
                renderGraph = description.RenderGraph(draw.index),
                materialParameters = LiberaFxMaterialParameters.Read(description, draw.index),
                spriteMaterial = spriteMaterial,
                frameBlend = (info.flags & LiberaNative.LIBERA_DRAW_FRAME_BLEND) != 0,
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
                castShadows = (draw.info.flags & LiberaNative.LIBERA_DRAW_CAST_SHADOWS) != 0,
                nodeIdBytes = NativeDescriptions.Bytes(info.nodeId),
                systemId = NativeDescriptions.Guid(info.systemNodeId),
                systemIdBytes = NativeDescriptions.Bytes(info.systemNodeId),
                drawScale = 1f,
                renderGraph = description.RenderGraph(draw.index),
                drawRows = draw.drawRows,
                sort = draw.sort,
                metaball = true,
                viewDependent = info.viewDependent,
                metaballIsoLevel = info.metaballIsoLevel,
                metaballVoxelSize = info.metaballVoxelSize,
                metaballMaxGridResolution = (int)info.metaballMaxGridResolution,
                metaballMaterial = ResolveMetaballMaterial(draw.nodeId,
                    OptionalId(info.flags, LiberaNative.LIBERA_DRAW_HAS_PROCEDURAL_MATERIAL, info.proceduralMaterial),
                    draw.materials, draw.textures, draw.inputs, generated, "CPU Metaball Renderer " + draw.nodeId)
            };
        }

        // #171 a CPU Decal Renderer: its Render Graph places each particle's decal box; its Engine Material (Core
        // rejects a Procedural Material) is the decal material.
        private unsafe LiberaFxPreparedCpuParticleRenderer ResolveCpuDecal(NativeRenderDescription description, DescribedDraw draw,
            LiberaFxGeneratedRenderTexturePayload[] generated)
        {
            var info = draw.info;
            return new LiberaFxPreparedCpuParticleRenderer
            {
                nodeId = draw.nodeId,
                nodeIdBytes = NativeDescriptions.Bytes(info.nodeId),
                systemId = NativeDescriptions.Guid(info.systemNodeId),
                systemIdBytes = NativeDescriptions.Bytes(info.systemNodeId),
                drawScale = 1f,
                renderGraph = description.RenderGraph(draw.index),
                drawRows = draw.drawRows,
                sort = draw.sort,
                decal = true,
                decalMaxAngle = info.decalMaxAngle,
                viewDependent = info.viewDependent,
                metaballMaterial = draw.materials.Length == 0 ? null : ResolveMetaballMaterial(draw.nodeId, null,
                    draw.materials, draw.textures, draw.inputs, generated, "CPU Decal Renderer " + draw.nodeId)
            };
        }

        // #150: Core reads the particles itself, from the draw's place in the configuration.
        private static unsafe LiberaFxPreparedCpuParticleRenderer CpuLight(DescribedDraw draw, NativeRenderDescription description)
        {
            var info = draw.info;
            return new LiberaFxPreparedCpuParticleRenderer
            {
                nodeId = draw.nodeId,
                nodeIdBytes = NativeDescriptions.Bytes(info.nodeId),
                systemId = NativeDescriptions.Guid(info.systemNodeId),
                systemIdBytes = NativeDescriptions.Bytes(info.systemNodeId),
                drawScale = 1f, sort = draw.sort, viewDependent = info.viewDependent,
                description = description, descriptionDraw = draw.index, engineLights = info.lightType != 0
            };
        }

        // #302: Core reads the particles itself here too. Without the code that draws it, it does nothing but look for that.
        private unsafe LiberaFxPreparedCpuParticleRenderer ProjectRenderer(DescribedDraw draw, NativeRenderDescription description)
        {
            var info = draw.info;
            var name = description.DrawString(draw.index, LiberaNative.LIBERA_DRAW_STRING_RENDERER);
            return new LiberaFxPreparedCpuParticleRenderer
            {
                nodeId = draw.nodeId,
                nodeIdBytes = NativeDescriptions.Bytes(info.nodeId),
                systemId = NativeDescriptions.Guid(info.systemNodeId),
                systemIdBytes = NativeDescriptions.Bytes(info.systemNodeId),
                drawScale = 1f, sort = draw.sort, viewDependent = info.viewDependent,
                description = description, descriptionDraw = draw.index,
                project = new LiberaFxProjectDraw { name = name, typeId = Guid.Parse(NativeDescriptions.Guid(info.rendererType)) },
                metaballMaterial = draw.materials.Length == 0 ? null : ResolveMetaballMaterial(draw.nodeId, null,
                    draw.materials, draw.textures, draw.inputs, null, "Renderer '" + name + "' " + draw.nodeId)
            };
        }

        // A CPU Model Renderer: its Render Graph places each particle's model; the model draw (after Core's Material
        // pin merge) supplies mesh and materials. A Procedural Model replaces the model asset.
        private unsafe LiberaFxPreparedCpuParticleRenderer ResolveCpuModel(NativeRenderDescription description, DescribedDraw draw,
            LiberaFxGeneratedRenderTexturePayload[] generated)
        {
            var info = draw.info;
            var proceduralModel = OptionalId(info.flags, LiberaNative.LIBERA_DRAW_HAS_PROCEDURAL_MODEL, info.proceduralModel);
            var asset = description.DrawString(draw.index, LiberaNative.LIBERA_DRAW_STRING_MODEL_ASSET);
            var node = new LiberaFxRenderNodePayload
            {
                nodeId = draw.nodeId, kind = "model",
                assetPath = asset.Length == 0 && proceduralModel != null ? "builtin:procedural-model" : asset,
                materials = Materials(description, draw.index, LiberaNative.LIBERA_DRAW_LIST_MODEL_MATERIALS),
                textures = Textures(description, draw.index, LiberaNative.LIBERA_DRAW_LIST_MODEL_TEXTURES),
                inputs = Inputs(description, draw.index, LiberaNative.LIBERA_DRAW_LIST_MODEL_INPUTS),
                generatedTextures = generated
            };
            var proceduralMaterial = OptionalId(info.flags, LiberaNative.LIBERA_DRAW_HAS_PROCEDURAL_MATERIAL, info.proceduralMaterial);
            var model = ResolveRenderNode(node, false, proceduralModel != null, proceduralMaterial != null);
            if (model.mesh == null && proceduralModel == null)
                throw new InvalidOperationException("CPU model renderer requires a bound Unity Mesh.");
            return new LiberaFxPreparedCpuParticleRenderer
            {
                nodeId = draw.nodeId,
                castShadows = (draw.info.flags & LiberaNative.LIBERA_DRAW_CAST_SHADOWS) != 0,
                nodeIdBytes = NativeDescriptions.Bytes(info.nodeId),
                systemId = NativeDescriptions.Guid(info.systemNodeId),
                systemIdBytes = NativeDescriptions.Bytes(info.systemNodeId),
                drawScale = 1,
                sortMode = info.sortMode,
                sortMethod = info.sortMethod,
                sortResolution = info.sortResolution,
                viewDependent = info.viewDependent,
                // #285 stage 2: the model's GPU chain (null: the CPU path) and its Cells / Buckets box.
                cpuSpriteGpu = LiberaFxCpuSpriteGpuProgram.Read(description, draw.index),
                sortBox = info.boundsMode == LiberaNative.LIBERA_DRAW_BOUNDS_FIXED,
                sortBoxCenter = new double[] { info.boundsCenter[0], info.boundsCenter[1], info.boundsCenter[2] },
                sortBoxExtent = new double[] { info.boundsExtent[0], info.boundsExtent[1], info.boundsExtent[2] },
                renderGraph = description.RenderGraph(draw.index),
                materialParameters = LiberaFxMaterialParameters.Read(description, draw.index),
                model = model,
                proceduralModel = proceduralModel,
                proceduralMaterial = proceduralMaterial,
                generatedTextures = model.generatedTextures,
                drawRows = draw.drawRows,
                sort = draw.sort
            };
        }

        private unsafe LiberaFxRenderNodePayload RibbonNode(NativeRenderDescription description, DescribedDraw draw,
            LiberaFxGeneratedRenderTexturePayload[] generated)
        {
            var native = new NativeDrawRibbon { structSize = (uint)sizeof(NativeDrawRibbon) };
            NativeDescriptions.Require(LiberaNative.libera_render_description_draw_ribbon(description.Handle, draw.index, ref native),
                "libera_render_description_draw_ribbon");
            var info = draw.info;
            return new LiberaFxRenderNodePayload
            {
                nodeId = draw.nodeId, kind = "ribbon",
                assetPath = description.DrawString(draw.index, LiberaNative.LIBERA_DRAW_STRING_MATERIAL),
                proceduralMaterial = OptionalId(info.flags, LiberaNative.LIBERA_DRAW_HAS_PROCEDURAL_MATERIAL, info.proceduralMaterial),
                materials = draw.materials, textures = draw.textures, inputs = draw.inputs,
                generatedTextures = generated,
                sort = draw.sort,
                // Core builds the strip (libera_ribbon_adapter_create from this description and draw index).
                ribbon = new LiberaFxRibbonDescription
                {
                    facing = native.options.facing, uvMode = native.options.uvMode, viewDependent = info.viewDependent, scope = description, draw = draw.index
                }
            };
        }

        private static LiberaFxRenderNodePayload DebugNode(NativeRenderDescription description, DescribedDraw draw) =>
            new LiberaFxRenderNodePayload
            {
                nodeId = draw.nodeId,
                kind = draw.info.kind == LiberaNative.LIBERA_DRAW_DEBUG_TEXT ? "debugText" : "debugModel",
                assetPath = description.DrawString(draw.index, LiberaNative.LIBERA_DRAW_STRING_MATERIAL),
                text = description.DrawString(draw.index, LiberaNative.LIBERA_DRAW_STRING_TEXT),
                size = draw.info.textSize,
                previewOnly = true,
                inputs = draw.inputs,
                materials = draw.materials,
                textures = draw.textures
            };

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
