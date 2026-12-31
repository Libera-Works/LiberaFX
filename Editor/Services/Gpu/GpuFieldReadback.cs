using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Gpu;

/// <summary>
/// GPU particles as World Field sources (#82 W6-3, world-layers.md §11): a tagged GPU particle
/// system is reduced on the GPU to one representative point per occupied coarse cell (a hash
/// table of <see cref="Slots"/> cells, shader module GpuFieldReduce) and read back asynchronously,
/// so Collect Libera Particles sees it a few frames late. Nothing is reduced or read back while
/// no Field in the world collects the system's tags.
/// </summary>
public static class GpuFieldReadback
{
    public const string TagsParameterId = "liberafxGpuFieldTags"; // compile-time only: the tags as JSON text
    public const string CellParameterId = "fieldCell";
    public const int Slots = 1024;
    public const int SlotBytes = 20;
    public const int HeaderBytes = 16;
    /// <summary>Async readback arrives this many frames after the reduction (the engine keeps a ring of them).</summary>
    public const int MinimumLatencyFrames = 2, MaximumLatencyFrames = 3;
    public static int TransferBytes => HeaderBytes + Slots * SlotBytes;
    /// <summary>GPU memory one source keeps: the table and its readback ring.</summary>
    public static ulong OwnedBytes => (ulong)TransferBytes * (1 + MaximumLatencyFrames);

    public static double Cell(GraphNodeSnapshot node)
    {
        var value = node.Parameters?.FirstOrDefault(parameter => parameter.Id == CellParameterId)?.Value;
        var cell = value is { ValueKind: JsonValueKind.Number } number ? number.GetDouble() : 0.5;
        if (!double.IsFinite(cell) || cell is < 1e-3 or > 1e4)
            throw new InvalidDataException($"GPU node '{node.Name}' Field readback cell must be 0.001 to 10000.");
        return cell;
    }

    /// <summary>The tags a GPU particle system publishes to World Fields (effect tags ∪ its own); empty: not a source.</summary>
    public static IReadOnlyList<string> Tags(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == TagsParameterId)?.Value is { ValueKind: JsonValueKind.String } tags
            ? (JsonSerializer.Deserialize<string[]>(tags.GetString() ?? "[]") ?? []).Where(tag => tag.Length > 0).ToArray() : [];

    /// <summary>Before the layers are stripped: records each tagged GPU particle system's tags on the node.</summary>
    public static GraphSnapshot Bind(GraphSnapshot graph, WorldFieldTable table)
    {
        var changed = false;
        var nodes = graph.Nodes.Select(node =>
        {
            // GPU particles, Fluid 2D and Fluid 3D (their coarse grids, field-kinds.md §7.1).
            if (node.KindDomain == "GpuParticle")
            {
                var tags = table.SystemTags(node);
                if (tags.Count == 0) return node;
                _ = Cell(node);
                changed = true;
                return node with
                {
                    Parameters = (node.Parameters ?? []).Where(parameter => parameter.Id != TagsParameterId)
                        .Append(new NodeParameterSnapshot(TagsParameterId, "string", JsonSerializer.SerializeToElement(JsonSerializer.Serialize(tags)))).ToArray()
                };
            }
            if (node.ChildGraph is { } child && Bind(child, table) is var bound && !ReferenceEquals(bound, child))
            {
                changed = true;
                return node with { ChildGraph = bound };
            }
            return node;
        }).ToArray();
        return changed ? graph with { Nodes = nodes } : graph;
    }

    /// <summary>
    /// Editor badge of a Collect Libera Particles node: the GPU particle systems of this document it would
    /// read back (other effects' GPU systems also count at run time). For a Collect Libera Fluids node: the
    /// Fluid 2D / 3D nodes of this document whose coarse grids it would read back (field-kinds.md §7.1).
    /// </summary>
    public static IReadOnlyList<GraphNodeSnapshot> Sources(GraphSnapshot root, GraphNodeSnapshot collector)
    {
        var fluids = collector.Kind.Value == "WorldFieldCollectFluids";
        if (!fluids && collector.Kind.Value != "WorldFieldCollectParticles") return [];
        root = LiberaFx.Converter.Cpu.RunsOnLowering.InEditor(root); // #562
        var table = WorldFieldTable.Empty;
        try { table = WorldFieldTable.Extract(root) with { Fields = [] }; } catch (InvalidDataException) { } // an invalid table has no sources; compiling reports it
        var mode = collector.Parameters?.FirstOrDefault(parameter => parameter.Id == "queryMode")?.Value is { ValueKind: JsonValueKind.Number } m
            ? (LiberaTagQueryMode)Math.Clamp(m.GetInt32(), 0, 2) : LiberaTagQueryMode.Any;
        var query = new LiberaTagQuery(mode, GraphLayers.ReadTags(collector));
        var excludeSelf = collector.Parameters?.FirstOrDefault(parameter => parameter.Id == "excludeSelf")?.Value is not { ValueKind: JsonValueKind.False };
        // Exclude this effect (the default) skips this document's own systems: nothing to read back here.
        if (excludeSelf) return [];
        var found = new List<GraphNodeSnapshot>();
        void Visit(GraphSnapshot graph)
        {
            foreach (var node in graph.Nodes)
            {
                if (GraphLayers.IsLayer(node.Kind)) continue;
                if (node.KindDomain == "GpuParticle" && (!fluids || node.Kind.Value is "Fluid2D" or "Fluid3D"))
                {
                    IReadOnlyList<string> tags;
                    try { tags = table.SystemTags(node); } catch (InvalidDataException) { continue; }
                    if (tags.Count != 0 && query.Matches(tags.ToArray())) found.Add(node);
                }
                else if (node.ChildGraph is { } child) Visit(child);
            }
        }
        Visit(root);
        return found;
    }
}
