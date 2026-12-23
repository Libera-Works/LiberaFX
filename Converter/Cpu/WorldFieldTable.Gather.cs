using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

// Particle Field (#120, docs/design/field-kinds.md §10.6): a Field made from one particle system's particles,
// gathered into a grid (fixed-point cloud-in-cell, Core/include/liberafx/engine/Fields/LbParticleField.h). The source is a CPU or
// GPU particle system of the Field's scope (the root for the World Field graph), found by name.
// - CPU source: the system carries the row's internal tag; the CPU world scatters its particles each bind (1 frame late).
// - GPU source: the GPU program's particleFields entry tells the engine to gather on the GPU and read the grid back
//   (GpuParticleFieldBinding; 2-3 frames late).
public enum WorldFieldGatherSource : byte { Cpu = 0, Gpu = 1 }
public enum WorldFieldGatherChannel : byte { Density = 0, Velocity = 1, Attribute = 2 }

/// <summary>
/// A Particle Field's settings. Attribute: a GPU custom attribute name, or a CPU custom slot number (with Width lanes).
/// Scope: the Spawnable Group id the system lives in (Guid.Empty: the root).
/// </summary>
public sealed record WorldFieldGather(string System, WorldFieldGatherChannel Channel, string Attribute, int Width, double Cell,
    double FullDensity)
{
    public WorldFieldGatherSource Source { get; init; }
    public Guid Scope { get; init; }
    /// <summary>CPU source, Attribute channel: the first custom slot.</summary>
    public uint CpuSlot { get; init; }
}

public sealed partial record WorldFieldTable
{
    public const string GatherKind = "WorldFieldGather";
    public const int MaxGatherParticles = 65536; // particle_field::kMaxParticles
    public const int GatherCellBytes = 16;       // particle_field::kWordsPerCell words of 4 bytes

    /// <summary>The internal tag a CPU system feeding Particle Field row <paramref name="row"/> carries.</summary>
    public static string GatherTag(int row) => $"{LiberaTag.InternalRoot}.gather.r{row}";

    /// <summary>The Particle Field rows whose source is this CPU or GPU system (by name, like Derived Fields).</summary>
    public IEnumerable<(int Row, WorldFieldDefinition Field)> GatherRowsOf(string system) =>
        Fields.Select((field, row) => (row, field)).Where(item => item.field.Gather?.System == system);

    /// <summary>The cells of a Particle Field's grid (ceil(2 · half / cell) an axis).</summary>
    public static int[] GatherDims(WorldFieldDefinition field) =>
        [Cells(field.Extent.X, field.Gather!.Cell), Cells(field.Extent.Y, field.Gather.Cell), Cells(field.Extent.Z, field.Gather.Cell)];

    private static int Cells(double half, double cell) => (int)Math.Max(1, Math.Ceiling(2 * half / cell));

    private static WorldFieldDefinition ReadGather(GraphNodeSnapshot node, string name, double strength, (double, double, double) offset)
    {
        var system = Text(node, "system").Trim();
        if (system.Length == 0) throw new InvalidDataException($"Particle Field '{name}': choose the CPU or GPU particle system it gathers.");
        var channel = Choice(node, "channel", 2, name, "Gather must be 0 (density), 1 (velocity) or 2 (custom attribute)");
        var attribute = channel == 2 ? Text(node, "attribute").Trim() : "";
        if (channel == 2 && attribute.Length == 0)
            throw new InvalidDataException($"Particle Field '{name}': name the custom attribute it gathers of the system.");
        var extent = Vector(node, "extent", (4, 4, 4));
        if (!(extent.Item1 > 0 && extent.Item2 > 0 && extent.Item3 > 0) || Math.Max(extent.Item1, Math.Max(extent.Item2, extent.Item3)) > 1e6)
            throw new InvalidDataException($"Field '{name}' Half size must be more than 0 and at most 1000000.");
        var cell = Number(node, "cell", 0.5);
        if (!(cell >= 1e-3 && cell <= 1000)) throw new InvalidDataException($"Field '{name}' Cell size must be 0.001 to 1000 metres.");
        var dims = new[] { Cells(extent.Item1, cell), Cells(extent.Item2, cell), Cells(extent.Item3, cell) };
        var cells = (double)dims[0] * dims[1] * dims[2];
        if (dims.Max() > 64 || cells > MaxSimulationCells)
            throw new InvalidDataException($"Particle Field '{name}' would have {cells:0} cells; at most 64 along an axis and {MaxSimulationCells} in all. Make the cells larger or the box smaller." + LimitRegistry.Cite("field-grid-cells"));
        var full = Number(node, "fullDensity", 4);
        if (!(full > 0 && full <= 1e6)) throw new InvalidDataException($"Particle Field '{name}' Full density must be more than 0 and at most 1000000.");
        return Row(name, WorldFieldKind.Gather, 1, strength, offset) with
        {
            Extent = extent,
            Gather = new WorldFieldGather(system, (WorldFieldGatherChannel)channel, attribute, 1, cell, full)
        };
    }

