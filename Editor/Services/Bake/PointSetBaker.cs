using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Bake;

/// <summary>
/// #110 Point Set freeze (docs/design/bake.md §2.1): runs the effect headless to time 0, reads a Point Set Output's
/// built set back (positions, normals, colours after Point Attributes, uv0, primitives) and writes a Point Set LFBK.
/// With Use Frozen on, the package carries that data instead of the live source.
/// </summary>
public static class PointSetBaker
{
    public static byte[] Freeze(GraphSnapshot root, GraphNodeSnapshot output, string nativeLibrary)
    {
        var name = Name(output);
        // The live set: this output compiles from its source even if Use Frozen is on.
        var live = WithParameters(root, output.Id, Thawed(output));
        var lowered = LiberaFx.Converter.Cpu.RunsOnLowering.InEditor(live); // #562: which particles run on the GPU
        var table = PointSetTable.Extract(lowered);
        var index = -1;
        for (var i = 0; i < table.Sets.Count; i++) if (table.Sets[i].Name == name) index = i;
        if (index < 0) throw new InvalidDataException($"Point Set '{name}' is not in the effect's Point Sets.");
        var set = table.Sets[index];
        if (set.Curve is not null || set.CurveSlot is not null)
            throw new InvalidDataException($"Point Set '{name}' is a curve: curves stay live (they are already cheap).");
        if (FromEngine(table, index))
            throw new InvalidDataException($"Point Set '{name}' comes from the engine, which the editor cannot read while baking. Freeze a Procedural Model, Particle Points or Topology Points.");
        // #140: GPU particles run in the engine; the editor's native host has no GPU to read them from.
        if (set.Spray is not null)
            throw new InvalidDataException($"Point Set '{name}' holds the {set.Spray.What} of a fluid, which runs only in the engine. Freeze a Procedural Model, or Particle Points / Topology Points of CPU particles.");
        if (set.TopologyRoute is { Gpu: true } || set.ParticleSystem is { } system &&
            WorldFieldTable.ScopeParticleSystems(lowered).Any(node => node.Name == system && LiberaFx.Services.Gpu.GpuPointSetSources.IsGpuSystem(node)))
            throw new InvalidDataException($"Point Set '{name}' comes from GPU particles, which run only in the engine. Freeze a Procedural Model, or Particle Points / Topology Points of CPU particles.");
        var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(live));
        using var native = new BakeHost(nativeLibrary);
        var host = native.Create(package);
        try
        {
            native.RunTo(host, 0);
            var (points, primitive, indices) = native.FreezePointSet(host, (uint)index, name);
            if (points.Length == 0)
                throw new InvalidDataException($"Point Set '{name}' has no points at time 0, so there is nothing to freeze.");
            var low = new double[] { double.PositiveInfinity, double.PositiveInfinity, double.PositiveInfinity };
            var high = new double[] { double.NegativeInfinity, double.NegativeInfinity, double.NegativeInfinity };
            for (var i = 0; i < points.Length; i += BakeFile.PointChannels)
                for (var k = 0; k < 3; k++)
                {
                    low[k] = Math.Min(low[k], points[i + k]);
                    high[k] = Math.Max(high[k], points[i + k]);
                }
            var size = new[] { high[0] - low[0], high[1] - low[1], high[2] - low[2] };
            return BakeFile.WritePoints(low, size, BakeFile.SourceHash(SourceDescription(root, output)), points, primitive, indices);
        }
        finally { native.Release(host); }
    }

    // The engine gives its points, or those that its Procedural Model reads (#192; the table has no circles).
    private static bool FromEngine(PointSetTable table, int index) => table.Sets[index] is var set &&
        (set.EngineMesh is not null || set.PointSlot is not null || set.CurveSlot is not null || set.Shared is not null || set.ModelReads.Any(read => FromEngine(table, read)));

    /// <summary>What a freeze depends on: the Attribute graph without any output's frozen data, and the output's name.</summary>
    public static string SourceDescription(GraphSnapshot root, GraphNodeSnapshot output)
    {
        var graph = GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph;
        var nodes = (graph?.Nodes ?? []).Select(node => new
        {
            node.Id,
            Kind = node.Kind.Value,
            Parameters = (node.Parameters ?? []).Where(item => item.Id is not ("useFrozen" or "frozenData"))
                .Select(item => new { item.Id, Value = item.Value.GetRawText() })
        });
        var wires = (graph?.Connections ?? []).Select(edge => new { edge.SourceNodeId, edge.SourcePortId, edge.TargetNodeId, edge.TargetPortId });
        return JsonSerializer.Serialize(new { Output = output.Id, Name = Name(output), Nodes = nodes, Wires = wires });
    }

    public static byte[]? FrozenBytes(GraphNodeSnapshot output) =>
        Parameter(output, "frozenData") is { Length: > 0 } text ? Convert.FromBase64String(text) : null;

    public static bool IsStale(GraphSnapshot root, GraphNodeSnapshot output)
    {
        if (FrozenBytes(output) is not { } bytes) return false;
        try { return !BakeFile.Read(bytes).Header.SourceHash.AsSpan().SequenceEqual(BakeFile.SourceHash(SourceDescription(root, output))); }
        catch (InvalidDataException) { return true; }
    }

    /// <summary>The output's parameters after a freeze (Use Frozen on) or after clearing one (bytes null: Use Frozen off).</summary>
    public static IReadOnlyList<NodeParameterSnapshot> FrozenParameters(GraphNodeSnapshot output, byte[]? bytes) =>
        (output.Parameters ?? []).Where(item => item.Id is not ("frozenData" or "useFrozen"))
        .Append(new NodeParameterSnapshot("frozenData", NodeParameter.BakedDataType, JsonSerializer.SerializeToElement(bytes is null ? "" : Convert.ToBase64String(bytes))))
        .Append(new NodeParameterSnapshot("useFrozen", "bool", JsonSerializer.SerializeToElement(bytes is not null))).ToArray();

    private static IReadOnlyList<NodeParameterSnapshot> Thawed(GraphNodeSnapshot output) =>
        (output.Parameters ?? []).Where(item => item.Id != "useFrozen")
        .Append(new NodeParameterSnapshot("useFrozen", "bool", JsonSerializer.SerializeToElement(false))).ToArray();

    // The root with one Attribute-graph node's parameters replaced.
    private static GraphSnapshot WithParameters(GraphSnapshot root, Guid nodeId, IReadOnlyList<NodeParameterSnapshot> parameters)
    {
        var layer = GraphLayers.Find(root, GraphLayer.Attribute) ?? throw new InvalidDataException("The effect has no Attribute graph.");
        var child = layer.ChildGraph ?? throw new InvalidDataException("The effect has no Attribute graph.");
        var replaced = child with { Nodes = child.Nodes.Select(node => node.Id == nodeId ? node with { Parameters = parameters } : node).ToArray() };
        return root with { Nodes = root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = replaced } : node).ToArray() };
    }

    private static string Name(GraphNodeSnapshot output) => (Parameter(output, "name") ?? "Mesh").Trim();
    private static string? Parameter(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString() : null;
}
