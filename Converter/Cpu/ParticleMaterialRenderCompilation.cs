using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

/// <summary>Bakes renderer links into ordinary shared pixel programs; no adapter-specific mapping logic.</summary>
internal static class ParticleMaterialRenderCompilation
{
    private const string Recipe = "recipe"; // as ProceduralProgramBindings.Resources names it
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web);
    internal static Guid MaterialId(Guid renderer, string? flow, Guid material) => new(
        SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.MaterialLinks.v1:{renderer:D}:{flow}:{material:D}")).AsSpan(0, 16), true);

    /// <summary>The material a renderer draws: its own copy (<see cref="Specialize"/>) when a link reaches the pixels, else the node's.</summary>
    internal static Guid DrawnMaterial(Guid renderer, string? flow, Guid material, ProceduralRecipe recipe, IReadOnlyList<ParticleMaterialBinding> links) =>
        links.Count != 0 && ProceduralPixelCompilation.Compile(recipe).Operations.Any(op => op.Kind == 38 && links.Any(link => link.ParameterId == op.Link))
            ? MaterialId(renderer, flow, material) : material;

    /// <summary>#341: the Procedural Material a Ribbon card draws. <paramref name="links"/>: those of a GPU ribbon (<see cref="RibbonValues"/>), else the card's.</summary>
    internal static Guid RibbonMaterial(GraphNodeSnapshot card, GraphNodeSnapshot material, IReadOnlyList<ParticleMaterialBinding>? links = null) =>
        DrawnMaterial(card.Id, null, material.Id, ProceduralResourceSchema.ReadEffective(material), links ?? ParticleMaterialBindings.Read(card.Parameters));

    /// <summary>#225: what the points of a GPU ribbon carry for <paramref name="material"/>, the node on the card's Material pin.</summary>
    internal static GpuRibbonValues RibbonValues(GraphNodeSnapshot card, GraphNodeSnapshot? material, LiberaFx.Converter.Gpu.GpuProgram program) => GpuRibbonValues.Of(card,
        material is not null && ProceduralResourceSchema.Name(material.Kind) == "ProceduralMaterial" ? ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(material)) : null, program);

    /// <summary>#341: the links of the Ribbon cards (lifted next to their particles), on CPU and GPU.</summary>
    internal static byte[] ApplyRibbons(byte[] bytes, GraphSnapshot graph)
    {
        var flat = GroupBoundaryLowering.Lower(graph);
        JsonObject? scene = null;
        foreach (var card in flat.Nodes.Where(node => RibbonRendererSchema.Is(node.Kind)))
        {
            var links = ParticleMaterialBindings.Read(card.Parameters);
            var gpu = RibbonRendererCompiler.IsGpuTopology(card);
            if (links.Count == 0 && !gpu) continue;
            var edge = flat.Connections.SingleOrDefault(item => item.TargetNodeId == card.Id && item.TargetPortId == RendererInputs.MaterialPort);
            var material = edge is null ? null : flat.Nodes.FirstOrDefault(node => node.Id == edge.SourceNodeId);
            if (material is null || ProceduralResourceSchema.Name(material.Kind) != "ProceduralMaterial")
            {
                if (links.Count == 0) continue;
                throw new InvalidDataException("Particle material links require a Procedural Material.");
            }
            var parameters = ParticleMaterialBindings.Parameters(material);
            var route = TopologyLayer.ParticleRoute.Decode(card);
            if (route is null || route.System == Guid.Empty)
                throw new InvalidDataException($"Ribbon renderer '{card.Name}' links particle values to its material, but its points have no particles. Clear the links, or draw a topology of particles.");
            if (gpu) // #225: the lanes that the package's topology draw names, as floats
            {
                var program = GpuParticleEditorService.ReadState(flat.Nodes.Single(node => node.Id == route.System)).Program;
                var values = RibbonValues(card, material, program);
                if (values.Links.Count == 0) continue;
                scene ??= JsonNode.Parse(bytes)!.AsObject();
                Specialize(scene, material.Id, card.Id, null, values.Links, gpu: true, gpuSources: ParticleMaterialBindings.GpuSources(program),
                    declaredParameters: parameters, modelSlots: values.MaterialSlots);
                continue;
            }
            scene ??= JsonNode.Parse(bytes)!.AsObject();
            var customSlots = new List<int>();
            Specialize(scene, material.Id, card.Id, null, links, customSlots: customSlots, declaredParameters: parameters);
            if (customSlots.Count != 0) // slots past 15 take free lanes, as on a sprite
                scene["cpuParticles"]!.AsArray().Single(draw => draw!["nodeId"]!.GetValue<Guid>() == card.Id)!["materialCustomSlots"] =
                    JsonSerializer.SerializeToNode(customSlots, Json);
        }
        foreach (var card in flat.Nodes.Where(node => RibbonRendererSchema.Is(node.Kind) && !RibbonRendererCompiler.IsGpuTopology(node) &&
            TopologyLayer.ParticleRoute.Decode(node) is { } route && route.System != Guid.Empty))
        {
            var drawn = scene ?? JsonNode.Parse(bytes)!.AsObject();
            if (drawn["cpuParticles"]?.AsArray().FirstOrDefault(draw => draw!["nodeId"]?.GetValue<Guid>() == card.Id)?["proceduralMaterial"]?.GetValue<Guid>() is { } material)
                RequireValues(drawn, material, flat, card.Id);
        }
        return scene is null ? bytes : JsonSerializer.SerializeToUtf8Bytes(scene, Json);
    }

    /// <summary>
    /// #589: the steps of a resource ("recipe") stand in the scene only while it is made: a renderer's copy of a material is compiled from
    /// them again (<see cref="Specialize"/>). A game reads "definition", so the package does not have them. Call it after the last copy.
    /// </summary>
    internal static byte[] WithoutRecipes(byte[] bytes)
    {
        if (bytes.Length == 0 || JsonNode.Parse(bytes) is not JsonObject scene || scene["proceduralResources"] is not JsonArray { Count: > 0 } resources) return bytes;
        foreach (var resource in resources) resource!.AsObject().Remove(Recipe);
        return JsonSerializer.SerializeToUtf8Bytes(scene, Json);
    }

    internal static ParticleMaterialParameter[] DeclaredParameters(GraphSnapshot graph, Guid material)
    {
        var node = GroupBoundaryLowering.Lower(graph).Nodes.Single(n => n.Id == material);
        return ParticleMaterialBindings.Parameters(ProceduralResourceSchema.ReadEffective(node));
    }

    /// <summary>Refuses a material that reads a value which this CPU renderer's particles do not have: it was a silent 0 before.</summary>
    internal static void RequireValues(JsonObject scene, Guid material, GraphSnapshot graph, Guid renderer)
    {
        var recipe = scene["proceduralResources"]?.AsArray().FirstOrDefault(resource => resource?["nodeId"]?.GetValue<Guid>() == material)?[Recipe]?.Deserialize<ProceduralRecipe>(Json);
        if (recipe?.Operations.FirstOrDefault(op => op.Kind == 38 && op.Values[3] == ParticleMaterialCompilation.NoValue) is not { } missing) return;
        static GraphNodeSnapshot? Find(GraphSnapshot scope, Guid id) => scope.Nodes.FirstOrDefault(node => node.Id == id)
            ?? scope.Nodes.Select(node => node.ChildGraph is { } child ? Find(child, id) : null).FirstOrDefault(node => node is not null);
        throw new InvalidDataException($"'{Find(graph, renderer)?.Name ?? "Renderer"}': the material parameter '{missing.ParameterName}' has no link, and the CPU particle gives no value of that name and width. " +
            "Choose a value for it under Particle values → Material.");
    }

    internal static Guid Specialize(JsonObject scene, Guid material, Guid renderer, string? flow,
        IReadOnlyList<ParticleMaterialBinding> bindings, bool gpu = false, List<int>? customSlots = null,
        IReadOnlyList<ParticleMaterialCustomSource>? gpuSources = null, IReadOnlyList<ParticleMaterialParameter>? declaredParameters = null,
        IReadOnlyList<int>? modelSlots = null)
    {
        if (bindings.Count == 0) return material;
        var resources = scene["proceduralResources"]?.AsArray()
            ?? throw new InvalidDataException("Particle material links require a Procedural Material.");
        var source = resources.SingleOrDefault(r => r?["nodeId"]?.GetValue<Guid>() == material)
            ?? throw new InvalidDataException("Particle material definition is missing.");
        var clone = source.DeepClone().AsObject();
        var recipe = clone[Recipe]!.Deserialize<ProceduralRecipe>(Json)!;
        var ops = recipe.Operations.ToArray();
        var declarations = (declaredParameters ?? ParticleMaterialBindings.Parameters(recipe)).ToDictionary(p => p.Id);
        foreach (var binding in bindings)
        {
            if (!declarations.TryGetValue(binding.ParameterId, out var declaration))
                throw new InvalidDataException("A linked material parameter was removed. Clear its renderer link.");
            ParticleMaterialBindings.Channels(binding, declaration.Width, gpu);
        }
        // Keep authoring links for disconnected parameters; transfer only live reads.
        bindings = bindings.Where(b => ops.Any(op => op.Kind == 38 && op.Link == b.ParameterId)).ToArray();
        if (bindings.Count == 0) return material;
        if (gpu) bindings = bindings.Select(b => ParticleMaterialBindings.ResolveGpuSource(b, gpuSources ?? [])).ToArray();
        var channelsByParameter = bindings.ToDictionary(b => b.ParameterId, b =>
        {
            var declaration = ops.FirstOrDefault(op => op.Kind == 38 && op.Link == b.ParameterId)
                ?? throw new InvalidDataException("A linked material parameter was removed. Clear its renderer link.");
            return ParticleMaterialBindings.Channels(b, declaration.ParameterWidth, gpu);
        });
        // #337: a model's material reads the lanes its Render Graph fills (ModelParticleValues), a GPU ribbon's those of its points (GpuRibbonValues).
        var slotMap = modelSlots?.ToList() ?? Enumerable.Range(0, 16).ToList();
        var requested = channelsByParameter.Values.SelectMany(c => c).Where(c => c >= 8).Select(c => c - 8).Distinct().ToArray();
        var occupied = requested.Where(slot => slot < 16).ToHashSet();
        foreach (var op in ops.Where(op => op.Kind == 38 && op.Values[3] == 0 && !channelsByParameter.ContainsKey(op.Link)))
            for (var c = 0; c < op.ParameterWidth; ++c) occupied.Add((int)op.Values[0] * 4 + (int)op.Values[1] + c);
        foreach (var slot in requested.Where(slot => modelSlots is null && !gpu && slot >= 16))
        {
            var lane = Enumerable.Range(0, 16).FirstOrDefault(lane => !occupied.Contains(lane), -1);
            if (lane < 0) { lane = slotMap.Count; slotMap.Add(slot); }
            else slotMap[lane] = slot;
            occupied.Add(lane);
        }
        if (modelSlots is null && !gpu && requested.Any(slot => slot >= 16))
        {
            if (gpu || customSlots is null) throw new InvalidDataException("Custom slot remapping requires a CPU renderer.");
            customSlots.AddRange(slotMap);
        }
        foreach (var binding in bindings)
        {
            var declaration = ops.FirstOrDefault(op => op.Kind == 38 && op.Link == binding.ParameterId);
            if (declaration is null)
                throw new InvalidDataException("A linked material parameter was removed. Clear its renderer link.");
            var channels = channelsByParameter[binding.ParameterId].Select(channel => gpu && modelSlots is null || channel < 8 ? channel : 8 + slotMap.IndexOf(channel - 8)).ToArray();
            for (var i = 0; i < ops.Length; ++i)
            {
                if (ops[i].Kind != 38 || ops[i].Link != binding.ParameterId) continue;
                var values = new float[12];
                values[2] = declaration.ParameterWidth; values[3] = 1;
                for (var c = 0; c < channels.Length; ++c) values[4 + c] = channels[c];
                if (modelSlots is null && gpuSources?.SingleOrDefault(s => s.Attribute == binding.Attribute) is { } gpuSource) // a model and a ribbon get floats
                    for (var c = 0; c < channels.Length; ++c) values[8 + c] = gpuSource.ScalarKind;
                ops[i] = ops[i] with { Values = values };
            }
        }
        recipe = recipe with { Operations = ops };
        ProceduralResourceSchema.Validate(recipe, "ProceduralMaterial");
        var id = MaterialId(renderer, flow, material);
        clone["nodeId"] = JsonValue.Create(id);
        clone[Recipe] = JsonSerializer.SerializeToNode(recipe, Json);
        // The effective recipe already contains full default blocks. Retained
        // inputs may have scalar widths, so they cannot be treated as Vector4s.
        var node = new GraphNodeSnapshot(id, new("ProceduralMaterial"), "Material", 0, 0, "Material", GraphPortCategory.Parameter);
        // The rows of the wired values may move, because the program has other steps now.
        var inputs = clone["inputs"]!.AsArray().Select(input => input!.AsObject()).ToLookup(input => (string)input["id"]!);
        var program = PixelProgramCompiler.Compile("ProceduralMaterial", recipe, node, (stage, block) => inputs[ProceduralResourceSchema.Port(stage, block)]
            .SelectMany(input => input["lanes"]!.AsArray()).Select(lane => (int)lane!).Where(lane => lane >= 0).Aggregate(0u, (bits, lane) => bits | 1u << lane));
        clone["definition"] = Convert.ToBase64String(program.Encode("ProceduralMaterial", recipe));
        clone["inputs"] = new JsonArray([.. program.Bindings.Select(binding =>
        {
            var input = inputs[binding.Port].First().DeepClone().AsObject();
            input["row"] = binding.Row;
            input["lanes"] = JsonSerializer.SerializeToNode(binding.Lanes, Json);
            return input;
        })]);
        if (resources.Count >= 64) throw new InvalidDataException("Renderer material links exceed the 64 procedural resources per scope limit.");
        resources.Add(clone);
        return id;
    }

    internal static byte[] ApplyGpu(byte[] bytes, GraphSnapshot graph)
    {
        var flat = GroupBoundaryLowering.Lower(graph);
        var scene = JsonNode.Parse(bytes)!.AsObject();
        var nodes = flat.Nodes.ToDictionary(n => n.Id);
        var incoming = flat.Connections.ToLookup(e => e.TargetNodeId);
        var changed = false;
        foreach (var node in nodes.Values.Where(n => GpuParticleEditorService.IsGpu(n.Kind)))
        {
            var state = GpuParticleEditorService.ReadState(node);
            foreach (var flow in state.Program.Flow.Where(f => f.Kind == LiberaFx.Converter.Gpu.FlowKind.RenderSprite))
            {
                // #181: the links and the Procedural Material live on this renderer's card and its own Material pin.
                GpuRenderGraph.RejectProjectRenderers(node.ChildGraph, node.Id);
                var child = GpuRenderGraph.Synchronize(node.ChildGraph, state, node.Id);
                var renderer = GpuRenderGraph.Renderer(child, flow.Id);
                if (renderer is null) continue;
                var bindings = ParticleMaterialBindings.Read(renderer.Parameters);
                if (state.RendererSettings.GetValueOrDefault(flow.Id)?.Renderer is GpuSpriteRenderer.Metaball or GpuSpriteRenderer.Decal)
                {
                    if (bindings.Count == 0) continue;
                    throw new InvalidDataException(state.RendererSettings[flow.Id].Renderer == GpuSpriteRenderer.Metaball
                        ? CpuParticleCompilation.MetaballMaterialLinksUnsupported : DecalRenderer.MaterialLinksUnsupported);
                }
                var pin = RendererInputs.OuterPin(child, renderer.Id, RendererInputs.MaterialPort);
                var material = pin is null ? null : ProceduralProgramBindings.Source(node, pin, "ProceduralMaterial", nodes,
                    incoming, new Dictionary<Guid, IReadOnlyList<Guid>>());
                if (material is null)
                {
                    if (bindings.Count == 0) continue;
                    throw new InvalidDataException("Particle material links require a Procedural Material.");
                }
                var materialNode = nodes[material.Value];
                var recipe = ProceduralResourceSchema.ReadEffective(materialNode);
                var sources = ParticleMaterialBindings.GpuSources(state.Program);
                var pixels = ProceduralPixelCompilation.Compile(recipe);
                bindings = ParticleMaterialBindings.GpuLinks(renderer.Name, pixels, bindings, sources);
                if (bindings.Count == 0) continue;
                // #337, #225: the same lanes as the renderer's Render Graph fills (GpuProgramDelivery).
                var slots = state.RendererSettings.GetValueOrDefault(flow.Id)?.Renderer == GpuSpriteRenderer.Model
                    ? ModelParticleValues.Prepare(renderer, pixels, bindings, sources).Slots : null;
                Specialize(scene, material.Value, node.Id, flow.Id, bindings, gpu: true,
                    gpuSources: sources, declaredParameters: ParticleMaterialBindings.Parameters(recipe), modelSlots: slots);
                changed = true;
            }
        }
        return changed ? JsonSerializer.SerializeToUtf8Bytes(scene, Json) : bytes;
    }
}
