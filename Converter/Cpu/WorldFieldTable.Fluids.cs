using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// A Fluid 2D / 3D as a Field (#455, docs/design/fluid-fields.md). A fluid of a Local Field graph that something reads, by a
// wire from its Field output or by its name, is a row of the Field table: a Collect Libera Fluids that takes only this one
// fluid of its scope, by an internal tag. So a fluid has one reader in Core and in the shader. A fluid that nobody reads has
// no row and no tag, so it makes no grid.
public sealed partial record WorldFieldTable
{
    /// <summary>What <see cref="LocalFieldLowering"/> leaves of a fluid in its Local Field graph, with the fluid's id.</summary>
    public const string FluidRowKind = "WorldFieldFluidRow";
    public const string FluidPort = "field", FluidStrengthParameter = "fieldStrength";

    public static bool IsFluid(string kind) => kind is "Fluid2D" or "Fluid3D" or "FlowMapField" or FluidRowKind;

    /// <summary>The internal tag that joins a fluid with its row.</summary>
    public static string FluidTag(Guid fluid) => $"{LiberaTag.InternalRoot}.fluid.{fluid:N}";

    /// <summary>The fluids that a Field of the same graph reaches through wires (a fluid reaches itself).</summary>
    public static IReadOnlyList<GraphNodeSnapshot> FluidsBehind(GraphSnapshot local, Guid field)
    {
        var nodes = local.Nodes.ToDictionary(node => node.Id);
        var incoming = local.Connections.ToLookup(edge => edge.TargetNodeId);
        var seen = new HashSet<Guid> { field };
        var pending = new Queue<Guid>(seen);
        var found = new List<GraphNodeSnapshot>();
        while (pending.TryDequeue(out var id))
        {
            if (!nodes.TryGetValue(id, out var node)) continue;
            if (IsFluid(node.Kind.Value)) found.Add(node); // the wires into a fluid place it
            else
                foreach (var edge in incoming[id])
                    if (seen.Add(edge.SourceNodeId)) pending.Enqueue(edge.SourceNodeId);
        }
        return found;
    }

    // The fluids of the Local Field graphs that are rows. A name that a Field has too means the Field.
    private static HashSet<Guid> ReadFluids(GraphSnapshot root, IReadOnlyList<LocalFieldScope> scopes, GraphSnapshot? world)
    {
        var read = new HashSet<Guid>();
        var fluids = scopes.SelectMany(scope => scope.Container!.ChildGraph!.Nodes).Where(node => IsFluid(node.Kind.Value)).ToArray();
        if (fluids.Length == 0) return read;
        foreach (var edge in scopes.SelectMany(scope => scope.Container!.ChildGraph!.Connections).Where(edge => edge.SourcePortId == FluidPort))
            if (fluids.Any(fluid => fluid.Id == edge.SourceNodeId)) read.Add(edge.SourceNodeId);
        var graphs = LocalFieldScopes.Build(root, "Root").DepthFirst().Select(scope => GraphAt(root, scope.GraphPath)).OfType<GraphSnapshot>().ToArray();
        // A fluid that pushes a fluid: the wire is a parameter of the pushed one by now.
        var pushing = graphs.SelectMany(graph => graph.Nodes).SelectMany(node => FluidPushes.Pins.Select(pin => FluidPushes.Wire(node, pin))).OfType<Guid>().ToHashSet();
        read.UnionWith(fluids.Select(fluid => fluid.Id).Where(pushing.Contains));
        var names = graphs.SelectMany(Reads).Select(item => item.Field).ToHashSet(StringComparer.Ordinal);
        names.ExceptWith(scopes.SelectMany(scope => scope.Container!.ChildGraph!.Nodes).Concat(world?.Nodes ?? [])
            .Where(node => IsFieldKind(node.Kind.Value)).Select(node => Text(node, "fieldName").Trim()));
        read.UnionWith(fluids.Where(fluid => names.Contains(fluid.Name.Trim())).Select(fluid => fluid.Id));
        return read;
    }

    private static WorldFieldDefinition FluidRow(GraphNodeSnapshot node, string name)
    {
        var strength = Number(node, FluidStrengthParameter, 1);
        if (!double.IsFinite(strength)) throw new InvalidDataException($"Fluid '{name}' Strength must be finite.");
        return new WorldFieldDefinition(name, WorldFieldKind.CollectFluids, LiberaTagQueryMode.Any, [], [FluidTag(node.Id)], 1, strength,
            false, 1, (0, 0, 0)) { SelfOnly = true, Fluid = node.Id };
    }
}
