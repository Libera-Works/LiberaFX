using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// Local Field kinds (#120, docs/design/field-kinds.md §10): each scope's Local Field graph holds World Field kinds
// without tags. It opens in the same top-to-bottom card flow as the World Field graph; readers (the CPU World Field
// node, the GPU worldField op) list the Local Fields their scope can read next to the World Fields.
public sealed partial class GraphWorkspaceViewModel
{
    public bool IsLocalFieldLayer => CurrentLayer == GraphLayer.LocalField;

    /// <summary>The scope whose Local Field graph is open, or null outside a Local Field graph.</summary>
    public LocalFieldScope? CurrentLocalFieldScope =>
        IsLocalFieldLayer && _document._graphPath.Count > 0
            ? LocalFieldScopes.ScopeOfPath(LocalFieldScopeTree(), _document._graphPath.Take(_document._graphPath.Count - 1).ToArray())
            : null;

    /// <summary>The graph a fluid of the open graph draws into (#183): the scope graph that holds the open Local Field graph;
    /// outside a Local Field graph, the open graph.</summary>
    public GraphSnapshot CreateFluidScopeSnapshot() =>
        CurrentLocalFieldScope is { } scope && GraphAt(_document.CreateSnapshot(), scope.GraphPath) is { } graph ? graph : CreateCurrentSnapshot();

