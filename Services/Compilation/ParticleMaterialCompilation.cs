using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

/// <summary>One deterministic lane layout across the effect, including shared material producers.</summary>
internal static class ParticleMaterialCompilation
{
    internal static int WriterWidth(GraphNodeKind kind) => CpuParticleSchema.Name(kind) switch
    {
        "CpuParticleSetMaterialScalar" => 1,
        "CpuParticleSetMaterialVector2" => 2,
        "CpuParticleSetMaterialVector3" => 3,
        "CpuParticleSetMaterialVector4" => 4,
        _ => 0
    };

    internal static GraphSnapshot Bind(GraphSnapshot graph)
    {
        var widths = new SortedDictionary<string, int>(StringComparer.Ordinal);
        var writtenNames = new HashSet<string>(StringComparer.Ordinal);
        var reads = new List<(string Name, int Width)>();
        var numericSlots = 0;
        void Declare(string? name, int width)
        {
            if (string.IsNullOrWhiteSpace(name) || name != name.Trim() || name.Length > 64 || width is < 1 or > 4)
            {
                throw new InvalidDataException("Particle material parameter needs a name (1–64 characters) and width 1–4.");
            }
            if (widths.TryGetValue(name, out var previous) && previous != width)
            {
                throw new InvalidDataException($"Particle material parameter '{name}' has conflicting widths.");
            }
            widths[name] = width;
        }
        void Collect(GraphSnapshot scope)
        {
            foreach (var node in scope.Nodes)
            {
                if (WriterWidth(node.Kind) is > 0 and var width)
                {
                    var name = node.Parameters?.FirstOrDefault(p => p.Id == "parameterName")?.Value.GetString() ?? "Parameter";
                    Declare(name, width);
                    writtenNames.Add(name);
                }
                if (CpuParticleSchema.Name(node.Kind) is "CpuParticleCustomRead" or "CpuParticleCustomWrite")
                {
                    if (scope.Connections.Any(e => e.TargetNodeId == node.Id && e.TargetPortId == "slot"))
                    {
                        // An arbitrary runtime slot could overwrite the named layout.
                        numericSlots = 17;
                    }
                    else
                    {
                        var slot = node.Parameters?.FirstOrDefault(p => p.Id == "slot")?.Value.GetInt32() ?? 0;
                        numericSlots = Math.Max(numericSlots, checked(slot + 1));
                    }
                }
                if (CpuParticleSchema.Name(node.Kind) is "CpuParticleAttributesInput" or "CpuParticleAttributesOutput" or "CpuParticleReadById")
                {
                    var count = node.Parameters?.FirstOrDefault(p => p.Id == "customCount")?.Value.GetInt32() ?? 0;
                    numericSlots = Math.Max(numericSlots, count);
                }
                if (ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial")
                {
                    var recipe = ProceduralResourceSchema.ReadEffective(GraphNodeDefinition.Find(node.Kind)!, node.Parameters);
                    foreach (var op in recipe.Operations.Where(op => op.Kind == 38))
                    {
                        reads.Add((op.ParameterName!, op.ParameterWidth));
                    }
                }
                if (node.ChildGraph is { } child)
                {
                    Collect(child);
                }
            }
        }
        Collect(graph);
        foreach (var (name, width) in reads)
            if (writtenNames.Contains(name)) Declare(name, width);
        if (widths.Count == 0 && reads.Count == 0)
        {
            return graph;
        }
        var occupied = new bool[16];
        Array.Fill(occupied, true, 0, Math.Min(16, numericSlots));
        var offsets = new Dictionary<string, int>(StringComparer.Ordinal);
        foreach (var (name, width) in widths)
        {
            // Explicit renderer links read raw attributes directly. Unwritten
            // named values are zero and do not consume particle storage.
            if (!writtenNames.Contains(name)) continue;
            var offset = -1;
            for (var i = 0; i + width <= 16; ++i)
            {
                if (i / 4 == (i + width - 1) / 4 && Enumerable.Range(i, width).All(c => !occupied[c]))
                {
                    offset = i;
                    break;
                }
            }
            if (offset < 0)
            {
                throw new InvalidDataException("Particle material attributes exceed four Vector4 blocks, or overlap dynamic custom slots.");
            }
            Array.Fill(occupied, true, offset, width);
            offsets.Add(name, offset);
        }
        Guid SubId(Guid id, string role) => new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.ParticleMaterial.v1:{id:D}:{role}")).AsSpan(0, 16), true);
        NodeParameterSnapshot Param(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));
        GraphSnapshot Rewrite(GraphSnapshot scope)
        {
            var nodes = new List<GraphNodeSnapshot>();
            var edges = scope.Connections.ToList();
            foreach (var original in scope.Nodes)
            {
                var node = original.ChildGraph is { } child ? original with { ChildGraph = Rewrite(child) } : original;
                if (ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial")
                {
                    var recipe = ProceduralResourceSchema.ReadEffective(GraphNodeDefinition.Find(node.Kind)!, node.Parameters);
                    recipe = recipe with { Operations = recipe.Operations.Select(op =>
                    {
                        if (op.Kind != 38)
                        {
                            return op;
                        }
                        var values = (float[])op.Values.Clone();
                        values[2] = op.ParameterWidth;
                        if (offsets.TryGetValue(op.ParameterName!, out var offset))
                        {
                            values[0] = offset / 4; values[1] = offset % 4; values[3] = 0;
                        }
                        else values[3] = 2;
                        return op with { Values = values };
                    }).ToArray() };
                    var parameters = (node.Parameters ?? []).Where(p => p.Id != "proceduralState" &&
                        !recipe.Operations.Where(op => op.Kind == 38).Any(op => p.Id == ProceduralResourceSchema.Port(op.Id, 0))).ToList();
                    parameters.Add(Param("proceduralState", "proceduralState", ProceduralResourceSchema.Encode(recipe)));
                    node = node with { Parameters = parameters };
                }
                var width = WriterWidth(node.Kind);
                if (width == 0)
                {
                    nodes.Add(node);
                    continue;
                }
                var name = node.Parameters?.FirstOrDefault(p => p.Id == "parameterName")?.Value.GetString() ?? "Parameter";
                var offset = offsets[name];
                var valueEdge = edges.SingleOrDefault(e => e.TargetNodeId == node.Id && e.TargetPortId == "value");
                var defaults = node.Parameters?.FirstOrDefault(p => p.Id == "value")?.Value;
                var writers = Enumerable.Range(0, width).Select(c => SubId(node.Id, "lane" + c)).ToArray();
                var breakId = SubId(node.Id, "break");
                if (width > 1 && valueEdge is not null)
                {
                    var definition = GraphNodeDefinition.Find(new("BreakVector" + width))!;
                    nodes.Add(new(breakId, definition.Kind, definition.Name, node.X, node.Y, definition.PortType, definition.PortCategory));
                    edges.Add(valueEdge with { TargetNodeId = breakId, TargetPortId = "a" });
                }
                for (var lane = 0; lane < width; ++lane)
                {
                    var value = defaults is null ? 0d : width == 1 ? defaults.Value.GetDouble() : defaults.Value[lane].GetDouble();
                    var definition = GraphNodeDefinition.Find(new("CpuParticleCustomWrite"))!;
                    nodes.Add(new(writers[lane], definition.Kind, node.Name, node.X, node.Y, "Signal", GraphPortCategory.Signal,
                        Parameters: [Param("slot", "int", offset + lane), Param("value", "float", value)]));
                    if (valueEdge is not null)
                    {
                        edges.Add(width == 1 ? valueEdge with { TargetNodeId = writers[lane] } :
                            new(breakId, writers[lane], "value", new[] { "x", "y", "z", "w" }[lane]));
                    }
                    if (lane > 0)
                    {
                        edges.Add(new(writers[lane - 1], writers[lane], "signal", "then"));
                    }
                }
                edges = edges.Where(e => !(e.TargetNodeId == node.Id && e.TargetPortId == "value")).Select(e => e with
                {
                    TargetNodeId = e.TargetNodeId == node.Id ? writers[0] : e.TargetNodeId,
                    SourceNodeId = e.SourceNodeId == node.Id ? writers[^1] : e.SourceNodeId
                }).ToList();
            }
            return scope with { Nodes = nodes, Connections = edges };
        }
        return Rewrite(graph);
    }
}
