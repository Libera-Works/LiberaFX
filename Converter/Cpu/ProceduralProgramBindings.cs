using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

/// <summary>Resources are scoped package metadata; only continuous inputs enter the numeric program.</summary>
internal static class ProceduralProgramBindings
{
    internal static Guid? Source(GraphNodeSnapshot consumer, string port, string expected,
        IReadOnlyDictionary<Guid, GraphNodeSnapshot> nodes, ILookup<Guid, GraphConnectionSnapshot> incoming,
        IReadOnlyDictionary<Guid, IReadOnlyList<Guid>> scopes)
    {
        var edges = incoming[consumer.Id].Where(e => e.TargetPortId == port).ToArray();
        if (edges.Length == 0) return null;
        if (edges.Length == 1 && nodes.TryGetValue(edges[0].SourceNodeId, out var engineSource) &&
            (expected == "ProceduralMaterial" && GraphNodeDefinition.Find(engineSource.Kind)?.TypeName == "EngineMaterial" ||
             expected == "ProceduralModel" && GraphNodeDefinition.Find(engineSource.Kind)?.TypeName == "EngineModel") &&
            edges[0].SourcePortId == "value" &&
            (scopes.GetValueOrDefault(consumer.Id) ?? []).SequenceEqual(scopes.GetValueOrDefault(engineSource.Id) ?? []))
        {
            return null;
        }
        if (edges.Length != 1 || !nodes.TryGetValue(edges[0].SourceNodeId, out var source) ||
            ProceduralResourceSchema.Name(source.Kind) != expected && !(expected == "ProceduralModel" && VertexAnimationPins.Is(source.Kind)) &&
            !(expected == "ProceduralTexture" && EngineTextureWiring.IsEngineTexture(source.Kind)) || edges[0].SourcePortId != "value" ||
            !(scopes.GetValueOrDefault(consumer.Id) ?? []).SequenceEqual(scopes.GetValueOrDefault(source.Id) ?? []))
        {
            throw new InvalidDataException($"Procedural input '{port}' requires one {expected} output in the same instance scope.");
        }
        return source.Id;
    }