    // After every row exists: each Particle Field finds its system in its scope (the root for World rows); a CPU source
    // gets the row's internal tag, a GPU source its program's particleFields entry (GpuParticleFieldBinding).
    private static void ResolveGatherSources(GraphSnapshot root, List<WorldFieldDefinition> fields)
    {
        for (var row = 0; row < fields.Count; ++row)
        {
            if (fields[row].Gather is not { } gather) continue;
            var scope = fields[row].IsLocal ? fields[row].LocalScope : Guid.Empty;
            var graph = scope == Guid.Empty ? root : FindGroupGraph(root, scope);
            var systems = graph is null ? [] : ScopeParticleSystems(graph).Where(node => node.Name == gather.System).ToArray();
            var where = scope == Guid.Empty ? "the effect's root" : $"its Spawnable Group";
            if (systems.Length == 0)
                throw new InvalidDataException($"Particle Field '{fields[row].Name}' gathers '{gather.System}', which is not a CPU or GPU particle system in {where}. " +
                    "A Particle Field reads a system of its own scope (the World Field graph: the root).");
            if (systems.Length > 1)
                throw new InvalidDataException($"Particle Field '{fields[row].Name}': {systems.Length} particle systems in {where} are named '{gather.System}'. Rename one.");
            var gpu = systems[0].KindDomain == "GpuParticle";
            var (slot, width) = (0, gather.Width);
            if (!gpu && gather.Channel == WorldFieldGatherChannel.Attribute)
            {
                var places = ParticleAttributeSchema.Layout(ParticleAttributeSchema.Read(systems[0].Parameters)).Places;
                if (!places.TryGetValue(gather.Attribute, out var place))
                    throw new InvalidDataException($"Particle Field '{fields[row].Name}' gathers '{gather.Attribute}', which is no custom attribute of CPU particle '{gather.System}'" +
                        (places.Count == 0 ? ". " : $" (it has: {string.Join(", ", places.Keys)}). ") + RenderParticleCustomSchema.OldNumber);
                (slot, width) = (place.Slot, Math.Min(3, VariableSchema.Width(place.Type))); // a Vector 4 gives its first three, as on a GPU particle
            }
            fields[row] = fields[row] with
            {
                QueryTags = gpu ? [] : [GatherTag(row)],
                Gather = gather with { Source = gpu ? WorldFieldGatherSource.Gpu : WorldFieldGatherSource.Cpu, Scope = scope, CpuSlot = (uint)slot, Width = width }
            };
        }
    }

    // The CPU and GPU particle systems of one scope graph (inside graph groups; not in nested Spawnable Groups or layers).
    internal static IEnumerable<GraphNodeSnapshot> ScopeParticleSystems(GraphSnapshot scope)
    {
        foreach (var node in scope.Nodes)
        {
            if (node.Kind == GraphNodeKind.SpawnableGroup || GraphLayers.IsLayer(node.Kind) || node.Kind == GraphLayers.LocalFieldKind) continue;
            if (node.Kind.Value == "CpuParticle" || (node.KindDomain == "GpuParticle" && !GpuParticleEditorService.IsFluid(node.Kind)))
                yield return node;
            else if (node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } group)
                foreach (var nested in ScopeParticleSystems(group)) yield return nested;
        }
    }

    private static GraphSnapshot? FindGroupGraph(GraphSnapshot graph, Guid group)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.ChildGraph is not { } child) continue;
            if (node.Id == group && node.Kind == GraphNodeKind.SpawnableGroup) return child;
            if (FindGroupGraph(child, group) is { } found) return found;
        }
        return null;
    }

    private static void WriteGather(BinaryWriter writer, WorldFieldGather gather)
    {
        writer.Write((byte)gather.Source);
        writer.Write((byte)gather.Channel);
        writer.Write(gather.Source == WorldFieldGatherSource.Cpu && gather.Channel == WorldFieldGatherChannel.Attribute ? gather.CpuSlot : 0u);
        writer.Write(gather.Channel == WorldFieldGatherChannel.Attribute ? (byte)gather.Width : (byte)0);
        writer.Write(gather.Cell);
        writer.Write(gather.FullDensity);
    }
}
