using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

// Local Field kinds (#120, docs/design/field-kinds.md §10). A scope (the Effect Graph root or a Spawnable Group) may
// hold a Local Field graph: the same Field nodes as the World Field graph, without tags. Its rows follow the World
// Field rows in the one Field table, so every reader (CPU World Field node, GPU worldField op, Fluid World forces,
// Collide) reads them by name unchanged. A scope reads its own Local Fields and its ancestors'; never a sibling's or a
// child's. Each scope's CPU package carries the Local Field table: per Local row its node id and how many scopes up
// its owner is from that package's scope.
public sealed partial record WorldFieldTable
{
    /// <summary>The CPU package value of a Local row that the package's scope cannot read.</summary>
    public const byte LocalHidden = 0xff;

    /// <summary>The Field kinds a Local Field graph holds (node places "localField").</summary>
    public static bool IsLocalKind(string kind) => kind is "WorldFieldPublishAttractor" or CompositeKind or ProceduralKind or DerivedKind or SdfKind or GatherKind or
        LocalCollectKind;

    /// <summary>#202: Collect Libera Particles in a Local Field graph collects only this effect's own tagged sources
    /// (Point Set Outputs and particle systems; the runtime's selfOnly flag) and pulls toward them like a Derived Field.</summary>
    public const string LocalCollectKind = "WorldFieldCollectParticles";

    public IEnumerable<WorldFieldDefinition> LocalFields => Fields.Where(row => row.IsLocal);

    private static WorldFieldDefinition Localize(WorldFieldDefinition row, GraphNodeSnapshot node, LocalFieldScope? local) =>
        local is null ? row : row with
        {
            LocalId = node.Id, LocalScope = local.Id, Physics = false, Linger = 0,
            // #202: a Local Collect reads this instance's own sources only, never another effect's.
            SelfOnly = row.SelfOnly || row.Kind == WorldFieldKind.CollectParticles,
            ExcludeSelf = row.Kind != WorldFieldKind.CollectParticles && row.ExcludeSelf
        };

    // Derived Field nodes in the order Extract numbers their internal tags: the World Field graph, then each scope's
    // Local Field graph (root first, depth first).
    // numbers: the ones of the whole effect, when root is only the part of it that a placed effect is (#377).
    private static IEnumerable<(GraphNodeSnapshot Node, int Index)> DerivedNodes(GraphSnapshot root, IReadOnlyDictionary<Guid, int>? numbers = null)
    {
        var graphs = new List<GraphSnapshot>();
        if (GraphLayers.Find(root, GraphLayer.Field)?.ChildGraph is { } world) graphs.Add(world);
        graphs.AddRange(LocalFieldScopes.Build(root, "Root").DepthFirst()
            .Select(scope => scope.Container?.ChildGraph).OfType<GraphSnapshot>());
        var k = 0;
        foreach (var graph in graphs)
            foreach (var node in graph.Nodes.Where(node => node.Kind.Value == DerivedKind))
                yield return (node, DerivedNumber(node, ref k, numbers));
    }

    private static int DerivedNumber(GraphNodeSnapshot node, ref int next, IReadOnlyDictionary<Guid, int>? numbers)
    {
        var own = next++;
        return numbers?.GetValueOrDefault(node.Id, own) ?? own;
    }

    /// <summary>#377: whether the effects placed in <paramref name="root"/>, at any depth, are effects of their own for Fields:
    /// one has a Field graph or writes to the World Field. Until the engines say which placed effect a GPU source belongs to,
    /// not when one without a World Field graph has GPU sources: they are still the whole effect's.</summary>
    internal static bool InPlacedEffects(GraphSnapshot root)
    {
        var (world, any, gpu) = (false, false, false);
        EffectNodeSchema.EachEffect(root, (own, effect) =>
        {
            if (effect is null) return own;
            world |= HasWorldGraph(own);
            any |= LocalFieldScopes.Build(own, "Root").DepthFirst().Any(scope => scope.Container?.ChildGraph is { Nodes.Count: > 0 }) || WritesTags(own);
            gpu |= GpuFieldSource(own) is not null;
            return own;
        });
        return world || any && !gpu;
    }

