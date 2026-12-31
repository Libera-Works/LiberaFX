using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Gpu;

/// <summary>
/// One Particle Field a GPU particle system feeds (#120, docs/design/field-kinds.md §10.6). The engine gathers the
/// system into the Field's grid on the GPU (shader SDK module GpuFieldGather), reads it back asynchronously and hands
/// it to libera_spawnable_host_set_particle_field_source with Field = the Field table row. BoxMin is in effect world
/// (the grid is axis-aligned there; the GPU pass maps simulation positions through the system's Draw Matrix with
/// liberafx::particle_field::gridFromSimulation). Channel: 0 density, 1 velocity, 2 custom attribute (CustomOffset,
/// CustomWidth: its first word in the particle and its numbers).
/// </summary>
public sealed record GpuParticleFieldGather(int Field, IReadOnlyList<double> BoxMin, double Cell, IReadOnlyList<int> Dims, int Channel)
{
    public int CustomOffset { get; init; }
    public int CustomWidth { get; init; }
}

public static class GpuParticleFieldBinding
{
    /// <summary>Compile-time only: the Particle Fields a GPU particle node feeds, as JSON text (attribute names unresolved).</summary>
    public const string ParameterId = "liberafxParticleFields";
    /// <summary>Async readback arrives this many frames after the gather (a ring of three, like the Fluid Field).</summary>
    public const int MinimumLatencyFrames = 2, MaximumLatencyFrames = 3;

    private sealed record Pending(int Field, double[] BoxMin, double Cell, int[] Dims, int Channel, string Attribute);

    /// <summary>Bytes one frame's readback of a Particle Field moves (4 words a cell).</summary>
    public static int TransferBytes(WorldFieldDefinition field) =>
        WorldFieldTable.GatherDims(field).Aggregate(1, (total, count) => total * count) * WorldFieldTable.GatherCellBytes;

    /// <summary>Before the layers are stripped: records on each GPU particle node the Particle Fields it feeds.</summary>
    public static GraphSnapshot Bind(GraphSnapshot graph, WorldFieldTable table) =>
        table.Fields.Any(field => field.Gather?.Source == WorldFieldGatherSource.Gpu) ? Bind(graph, table, Guid.Empty) : graph;

    private static GraphSnapshot Bind(GraphSnapshot graph, WorldFieldTable table, Guid scope)
    {
        var changed = false;
        var nodes = graph.Nodes.Select(node =>
        {
            if (node.KindDomain == "GpuParticle" && !GpuParticleEditorService.IsFluid(node.Kind))
            {
                var feeds = table.GatherRowsOf(node.Name)
                    .Where(item => item.Field.Gather!.Source == WorldFieldGatherSource.Gpu && item.Field.Gather.Scope == scope)
                    .Select(item => Describe(item.Row, item.Field)).ToArray();
                if (feeds.Length == 0) return node;
                changed = true;
                return node with
                {
                    Parameters = (node.Parameters ?? []).Where(parameter => parameter.Id != ParameterId)
                        .Append(new NodeParameterSnapshot(ParameterId, "string", JsonSerializer.SerializeToElement(JsonSerializer.Serialize(feeds)))).ToArray()
                };
            }
            if (node.ChildGraph is { } child && !GraphLayers.IsLayer(node.Kind) && node.Kind != GraphLayers.LocalFieldKind &&
                Bind(child, table, node.Kind == GraphNodeKind.SpawnableGroup ? node.Id : scope) is var bound && !ReferenceEquals(bound, child))
            {
                changed = true;
                return node with { ChildGraph = bound };
            }
            return node;
        }).ToArray();
        return changed ? graph with { Nodes = nodes } : graph;
    }

    private static Pending Describe(int row, WorldFieldDefinition field)
    {
        var gather = field.Gather!;
        var dims = WorldFieldTable.GatherDims(field);
        double[] offset = [field.Offset.X, field.Offset.Y, field.Offset.Z];
        return new Pending(row, offset.Select((value, axis) => value - 0.5 * gather.Cell * dims[axis]).ToArray(), gather.Cell, dims,
            (int)gather.Channel, gather.Attribute);
    }