    // Opens a scope's Local Field graph, adding it (one undoable step) the first time.
    public bool EnterLocalFieldGraph(IReadOnlyList<Guid> scopePath)
    {
        if (!ReferenceEquals(_document, this)) return _document.EnterLocalFieldGraph(scopePath);
        var before = CreateSnapshot();
        var scope = GraphAt(before, scopePath) ?? throw new ArgumentException("The scope is not in this document.", nameof(scopePath));
        if (scopePath.Count > 0 && GraphAt(before, scopePath.Take(scopePath.Count - 1).ToArray())?.Nodes.FirstOrDefault(node => node.Id == scopePath[^1]) is not
            { Kind.Value: "SpawnableGroup" })
            throw new InvalidOperationException("A Local Field graph belongs to the Effect Graph root or a Spawnable Group.");
        if (GraphLayers.LocalField(scope) is null)
        {
            if (IsReadOnly) return false;
            var after = MapGraph(before, scopePath, graph => GraphLayers.EnsureLocalField(graph, out _));
            ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, HostTexts.Get("History.AddLocalField", "Add Local Field graph")) { Canvas = [.. scopePath] });
        }
        var container = GraphLayers.LocalField(GraphAt(_rootSnapshot, scopePath)!)!;
        LeaveRootOverview();
        NavigateToNode([.. scopePath, container.Id], Guid.Empty, frameSelection: false);
        RecordNavigation();
        RaiseLayerChanged();
        return _graphPath.Count == scopePath.Count + 1 && _graphPath[^1] == container.Id;
    }

    /// <summary>Opens the Local Field graph of the scope the open graph belongs to (MCP "localField").</summary>
    public bool EnterCurrentLocalFieldGraph()
    {
        if (!ReferenceEquals(_document, this)) return _document.EnterCurrentLocalFieldGraph();
        return EnterLocalFieldGraph(LocalFieldScopes.ScopeOfPath(LocalFieldScopeTree(), _graphPath).GraphPath);
    }

    /// <summary>The Field names a reader can read: Local Fields of its scope and the scopes above it, then World Fields.</summary>
    public IReadOnlyList<string> ReadableFieldNames(Guid readerId)
    {
        var snapshot = _document.CreateSnapshot();
        var tree = LocalFieldScopes.Build(snapshot, LiberaFx.Services.Settings.LocalizationService.Shared.Get("LocalField.RootScope"));
        var scope = LocalFieldScopes.ScopeOf(tree, snapshot, readerId) ?? tree;
        return [.. LocalNames(scope), .. WorldFieldNames().Where(name => !LocalNames(scope).Contains(name, StringComparer.Ordinal))];
    }

    /// <summary>The Local Field names readable from the graph that is open now (its scope and the scopes above).</summary>
    public IReadOnlyList<string> VisibleLocalFieldNames()
    {
        var tree = LocalFieldScopeTree();
        return LocalNames(LocalFieldScopes.ScopeOfPath(tree, _document._graphPath));
    }

    private static IReadOnlyList<string> LocalNames(LocalFieldScope scope) =>
        scope.VisibleKinds().Select(item => FieldName(item.Node))
            .Concat(scope.VisibleFields().Where(item => WorldFieldTable.IsFluid(item.Field.Node.Kind.Value)).Select(item => item.Field.Node.Name.Trim()))
            .Where(name => name.Length > 0).Distinct(StringComparer.Ordinal).ToArray();

    /// <summary>
    /// The document with a free name for each fluid and Flow Map of its root whose name is taken, and with the new name in
    /// everything of the document that reads it: two copies of a sample each read their own fluid.
    /// </summary>
    private static GraphSnapshot WithFreeFluids(GraphSnapshot document, GraphSnapshot target)
    {
        if (GraphLayers.LocalField(document) is not { ChildGraph: { } local } container) return document;
        static bool IsFluid(GraphNodeSnapshot node) => WorldFieldTable.IsFluid(node.Kind.Value);
        static string Name(GraphNodeSnapshot node) => (IsFluid(node) ? node.Name : FieldName(node)).Trim();
        static IEnumerable<GraphNodeSnapshot> Fields(GraphSnapshot root) =>
            (GraphLayers.LocalField(root)?.ChildGraph?.Nodes ?? []).Concat(GraphLayers.Find(root, GraphLayer.Field)?.ChildGraph?.Nodes ?? []);
        var taken = Fields(target).Concat(Fields(document).Where(node => !IsFluid(node))).Select(Name).ToList();
        var names = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var fluid in local.Nodes.Where(IsFluid))
        {
            var free = ShapeCards.FreeName(Name(fluid), taken);
            taken.Add(free);
            if (free != Name(fluid)) names.TryAdd(Name(fluid), free);
        }
        if (names.Count == 0) return document;
        string? New(string? name) => name is not null && names.TryGetValue(name.Trim(), out var renamed) ? renamed : null;
        GraphSnapshot Follow(GraphSnapshot graph, bool own) => graph with { Nodes = [.. graph.Nodes.Select(node => Read(node, own))] };
        GraphNodeSnapshot Read(GraphNodeSnapshot node, bool own)
        {
            node = node with
            {
                Name = own && IsFluid(node) && New(node.Name) is { } mine ? mine : node.Name,
                ChildGraph = node.ChildGraph is { } child && !EffectNodeSchema.IsEffect(node) ? Follow(child, node.Id == container.Id) : node.ChildGraph,
                Parameters = node.Parameters?.Select(value => value.Id is "field" or FluidPushes.Pin or FluidPushes.FillPin && value.Value.ValueKind == JsonValueKind.String &&
                    New(value.Value.GetString()) is { } name ? value with { Value = JsonSerializer.SerializeToElement(name) } : value).ToArray()
            };
            if (node.KindDomain != "GpuParticle") return node;
            var state = GpuParticleEditorService.ReadState(node);
            bool Reads(GpuNode item) => item.Op is GpuOp.WorldField or GpuOp.SceneCollide && New(item.Resource) is not null;
            return !state.Program.Kernels.Any(kernel => kernel.Nodes.Any(Reads)) ? node : GpuParticleEditorService.WithState(node, state with
            {
                Program = state.Program with
                {
                    Kernels = [.. state.Program.Kernels.Select(kernel => kernel with
                        { Nodes = [.. kernel.Nodes.Select(item => Reads(item) ? item with { Resource = New(item.Resource) } : item)] })]
                }
            });
        }
        return Follow(document, false);
    }

    internal static string FieldName(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == "fieldName")?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString()?.Trim() ?? "" : "";

    /// <summary>
    /// The lag note of a CPU World Field node that reads a Local Field (#120): a Derived or Line Velocity Field of the reader's
    /// own particles reads them as of the frame start (the previous frame, field-core PreviousFrame): one frame late.
    /// A Field that is a fluid, or has one behind its wires (#455), is read back from the GPU for the CPU.
    /// Empty when the read has no extra lag.
    /// </summary>
    public string LocalFieldLagSummary(GraphNodeViewModel reader)
    {
        if (reader.BaseDefinition.Kind != WorldFieldReadKind ||
            reader.Parameters?.FirstOrDefault(parameter => parameter.Id == "field")?.Value is not { ValueKind: JsonValueKind.String } value ||
            value.GetString()?.Trim() is not { Length: > 0 } name)
            return string.Empty;
        var snapshot = _document._rootSnapshot;
        var tree = LocalFieldScopes.Build(snapshot, "Root");
        if (LocalFieldScopes.ScopeOfPath(tree, _graphPath) is not { } scope) return string.Empty;
        var found = scope.VisibleKinds().FirstOrDefault(item => FieldName(item.Node) == name);
        var fluid = scope.VisibleFields().FirstOrDefault(item => WorldFieldTable.IsFluid(item.Field.Node.Kind.Value) && item.Field.Node.Name.Trim() == name);
        if ((found.Node ?? fluid.Field?.Node) is not { } field) return string.Empty;
        var text = LiberaFx.Services.Settings.LocalizationService.Shared;
        var fluids = WorldFieldTable.FluidsBehind((found.Scope ?? fluid.Scope).Container!.ChildGraph!, field.Id);
        if (fluids.Count > 0)
            return text.Get("LocalField.Lag.Fluid", LiberaFx.Services.Gpu.GpuFluidField.MinimumLatencyFrames, LiberaFx.Services.Gpu.GpuFluidField.MaximumLatencyFrames,
                Math.Round(fluids.Sum(LiberaFx.Services.Gpu.GpuFluidField.TransferBytesOf) / 1024.0, 1));
        if (field.Kind.Value == WorldFieldTable.GatherKind)
            return ParticleFieldLag(snapshot, field);
        if (WorldFieldTable.ReadsLines(field.Kind.Value))
            return text.Get("LocalField.Lag.PreviousFrame");
        return text.Get("LocalField.Lag.SameFrame");
    }

    /// <summary>The note of a fluid that pushes itself, also through others (#455). Empty for every other fluid.</summary>
    public string FluidLoopSummary(GraphNodeViewModel fluid)
    {
        if (!Pushed(fluid)) return string.Empty;
        return FluidPushes.InLoop(_document._rootSnapshot).Contains(fluid.Id)
            ? LiberaFx.Services.Settings.LocalizationService.Shared.Get("Fluid.InLoop") : string.Empty;

        bool Pushed(GraphNodeViewModel node) => Connections.Any(edge => edge.Target == node && edge.TargetPortId == FluidPushes.Pin) ||
            node.Parameters?.FirstOrDefault(parameter => parameter.Id == FluidPushes.Pin)?.Value is { ValueKind: JsonValueKind.String } name &&
            !string.IsNullOrWhiteSpace(name.GetString());
    }

    /// <summary>The fluids of the open graph that name a Field in Pushed by or Filled by which they cannot see (a wire counts before the name),
    /// with the key of the text that says so.</summary>
    internal IEnumerable<(Guid NodeId, string TextKey, string Fluid, string Field)> UnknownFluidFields(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes.Where(node => WorldFieldTable.IsFluid(node.Kind.Value)))
            foreach (var pin in FluidPushes.Pins)
                if (FluidPushes.Name(node, pin) is { Length: > 0 } name && !graph.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == pin) &&
                    !_document.ReadableFieldNames(node.Id).Contains(name, StringComparer.Ordinal))
                    yield return (node.Id, pin == FluidPushes.Pin ? "Fluid.PushedBy.Unknown" : "Fluid.FilledBy.Unknown", node.Name, name);
    }

    private static GraphSnapshot MapGraph(GraphSnapshot root, IReadOnlyList<Guid> path, Func<GraphSnapshot, GraphSnapshot> map)
    {
        if (path.Count == 0) return map(root);
        return root with
        {
            Nodes = root.Nodes.Select(node => node.Id == path[0] && node.ChildGraph is { } child
                ? node with { ChildGraph = MapGraph(child, path.Skip(1).ToArray(), map) } : node).ToArray()
        };
    }
}