    /// <summary>A World Field graph with Fields, or with tags for the whole effect.</summary>
    internal static bool HasWorldGraph(GraphSnapshot effect) =>
        GraphLayers.Find(effect, GraphLayer.Field) is { } layer && (layer.ChildGraph is { Nodes.Count: > 0 } || GraphLayers.ReadTags(layer).Count > 0);

    // A particle system or a Point Set of the effect that a Collect Libera Particles can find.
    private static bool WritesTags(GraphSnapshot graph) => graph.Nodes.Any(node => WritesToWorldField(node) ||
        node.Kind.Value == PointSetTable.OutputKind && GraphLayers.ReadTags(node).Count > 0 || node.ChildGraph is { } child && WritesTags(child));

    /// <summary>#377: the first GPU particle system or fluid of the effect that a Field reads back: one that writes to the World
    /// Field, that a Particle Field gathers or that a Derived Field follows.</summary>
    internal static GraphNodeSnapshot? GpuFieldSource(GraphSnapshot effect)
    {
        var named = new HashSet<string>(StringComparer.Ordinal);
        var systems = new List<GraphNodeSnapshot>();
        void Visit(GraphSnapshot graph)
        {
            foreach (var node in graph.Nodes)
            {
                if (node.Kind.Value is GatherKind or DerivedKind) named.Add(Text(node, "system").Trim());
                if (node.KindDomain == "GpuParticle") systems.Add(node);
                else if (node.ChildGraph is { } child) Visit(child);
            }
        }
        Visit(effect);
        return systems.FirstOrDefault(node => WritesToWorldField(node) || named.Contains(node.Name));
    }

    private static IReadOnlyList<GraphSnapshot> PlacedWorldGraphs(GraphSnapshot root)
    {
        var graphs = new List<GraphSnapshot>();
        EffectNodeSchema.EachEffect(root, (own, effect) =>
        {
            if (effect is not null && GraphLayers.Find(own, GraphLayer.Field)?.ChildGraph is { } world) graphs.Add(world);
            return own;
        });
        return graphs;
    }

    /// <summary>The number of every Derived Field's internal tag, by node.</summary>
    /// <remarks>Those of the World Field graphs of placed effects (#377) come after all others.</remarks>
    internal static IReadOnlyDictionary<Guid, int> DerivedNumbers(GraphSnapshot root)
    {
        var numbers = DerivedNodes(root).ToDictionary(item => item.Node.Id, item => item.Index);
        foreach (var graph in PlacedWorldGraphs(root))
            foreach (var node in graph.Nodes.Where(node => node.Kind.Value == DerivedKind)) numbers.Add(node.Id, numbers.Count);
        return numbers;
    }

    /// <summary>
    /// Checks every Field read of the effect against the scope rule: a Local Field is read only in its own scope and
    /// the scopes below it. The error names the reader, the Field and both scopes.
    /// </summary>
    public void ValidateLocalReads(GraphSnapshot root)
    {
        if (!Fields.Any(field => field.IsLocal)) return;
        var tree = LocalFieldScopes.Build(root, "Root");
        // A Local Derived Field follows a ribbon of its own scope's particles.
        foreach (var field in LocalFields.Where(field => field.DerivedSystem is not null))
        {
            var owner = tree.DepthFirst().First(item => item.Id == field.LocalScope);
            if (GraphAt(root, owner.GraphPath) is not { } ownerGraph || !ScopeSystems(ownerGraph).Contains(field.DerivedSystem!))
                throw new InvalidDataException(
                    $"Local Derived Field '{field.Name}' follows CPU particle '{field.DerivedSystem}', which is not in {owner.Name}. A Local Field reads its own scope's particles.");
        }
        foreach (var scope in tree.DepthFirst())
        {
            var graph = GraphAt(root, scope.GraphPath);
            if (graph is null) continue;
            var visible = scope.SelfAndAncestors().Select(item => item.Id).ToHashSet();
            foreach (var (reader, name) in Reads(graph))
            {
                if (Find(name) is not (>= 0 and var index) || Fields[index] is not { IsLocal: true } field || visible.Contains(field.LocalScope))
                    continue;
                var owner = tree.DepthFirst().FirstOrDefault(item => item.Id == field.LocalScope)?.Name ?? "?";
                throw new InvalidDataException(
                    $"'{reader}' in {scope.Name} reads Local Field '{name}' of {owner}. A scope reads its own Local Fields and its ancestors' only; " +
                    "move the Field up to a scope both share, or use a World Field.");
            }
        }
    }