    internal static object[] Resources(IReadOnlyDictionary<Guid, GraphNodeSnapshot> nodes,
        ILookup<Guid, GraphConnectionSnapshot> incoming, IReadOnlyDictionary<Guid, IReadOnlyList<Guid>> scopes, IRenderResourceBindingContext? resources)
    {
        var result = new List<object>();
        ProceduralRecipe Recipe(GraphNodeSnapshot node)
        {
            var r = ProceduralResourceSchema.ReadEffective(node);
            return ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel" ? r : ProceduralPixelCompilation.Compile(r);
        }
        var fluids = new Lazy<Dictionary<(Guid Material, int Slot), FluidPicture>>(() => FluidPicture.Of(nodes, incoming, scopes));
        IReadOnlyList<ProceduralPixelCompilation.ReadTexture> Textures(GraphNodeSnapshot material, ProceduralRecipe recipe) =>
            ProceduralPixelCompilation.Textures(recipe, slot => fluids.Value.TryGetValue((material.Id, slot), out var fluid) ? (fluid.Producer, fluid.Delivered)
                : (Source(material, "texture" + slot, "ProceduralTexture", nodes, incoming, scopes), null));
        var used = new HashSet<Guid>();
        foreach (var draw in nodes.Values.Where(n =>
            RibbonRendererCompiler.IsNode(n.Kind) ||
            CpuParticleSchema.IsContainer(n.Kind) ||
            GpuParticleEditorService.IsGpu(n.Kind)))
        {
            var materials = new List<Guid>();
            // #181: a Ribbon card's own Material pin (lifted to its scope), or a particle's renderer input pins.
            if (RibbonRendererCompiler.IsNode(draw.Kind) &&
                Source(draw, RendererInputs.MaterialPort, "ProceduralMaterial", nodes, incoming, scopes) is { } ribbonMatId)
                materials.Add(ribbonMatId);
            if (!RibbonRendererCompiler.IsNode(draw.Kind) && draw.ChildGraph is { } cpuChild)
            {
                foreach (var inputMat in cpuChild.Nodes.Where(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleInputMaterial"))
                {
                    if (Source(draw, CpuParticleSchema.PortId(inputMat.Id), "ProceduralMaterial", nodes, incoming, scopes) is { } matId)
                        materials.Add(matId);
                }
                // A model renderer's Model pin may carry a Procedural Model.
                foreach (var inputModel in cpuChild.Nodes.Where(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleInputModel"))
                {
                    if (Source(draw, CpuParticleSchema.PortId(inputModel.Id), "ProceduralModel", nodes, incoming, scopes) is { } inputModelId)
                        used.Add(inputModelId);
                }
            }
            foreach (var materialId in materials)
            {
                used.Add(materialId);
                foreach (var texture in Textures(nodes[materialId], Recipe(nodes[materialId])))
                    if (texture is { Producer: { } textureId, Output: null }) used.Add(textureId);
            }
        }
        // The steps of repeated pictures (#542) take seconds, so those of all textures run side by side, before their turn.
        PixelProgramCompiler.Prepare([.. nodes.Values.Where(node => used.Contains(node.Id) && ProceduralResourceSchema.Name(node.Kind) == "ProceduralTexture").Select(node => (node, recipe: Recipe(node)))
            .Where(texture => texture.recipe.Repeat is not null)], incoming);
        foreach (var node in nodes.Values.Where(n => used.Contains(n.Id)))
        {
            if (result.Count >= 64) throw new InvalidDataException("A scope supports at most 64 procedural resources." + LimitRegistry.Cite("procedural-resources"));
            if (VertexAnimationPins.Is(node.Kind))
            {
                // #351: the package keeps the frames once, in its library block (SpawnableGroupPackageBinary).
                result.Add(new { nodeId = node.Id, kind = VertexAnimationPins.NodeType, name = Short(node.Name), animationFrames = new { base64 = VertexAnimationPins.Frames(node) } });
                continue;
            }
            if (EngineTextureWiring.IsEngineTexture(node.Kind))
            {
                result.Add(new { nodeId = node.Id, kind = EngineTextureWiring.Kind, name = Short(node.Name), path = EngineTextureWiring.Path(node, scopes.GetValueOrDefault(node.Id) ?? [], resources) });
                continue;
            }
            var kind = ProceduralResourceSchema.Name(node.Kind)!;
            var recipe = Recipe(node);
            var effective = ProceduralResourceSchema.EffectiveBlocks(node);
            var read = kind == "ProceduralMaterial" ? Textures(node, recipe) : [];
            if (read.FirstOrDefault(texture => texture.Producer is null) is { } unwired)
                throw new InvalidDataException($"Procedural Material '{node.Name}' ({node.Id}) samples texture {unwired.Slot}, but no Procedural Texture or Engine Texture is wired to its pin texture{unwired.Slot}, and no Fluid 2D shows its picture there.");
            if (read.Count > ProceduralResourceSchema.MaximumTextures)
            {
                var extra = read[ProceduralResourceSchema.MaximumTextures];
                throw new InvalidDataException($"Procedural Material '{node.Name}' reads {read.Count} different textures, and a material can read {ProceduralResourceSchema.MaximumTextures}. " +
                    $"The first one too many is '{nodes[extra.Producer!.Value].Name}' on its pin texture{extra.Slot}." + LimitRegistry.Cite("material-textures"));
            }
            if (read.Any(texture => texture.Output is not null)) recipe = FluidPicture.Mark(node, recipe, fluids.Value);
            recipe = ProceduralPixelCompilation.WithEngineSlots(EngineTextureWiring.Mark(recipe, read, nodes), read);
            var program = kind == "ProceduralModel" ? null : PixelProgramCompiler.Compile(kind, recipe, node, incoming);
            var inputs = ResourceInputs(node, program, recipe, effective, nodes, incoming);
            var textures = read.Select((texture, slot) => texture.Output is null ? new { slot, producerNodeId = texture.Producer } : (object)new { slot, producerNodeId = texture.Producer, outputId = texture.Output }).ToArray();
            var definition = Convert.ToBase64String(program?.Encode(kind, recipe) ?? ProceduralDefinitionWriter.EncodeModel(recipe, node, incoming));
            var pointSets = kind == "ProceduralModel" ? PointSets(recipe) : [];
            // #357: an import names the asset of a texture or material after its node.
            result.Add(pointSets.Length == 0 && kind == "ProceduralModel" ? new { nodeId = node.Id, kind, recipe, inputs, textures, definition }
                : pointSets.Length == 0 ? new { nodeId = node.Id, kind, name = Short(node.Name), recipe, inputs, textures, definition }
                : new { nodeId = node.Id, kind, name = Short(node.Name), recipe, inputs, textures, definition, pointSets });
        }
        return result.ToArray();
    }

    // The Point Sets a model reads, in the order of their slots in the packet: the runtime hands them over.
    private static object[] PointSets(ProceduralRecipe recipe) =>
        [.. ProceduralGeometryGraph.PointSetRows(ProceduralGeometryGraph.Rows(recipe)).Select(row => row.PointSetIndex >= 0
            ? (object)new { index = row.PointSetIndex, name = Short(row.PointSet!) }
            : throw new InvalidDataException($"'{row.Name}' reads the Point Set '{row.PointSet}', which this effect does not have."))];

    // Names for messages and for the assets that an import makes.
    private static string Short(string name) => name.Length <= 200 ? name : name[..(char.IsHighSurrogate(name[199]) ? 199 : 200)];

    private static object[] ResourceInputs(GraphNodeSnapshot node, PixelProgram? program, ProceduralRecipe recipe,
        GraphNodeDefinition effective, IReadOnlyDictionary<Guid, GraphNodeSnapshot> nodes, ILookup<Guid, GraphConnectionSnapshot> incoming)
    {
        var active = Inputs(node, effective, nodes, incoming).ToDictionary(item => item.Id, StringComparer.Ordinal);
        var result = new List<object>();
        // Only what is connected: the packet holds every other number.
        if (program is null)
        {
            // A row of the graph is a step of the plan.
            var rows = ProceduralGeometryGraph.Rows(recipe);
            for (var step = 0; step < rows.Count; step++)
            {
                if (rows[step].Pins is not { } modifier) continue;
                for (var block = 0; block < 4; block++)
                {
                    if (active.GetValueOrDefault(ProceduralResourceSchema.Port(modifier.Id, block)) is { SourceNodeId: not null } input)
                        result.Add(new { input.Id, Step = step, Block = block, input.Width, input.SourceNodeId, input.SourceComponent, input.Defaults });
                }
            }
            // After the last step: what the rules of its cards read from outside (GeometryRules).
            for (var block = 0; block < (GeometryRules.Of(node.Parameters)?.OuterBlocks ?? 0); block++)
            {
                var input = active[GeometryRules.OuterPort(block)];
                result.Add(new { input.Id, Step = rows.Count + block / 4, Block = block % 4, input.Width, input.SourceNodeId, input.SourceComponent, input.Defaults });
            }
        }
        else
        {
            // A program writes them to constant rows: "lanes" has the component for each lane of the row, or -1.
            foreach (var binding in program.Bindings)
            {
                var input = active[binding.Port];
                result.Add(new { input.Id, input.Width, input.SourceNodeId, input.SourceComponent, input.Defaults, binding.Row, binding.Lanes });
            }
        }
        return result.ToArray();
    }

    internal sealed record Input(string Id, int Width, Guid? SourceNodeId, int SourceComponent, double[] Defaults);

    internal static Input[] Inputs(GraphNodeSnapshot node, GraphNodeDefinition definition,
        IReadOnlyDictionary<Guid, GraphNodeSnapshot> nodes, ILookup<Guid, GraphConnectionSnapshot> incoming)
    {
        var inputs = new List<Input>();
        foreach (var port in definition.InputPorts ?? [])
        {
            var width = port.PortType switch { "Float" => 1, "FloatX2" => 2, "FloatX3" => 3, "FloatX4" or "Color" => 4, _ => 0 };
            if (width == 0) continue;
            var parameter = definition.Parameters.Single(p => p.Id == port.Id);
            var value = node.Parameters?.FirstOrDefault(p => p.Id == port.Id)?.Value ?? parameter.DefaultValue;
            if (!NodeParameter.IsValidValue(parameter.Type, value))
                throw new InvalidDataException("Invalid procedural input default.");
            var defaults = value.ValueKind == JsonValueKind.Number
                ? [value.GetDouble()]
                : value.EnumerateArray().Take(width).Select(v => v.GetDouble()).ToArray();
            var edges = incoming[node.Id].Where(e => e.TargetPortId == port.Id).ToArray();
            if (edges.Length > 1) throw new InvalidDataException("Multiple procedural input sources.");
            Guid? sourceNodeId = null;
            var sourceComponent = 0;
            if (edges.Length == 1)
            {
                if (!nodes.TryGetValue(edges[0].SourceNodeId, out var source) ||
                    ProceduralResourceSchema.IsMetadata(source.Kind) || RenderProgramBindings.IsRenderNode(source.Kind))
                    throw new InvalidDataException("Procedural continuous values require numeric sources.");
                sourceNodeId = source.Id;
                var sourceDefinition = GraphNodeDefinition.All.Single(d => d.Kind == source.Kind);
                if (sourceDefinition.TypeName.StartsWith("BreakVector", StringComparison.Ordinal))
                {
                    sourceComponent = sourceDefinition.OutputPorts!.ToList().FindIndex(p => p.Id == edges[0].SourcePortId);
                    if (sourceComponent < 0) throw new InvalidDataException("Invalid procedural source component.");
                }
            }
            inputs.Add(new(port.Id, width, sourceNodeId, sourceComponent, defaults));
        }
        return inputs.ToArray();
    }
}
