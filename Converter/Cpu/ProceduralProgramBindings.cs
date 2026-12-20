using System.Text.Json;
using LiberaFx.Models.Graph;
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
            ProceduralResourceSchema.Name(source.Kind) != expected || edges[0].SourcePortId != "value" ||
            !(scopes.GetValueOrDefault(consumer.Id) ?? []).SequenceEqual(scopes.GetValueOrDefault(source.Id) ?? []))
        {
            throw new InvalidDataException($"Procedural input '{port}' requires one {expected} output in the same instance scope.");
        }
        return source.Id;
    }

    internal static object[] Resources(IReadOnlyDictionary<Guid, GraphNodeSnapshot> nodes,
        ILookup<Guid, GraphConnectionSnapshot> incoming, IReadOnlyDictionary<Guid, IReadOnlyList<Guid>> scopes)
    {
        var result = new List<object>();
        ProceduralRecipe Recipe(GraphNodeSnapshot node)
        {
            var r = ProceduralResourceSchema.ReadEffective(node);
            return ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel" ? r : ProceduralPixelCompilation.Compile(r);
        }
        var used = new HashSet<Guid>();
        foreach (var draw in nodes.Values.Where(n =>
            RibbonRendererCompiler.IsNode(n.Kind) ||
            CpuParticleSchema.IsContainer(n.Kind) ||
            GpuParticleEditorService.IsGpu(n.Kind)))
        {
            var directTexture = Source(draw, "proceduralTexture", "ProceduralTexture", nodes, incoming, scopes);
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
            if (directTexture is { } directTextureId) used.Add(directTextureId);
            foreach (var materialId in materials)
            {
                used.Add(materialId);
                foreach (var slot in ProceduralPixelCompilation.TextureSlots(nodes[materialId], Recipe(nodes[materialId]), incoming))
                {
                    var texture = Source(nodes[materialId], "texture" + slot, "ProceduralTexture", nodes, incoming, scopes);
                    if (texture is { } textureId) used.Add(textureId);
                }
            }
        }
        foreach (var node in nodes.Values.Where(n => used.Contains(n.Id)))
        {
            if (result.Count >= 64) throw new InvalidDataException("A scope supports at most 64 procedural resources." + LimitRegistry.Cite("procedural-resources"));
            var kind = ProceduralResourceSchema.Name(node.Kind)!;
            var recipe = Recipe(node);
            var effective = ProceduralResourceSchema.EffectiveBlocks(node);
            var inputs = ResourceInputs(node, kind, recipe, effective, nodes, incoming);
            var slots = ProceduralPixelCompilation.TextureSlots(node, recipe, incoming);
            var textures = kind == "ProceduralMaterial" ? slots.Order().Select(slot => new
            {
                slot, producerNodeId = Source(node, "texture" + slot, "ProceduralTexture", nodes, incoming, scopes)
            }).Where(t => t.producerNodeId is not null).ToArray() : [];
            if (kind == "ProceduralMaterial" && recipe.Operations.Any(op => ProceduralResourceSchema.SamplesTexture(op.Kind) &&
                !textures.Any(t => t.slot == (int)op.Values[0])))
            {
                throw new InvalidDataException("Procedural Material samples an unconnected texture slot.");
            }
            var definition = ProceduralDefinitionWriter.Encode(kind, recipe, node, incoming);
            var pointSets = kind == "ProceduralModel" ? PointSets(recipe) : [];
            result.Add(pointSets.Length == 0 ? new { nodeId = node.Id, kind, recipe, inputs, textures, definition }
                : new { nodeId = node.Id, kind, name = Short(node.Name), recipe, inputs, textures, definition, pointSets });
        }
        return result.ToArray();
    }

    // The Point Sets a model copies to, in the order of their slots in the packet: the runtime hands over their points.
    private static object[] PointSets(ProceduralRecipe recipe) =>
        [.. ProceduralGeometryGraph.PointSetRows(ProceduralGeometryGraph.Rows(recipe)).Select(row => row.Copies!.PointSetIndex >= 0
            ? (object)new { index = row.Copies.PointSetIndex, name = Short(row.Copies.PointSet!) }
            : throw new InvalidDataException($"'{row.Name}' reads the Point Set '{row.Copies.PointSet}', which this effect does not have."))];

    // Names for messages.
    private static string Short(string name) => name.Length <= 200 ? name : name[..(char.IsHighSurrogate(name[199]) ? 199 : 200)];

    private static object[] ResourceInputs(GraphNodeSnapshot node, string kind, ProceduralRecipe recipe,
        GraphNodeDefinition effective, IReadOnlyDictionary<Guid, GraphNodeSnapshot> nodes, ILookup<Guid, GraphConnectionSnapshot> incoming)
    {
        var active = Inputs(node, effective, nodes, incoming).ToDictionary(item => item.Id, StringComparer.Ordinal);
        var result = new List<object>();
        if (kind == "ProceduralModel")
        {
            // Only what is connected: the packet holds every other number. A row of the graph is a step of the plan.
            var rows = ProceduralGeometryGraph.Rows(recipe);
            for (var step = 0; step < rows.Count; step++)
            {
                if (rows[step].Modifier is not { } modifier) continue;
                for (var block = 0; block < 4; block++)
                {
                    if (active.GetValueOrDefault(ProceduralResourceSchema.Port(modifier.Id, block)) is { SourceNodeId: not null } input)
                        result.Add(new { input.Id, Step = step, Block = block, input.Width, input.SourceNodeId, input.SourceComponent, input.Defaults });
                }
            }
        }
        else
        {
            foreach (var op in recipe.Operations)
            {
                for (var block = 0; block < 3; block++)
                {
                    var id = ProceduralResourceSchema.Port(op.Id, block);
                    if (active.TryGetValue(id, out var existing))
                        result.Add(existing);
                    else
                        result.Add(DummyInput(id, op.Values, block));
                }
            }
        }
        return result.ToArray();
    }

    private static object DummyInput(string id, float[] values, int block)
    {
        var offset = block * 4;
        var defaults = new double[4];
        for (var c = 0; c < 4 && offset + c < values.Length; c++)
            defaults[c] = values[offset + c];
        return new { id, width = 4, sourceNodeId = (Guid?)null, sourceComponent = 0, defaults, materialParameter = (object?)null };
    }

    internal sealed record Input(string Id, int Width, Guid? SourceNodeId, int SourceComponent, double[] Defaults, object? MaterialParameter);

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
            inputs.Add(new(port.Id, width, sourceNodeId, sourceComponent, defaults, null));
        }
        return inputs.ToArray();
    }
}