    /// <summary>A scope chain (nearest first: this scope's id, its parent's, …, Guid.Empty for the root).</summary>
    public static IReadOnlyList<Guid> RootScopes { get; } = [Guid.Empty];

    /// <summary>The Local Field table of one scope's CPU package (LbCpuParticlePackage.cpp readLocalFields).</summary>
    public void WriteLocalFields(BinaryWriter writer, IReadOnlyList<Guid>? scopes)
    {
        scopes ??= RootScopes;
        var rows = Enumerable.Range(0, Fields.Count).Where(row => Fields[row].IsLocal).ToArray();
        writer.Write((uint)rows.Length);
        Span<byte> id = stackalloc byte[16];
        foreach (var row in rows)
        {
            writer.Write((uint)row);
            Fields[row].LocalId!.Value.TryWriteBytes(id, bigEndian: true, out _);
            writer.Write(id);
            var depth = IndexOf(scopes, Fields[row].LocalScope);
            writer.Write(depth is < 0 or >= LocalHidden ? LocalHidden : (byte)depth);
        }
    }

    private static int IndexOf(IReadOnlyList<Guid> scopes, Guid scope)
    {
        for (var index = 0; index < scopes.Count; ++index)
            if (scopes[index] == scope) return index;
        return -1;
    }

    /// <summary>Field names read in one scope graph (not inside nested Spawnable Groups or Field graphs), with the reader's name.</summary>
    public static IEnumerable<(string Reader, string Field)> Reads(GraphSnapshot scope) => Reads(scope, null);

    // owner: the CPU particle whose stage holds the World Field node, named in errors instead of the node.
    private static IEnumerable<(string Reader, string Field)> Reads(GraphSnapshot scope, string? owner)
    {
        foreach (var node in scope.Nodes)
        {
            // #193: a Constrain Points card reads its Field in the scope of the Attribute Graph.
            if (node.Kind == GraphLayers.AttributeKind)
                foreach (var read in PointSetConstraintCompilation.FieldReads(node.ChildGraph)) yield return read;
            if (node.Kind == GraphNodeKind.SpawnableGroup || GraphLayers.IsLayer(node.Kind) || node.Kind == GraphLayers.LocalFieldKind) continue;
            if (node.Kind.Value == "CpuParticleWorldField" &&
                node.Parameters?.FirstOrDefault(parameter => parameter.Id == "field")?.Value is { ValueKind: JsonValueKind.String } value &&
                value.GetString()?.Trim() is { Length: > 0 } name)
                yield return (owner ?? node.Name, name);
            if (node.KindDomain == "GpuParticle")
            {
                var state = GpuParticleEditorService.ReadState(node);
                foreach (var used in GpuWorldFields.Used(state.Program)) yield return (node.Name, used);
                foreach (var collide in state.Program.Kernels.SelectMany(kernel => kernel.Nodes)
                             .Where(item => item.Op == GpuOp.SceneCollide && item.Resource is { Length: > 0 }))
                    yield return (node.Name, collide.Resource!);
                foreach (var force in state.Fluid3D?.WorldForces ?? state.Fluid2D?.WorldForces ?? [])
                    yield return (node.Name, force.Field);
            }
            if (node.ChildGraph is { } child)
                foreach (var read in Reads(child, owner ?? (CpuParticleSchema.IsContainer(node.Kind) ? node.Name : null))) yield return read;
        }
    }

    private static IEnumerable<string> ScopeSystems(GraphSnapshot scope) => scope.Nodes.SelectMany(node =>
        node.Kind.Value == "CpuParticle" ? [node.Name]
        : node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } group ? ScopeSystems(group) : []);

    private static GraphSnapshot? GraphAt(GraphSnapshot root, IReadOnlyList<Guid> path)
    {
        var graph = root;
        foreach (var id in path) graph = graph?.Nodes.FirstOrDefault(node => node.Id == id)?.ChildGraph;
        return graph;
    }
}