    /// <summary>The program's particleFields entries: attribute names resolved against its compiled custom attributes.</summary>
    public static IReadOnlyList<GpuParticleFieldGather>? Resolve(GraphNodeSnapshot node, CompiledGpuProgram program)
    {
        if (Read(node) is not { } feeds) return null;
        var attributes = program.GetExportMetadata().CustomAttributes;
        return feeds.Select(feed =>
        {
            var entry = new GpuParticleFieldGather(feed.Field, feed.BoxMin, feed.Cell, feed.Dims, feed.Channel);
            if (feed.Channel != (int)WorldFieldGatherChannel.Attribute) return entry;
            // #225: nothing writes the attribute, so it is not stored. Counting the particles alone leaves the sums at 0, the
            // cells a gather of zeros gives; Core reads them by the field's own channel.
            if (program.UnwrittenAttributes.Any(item => item.Id == feed.Attribute && IsFloat(item.Type)))
                return entry with { Channel = (int)WorldFieldGatherChannel.Density };
            var attribute = attributes?.FirstOrDefault(item => item.Id == feed.Attribute);
            if (attribute is null || !IsFloat(attribute.Type))
                throw new InvalidDataException($"A Particle Field gathers attribute '{feed.Attribute}' of GPU particle '{node.Name}', which has no float custom attribute of that name" +
                    (attributes is { Count: > 0 } all ? $" (has: {string.Join(", ", all.Select(item => item.Id))})." : "."));
            return entry with { CustomOffset = attribute.Word, CustomWidth = Math.Min(3, ParticleAbi.FloatComponentCount(attribute.Type)) };
        }).ToArray();
    }

    private static bool IsFloat(GpuType type) => type is GpuType.Float or GpuType.Float2 or GpuType.Float3 or GpuType.Float4;

    /// <summary>
    /// What a Particle Field node's lag note says (the editor localizes it): no source in its scope; a CPU source (1 frame
    /// late); or a GPU source read back with the kilobytes one frame moves.
    /// </summary>
    public static (bool Found, bool Gpu, double Kilobytes) Lag(GraphSnapshot root, GraphNodeSnapshot gather)
    {
        var system = gather.Parameters?.FirstOrDefault(parameter => parameter.Id == "system")?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString()?.Trim() ?? "" : "";
        var source = SourceOf(LiberaFx.Converter.Cpu.RunsOnLowering.InEditor(root), gather.Id, system);
        if (source is null) return (false, false, 0);
        if (source.KindDomain != "GpuParticle") return (true, false, 0);
        var extent = Vector(gather, "extent", 4);
        var cell = gather.Parameters?.FirstOrDefault(parameter => parameter.Id == "cell")?.Value is { ValueKind: JsonValueKind.Number } c &&
            c.GetDouble() >= 1e-3 ? c.GetDouble() : 0.5;
        var cells = extent.Aggregate(1L, (total, half) => total * Math.Clamp((long)Math.Ceiling(2 * half / cell), 1, 64));
        return (true, true, Math.Round(cells * WorldFieldTable.GatherCellBytes / 1024.0, 1));
    }

    /// <summary>The CPU or GPU particle system named <paramref name="system"/> in the scope of node <paramref name="nodeId"/>.</summary>
    public static GraphNodeSnapshot? SourceOf(GraphSnapshot root, Guid nodeId, string system)
    {
        if (system.Length == 0) return null;
        var tree = LocalFieldScopes.Build(root, "Root");
        var scope = LocalFieldScopes.ScopeOf(tree, root, nodeId) ?? tree;
        var graph = root;
        foreach (var id in scope.GraphPath)
            graph = graph.Nodes.FirstOrDefault(node => node.Id == id)?.ChildGraph ?? graph;
        var matches = WorldFieldTable.ScopeParticleSystems(graph).Where(node => node.Name == system).Take(2).ToArray();
        return matches.Length == 1 ? matches[0] : null;
    }

    private static double[] Vector(GraphNodeSnapshot node, string id, double fallback) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.Array } array && array.GetArrayLength() == 3
            ? array.EnumerateArray().Select(item => item.ValueKind == JsonValueKind.Number && item.GetDouble() > 0 ? item.GetDouble() : fallback).ToArray()
            : [fallback, fallback, fallback];

    private static Pending[]? Read(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == ParameterId)?.Value is { ValueKind: JsonValueKind.String } text
            ? JsonSerializer.Deserialize<Pending[]>(text.GetString() ?? "[]") : null;

    /// <summary>GPU memory a node's gathers keep: each grid and its readback ring.</summary>
    public static ulong OwnedBytes(GraphNodeSnapshot node) =>
        (ulong)(Read(node) ?? []).Sum(gather => (long)gather.Dims[0] * gather.Dims[1] * gather.Dims[2] * WorldFieldTable.GatherCellBytes) *
        (1 + MaximumLatencyFrames);
}
