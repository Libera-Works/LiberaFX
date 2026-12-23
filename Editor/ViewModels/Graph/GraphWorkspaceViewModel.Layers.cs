using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Graph;

// World Field / World Topology / Effect Graph (world-layers.md §1.5). The World Field
// and World Topology graphs are the child graphs of hidden root containers, so opening
// one from the root overview cards is a navigation into that container; edits inside
// use the normal undo history.
public sealed partial class GraphWorkspaceViewModel
{
    public GraphLayer CurrentLayer => GraphLayers.LayerOf(_document._rootSnapshot, _document._graphPath);
    public bool IsFieldLayer => CurrentLayer == GraphLayer.Field;
    public bool IsTopologyLayer => CurrentLayer == GraphLayer.Topology;
    public bool IsAttributeLayer => CurrentLayer == GraphLayer.Attribute;
    public bool IsEffectLayer => CurrentLayer == GraphLayer.Effect;

    private bool _rootOverview;
    private bool _localFieldOverview;

    // The document's top level: World Field / World Topology / Effect Graph cards
    // (the Effect card holds the Local Field card). Not a graph of its own: the
    // Effect Graph stays the root snapshot, and the overview covers its canvas.
    public bool IsRootOverview => ReferenceEquals(_document, this) && _rootOverview && _graphPath.Count == 0 &&
        _navigationSpecializedNode is null && !IsInlineWorkspace;

    // A document window starts on the cards; history starts there too, so Back from
    // the first graph opened returns to the cards.
    public void StartAtRootOverview()
    {
        if (!ReferenceEquals(_document, this) || _graphPath.Count > 0) return;
        _rootOverview = true;
        _navigationHistory[_navigationIndex] = _navigationHistory[_navigationIndex] with { Overview = true };
        RefreshBreadcrumbs();
        RaiseLayerChanged();
    }

    public void ShowRootOverview()
    {
        if (!ReferenceEquals(_document, this)) { _document.ShowRootOverview(); return; }
        if (_graphPath.Count > 0 || _navigationSpecializedNode is not null) NavigateToGraph(0);
        if (_navigationSpecializedNode is not null) return;
        _rootOverview = true;
        _localFieldOverview = false;
        _drawOrderOverview = false;
        SelectNode(null);
        RecordNavigation();
        RaiseLayerChanged();
    }

    private void LeaveRootOverview()
    {
        if (!_rootOverview && !_localFieldOverview && !_drawOrderOverview) return;
        _rootOverview = false;
        _localFieldOverview = false;
        _drawOrderOverview = false;
        OnPropertyChanged(nameof(IsRootOverview));
        OnPropertyChanged(nameof(IsLocalFieldOverview));
        OnPropertyChanged(nameof(IsDrawOrderOverview));
        RaiseQualityLodPage();
    }

    // The Local Field screen: the scopes (root + Spawnable Groups) and their fields. Like the
    // root overview it covers the root canvas; the fields themselves are ordinary nodes.
    public bool IsLocalFieldOverview => ReferenceEquals(_document, this) && _localFieldOverview && _graphPath.Count == 0 &&
        _navigationSpecializedNode is null && !IsInlineWorkspace;

    public void ShowLocalFieldOverview()
    {
        if (!ReferenceEquals(_document, this)) { _document.ShowLocalFieldOverview(); return; }
        if (_graphPath.Count > 0 || _navigationSpecializedNode is not null) NavigateToGraph(0);
        if (_navigationSpecializedNode is not null) return;
        _rootOverview = false;
        _localFieldOverview = true;
        _drawOrderOverview = false;
        SelectNode(null);
        RecordNavigation();
        RaiseLayerChanged();
    }

    // Leaves any overview and shows an Effect Graph level (the graph that holds a field or particle).
    public void EnterScopeGraph(IReadOnlyList<Guid> path)
    {
        if (!ReferenceEquals(_document, this)) { _document.EnterScopeGraph(path); return; }
        LeaveRootOverview();
        if (path.Count > 0) NavigateToNode(path, Guid.Empty, frameSelection: false);
        else if (_graphPath.Count > 0 || _navigationSpecializedNode is not null) NavigateToGraph(0);
        RecordNavigation();
        RaiseLayerChanged();
    }

    public LocalFieldScope LocalFieldScopeTree() =>
        LocalFieldScopes.Build(_document.CreateSnapshot(), LiberaFx.Services.Settings.LocalizationService.Shared.Get("LocalField.RootScope"));

    // The fields a GPU particle can read: its own scope's, then its ancestors'.
    public IReadOnlyList<(LocalFieldScope Scope, LocalFieldEntry Field)> VisibleLocalFields(Guid particleId)
    {
        var snapshot = _document.CreateSnapshot();
        var tree = LocalFieldScopes.Build(snapshot, LiberaFx.Services.Settings.LocalizationService.Shared.Get("LocalField.RootScope"));
        return LocalFieldScopes.ScopeOf(tree, snapshot, particleId) is { } scope
            ? scope.VisibleFields().Where(item => item.Field.Node.Id != particleId).ToArray() : [];
    }

    // Shows a Local Field provider without a Flow of its own (Flow Map Field): its Local Field graph, node selected.
    public void OpenLocalFieldNode(IReadOnlyList<Guid> containerPath, Guid nodeId)
    {
        if (!ReferenceEquals(_document, this)) { _document.OpenLocalFieldNode(containerPath, nodeId); return; }
        EnterScopeGraph(containerPath);
        SelectNode(Nodes.FirstOrDefault(node => node.Id == nodeId));
    }

    // Summaries shown on the overview cards.
    public int WorldFieldCount => WorldFieldNames().Count;
    public int WorldTopologyCount => TopologyNames().Count;
    public int PointSetCount => PointSetNames().Count;
    // Local Field entries: Field kinds, fluids and Flow Map Fields of every scope's Local Field graph.
    public int LocalFieldProviderCount => CountFluids(_document._rootSnapshot);

    private static int CountFluids(GraphSnapshot graph) => graph.Nodes.Where(node => !GraphLayers.IsLayer(node.Kind))
        .Sum(node => (LiberaFx.Services.Gpu.GpuParticleEditorService.IsFluid(node.Kind) || FlowMapFieldSchema.Is(node.Kind) ||
                      LiberaFx.Converter.Cpu.WorldFieldTable.IsLocalKind(node.Kind.Value) ? 1 : 0) +
            (node.ChildGraph is { } child ? CountFluids(child) : 0));

    // #183: the World Topology Sources that read a Point Set (the Attribute card's arrow to World Topology), and the
    // particle systems that own a Topology Graph (listed on the World Topology card).
    public IReadOnlyList<string> PointSetTopologySources() =>
        TopologyLayer.PointSetSources(_document._rootSnapshot, PointSetSources().Select(item => item.Name));
    public IReadOnlyList<string> TopologyGraphOwners() => TopologyLayer.TopologyGraphOwners(_document._rootSnapshot);

    public bool HasLayer(GraphLayer layer) => layer == GraphLayer.Effect || GraphLayers.Find(_document.CreateSnapshot(), layer) is not null;

    // Opens a layer's graph, creating the layer (one undoable step) when the
    // document does not have it yet.
    public bool EnterLayer(GraphLayer layer)
    {
        if (!ReferenceEquals(_document, this)) return _document.EnterLayer(layer);
        if (layer == GraphLayer.Effect)
        {
            if (_graphPath.Count > 0 || _navigationSpecializedNode is not null) NavigateToGraph(0);
            LeaveRootOverview();
            RecordNavigation();
            RaiseLayerChanged();
            return true;
        }
        if (layer == CurrentLayer && _graphPath.Count == 1) return true;
        LeaveRootOverview();
        var before = CreateSnapshot();
        if (GraphLayers.Find(before, layer) is null)
        {
            if (IsReadOnly) return false;
            var after = GraphLayers.Ensure(before, layer, out _);
            ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after,
                layer switch
                {
                    GraphLayer.Field => "Add World Field graph",
                    GraphLayer.Topology => "Add World Topology graph",
                    _ => "Add Attribute graph"
                }));
        }
        var container = GraphLayers.Find(_rootSnapshot, layer)!;
        var previousKey = CurrentHierarchyKey;
        CacheCurrentHierarchy(previousKey);
        CreateSnapshot();
        HierarchyChanging?.Invoke(this, previousKey);
        _graphPath.Clear();
        _graphPath.Add(container.Id);
        RestoreHierarchy(container.ChildGraph!);
        RefreshBreadcrumbs();
        SetConnectionStatus("Messages.GraphLevelChanged");
        HierarchyChanged?.Invoke(this, CurrentHierarchyKey);
        RecordNavigation();
        RaiseLayerChanged();
        return true;
    }

    // A particle's Topology Graph (a hidden container inside the particle): created as one
    // undoable step the first time, then entered like any graph level.
    public bool EnterParticleTopology(IReadOnlyList<Guid> parentPath, Guid particleId) => EnterParticleGraph(parentPath, particleId,
        "Topology Graph", GraphLayers.ParticleTopology, particle => GraphLayers.EnsureParticleTopology(particle, out _));

    /// <summary>A CPU particle's Constraint graph (#193), created and entered in the same way.</summary>
    public bool EnterParticleConstraint(IReadOnlyList<Guid> parentPath, Guid particleId) => EnterParticleGraph(parentPath, particleId,
        "Constraint", GraphLayers.ParticleConstraint, particle => GraphLayers.EnsureParticleConstraint(particle, out _));

    /// <summary>Opens the Constraint graph of the CPU particle the open graph belongs to (MCP "constraint").</summary>
    public bool EnterCurrentParticleConstraint()
    {
        if (!ReferenceEquals(_document, this)) return _document.EnterCurrentParticleConstraint();
        var root = CreateSnapshot();
        for (var depth = _graphPath.Count; depth > 0; --depth)
            if (GraphAt(root, [.. _graphPath.Take(depth - 1)])?.Nodes.FirstOrDefault(node => node.Id == _graphPath[depth - 1]) is { } owner &&
                CpuParticleSchema.IsContainer(owner.Kind))
                return EnterParticleConstraint([.. _graphPath.Take(depth - 1)], owner.Id);
        throw new InvalidOperationException("Open a CPU Particle first: the Constraint graph belongs to one particle system.");
    }

    private bool EnterParticleGraph(IReadOnlyList<Guid> parentPath, Guid particleId, string title,
        Func<GraphNodeSnapshot, GraphNodeSnapshot?> find, Func<GraphNodeSnapshot, GraphNodeSnapshot> ensure)
    {
        if (!ReferenceEquals(_document, this)) return _document.EnterParticleGraph(parentPath, particleId, title, find, ensure);
        var before = CreateSnapshot();
        var particle = GraphAt(before, parentPath)?.Nodes.FirstOrDefault(node => node.Id == particleId)
            ?? throw new ArgumentException("The particle is not in that graph.", nameof(particleId));
        if (find(particle) is null)
        {
            var added = ensure(particle);
            if (IsReadOnly) return false;
            ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, MapNode(before, particleId, _ => added), $"Add {particle.Name}: {title}"));
        }
        var container = find(GraphAt(_rootSnapshot, parentPath)!.Nodes.First(node => node.Id == particleId))!;
        LeaveRootOverview();
        NavigateToNode([.. parentPath, particleId, container.Id], Guid.Empty, frameSelection: false);
        RaiseLayerChanged();
        return _graphPath.Count == parentPath.Count + 2 && _graphPath[^1] == container.Id;
    }

    // World Field, World Topology, the Attribute Graph (#106) and particle Topology Graphs show the
    // top-to-bottom card flow; the graph inside a card (Custom Topology, Point Attributes) is a node canvas.
    public bool IsLayerFlow => ReferenceEquals(_document, this) && !IsInlineWorkspace && _navigationSpecializedNode is null &&
        CurrentLayer is GraphLayer.Field or GraphLayer.Topology or GraphLayer.Attribute or GraphLayer.LocalField or GraphLayer.Constraint;

    public bool IsConstraintLayer => CurrentLayer == GraphLayer.Constraint;

    public bool IsParticleTopologyGraph => GraphLayers.IsParticleTopologyPath(_document._rootSnapshot, _document._graphPath);

    // The Topology Output names of a particle's Topology Graph (for its Flow card).
    public IReadOnlyList<string> ParticleTopologyNames(Guid particleId) =>
        FindSnapshotNode(_document.CreateSnapshot(), particleId) is { } particle ? TopologyLayer.ParticleNames(particle) : [];

    /// <summary>A particle's Constraint Solver and the number of its Constraint Shapes (for its Flow card).</summary>
    public (GraphNodeSnapshot? Solver, int Shapes) ParticleConstraint(Guid particleId)
    {
        var cards = FindSnapshotNode(_document.CreateSnapshot(), particleId) is { } particle
            ? GraphLayers.ParticleConstraint(particle)?.ChildGraph?.Nodes ?? [] : [];
        return (cards.FirstOrDefault(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleConstraintSolver"),
            cards.Count(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleConstraintShape"));
    }

    private static GraphNodeSnapshot? FindSnapshotNode(GraphSnapshot scope, Guid id)
    {
        foreach (var node in scope.Nodes)
        {
            if (node.Id == id) return node;
            if (node.ChildGraph is { } child && FindSnapshotNode(child, id) is { } found) return found;
        }
        return null;
    }

    internal void RaiseLayerChanged()
    {
        OnPropertyChanged(nameof(IsParticleTopologyGraph));
        OnPropertyChanged(nameof(IsLayerFlow));
        OnPropertyChanged(nameof(IsRootOverview));
        OnPropertyChanged(nameof(IsLocalFieldOverview));
        OnPropertyChanged(nameof(IsDrawOrderOverview));
        RaiseQualityLodPage();
        OnPropertyChanged(nameof(WorldFieldCount));
        OnPropertyChanged(nameof(WorldTopologyCount));
        OnPropertyChanged(nameof(PointSetCount));
        OnPropertyChanged(nameof(IsAttributeLayer));
        OnPropertyChanged(nameof(LocalFieldProviderCount));
        OnPropertyChanged(nameof(CurrentLayer));
        OnPropertyChanged(nameof(IsFieldLayer));
        OnPropertyChanged(nameof(IsLocalFieldLayer));
        OnPropertyChanged(nameof(IsLocalTopologyGraph));
        OnPropertyChanged(nameof(IsTopologyLayer));
        OnPropertyChanged(nameof(IsEffectLayer));
        OnPropertyChanged(nameof(EffectTags));
    }

    // Effect-level tags: stored on the Field layer container.
    // World Field (#82 W2): Add Node ▸ Field ▸ ◇ name lists the Fields of this
    // document's World Field graph; an effect may read only those (world-layers.md §5.1).
    public static readonly GraphNodeKind WorldFieldReadKind = new("CpuParticleWorldField");

    /// <summary>The Scene Depth Fields of the World Field graph (W7c), which Collide reads.</summary>
    public IReadOnlyList<string> SceneDepthNames() =>
        (GraphLayers.Find(IsFieldLayer ? _document.CreateSnapshot() : _document._rootSnapshot, GraphLayer.Field)?.ChildGraph?.Nodes ?? [])
            .Where(node => node.Kind.Value == "WorldFieldSceneDepth")
            .Select(node => node.Parameters?.FirstOrDefault(parameter => parameter.Id == "fieldName")?.Value is { ValueKind: System.Text.Json.JsonValueKind.String } value
                ? value.GetString()?.Trim() ?? "" : "")
            .Where(name => name.Length > 0).Distinct(StringComparer.Ordinal).ToArray();

    public IReadOnlyList<string> WorldFieldNames() =>
        // Outside the World Field graph its container in the root snapshot is current; avoid a full snapshot.
        (GraphLayers.Find(IsFieldLayer ? _document.CreateSnapshot() : _document._rootSnapshot, GraphLayer.Field)?.ChildGraph?.Nodes ?? [])
            .Where(node => LiberaFx.Converter.Cpu.WorldFieldTable.IsFieldKind(node.Kind.Value))
            .Select(node => node.Parameters?.FirstOrDefault(parameter => parameter.Id == "fieldName")?.Value is { ValueKind: System.Text.Json.JsonValueKind.String } value
                ? value.GetString()?.Trim() ?? "" : "")
            .Where(name => name.Length > 0).Distinct(StringComparer.Ordinal).OrderBy(name => name, StringComparer.Ordinal).ToArray();

    public GraphNodeViewModel CreateWorldFieldNode(string name, double? x = null, double? y = null)
    {
        if (!WorldFieldNames().Contains(name, StringComparer.Ordinal) && !VisibleLocalFieldNames().Contains(name, StringComparer.Ordinal))
            throw new InvalidOperationException($"Field '{name}' is not in this effect's World Field graph.");
        return CreateNodeCore(WorldFieldReadKind, x, y, false,
            [new NodeParameterSnapshot("field", "string", System.Text.Json.JsonSerializer.SerializeToElement(name))]);
    }

    // Ribbon (#82 W3): Add Node ▸ Topology ▸ ◆ name lists the Topology Outputs of this document.
    // #202: Local Topologies of scopes the open graph cannot see are left out.
    public IReadOnlyList<string> TopologyNames()
    {
        var root = IsTopologyLayer ? _document.CreateSnapshot() : _document._rootSnapshot;
        return !TopologyLayer.HasLocalTopology(root) ? TopologyLayer.Names(root)
            : TopologyLayer.VisibleNames(root, LocalFieldScopes.ScopeOfPath(LocalFieldScopes.Build(root, "Root"), _document._graphPath));
    }

    // Point Sets (point-sets-attributes.md): the Point Set Outputs of the Attribute Graph.
    // The root Attribute card's list (#106): each Point Set Output's name and its source node (null when unwired).
    public IReadOnlyList<(string Name, GraphNodeSnapshot? Source)> PointSetSources()
    {
        var root = IsAttributeLayer ? _document.CreateSnapshot() : _document._rootSnapshot;
        if (GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is not { } graph) return [];
        graph = ShapeCards.Expand(graph);
        var list = new List<(string, GraphNodeSnapshot?)>();
        foreach (var output in graph.Nodes.Where(node => node.Kind.Value == LiberaFx.Converter.Cpu.PointSetTable.OutputKind))
        {
            var name = LiberaFx.Converter.Cpu.PointSetTable.EffectiveValue(output, "name").GetString()?.Trim() ?? "";
            if (name.Length == 0) continue;
            GraphNodeSnapshot? source = null;
            try { source = LiberaFx.Converter.Cpu.PointSetTable.Source(graph, output.Id)?.Source; }
            catch (InvalidDataException) { } // listed without a source; compiling reports why the source is invalid
            list.Add((name, source));
        }
        return list;
    }

    /// <summary>#107 user attribute columns the Point Attributes cards declare, and those a source card brings (invalid ones are skipped).</summary>
    public IReadOnlyList<PointAttributeColumns.Column> PointAttributeColumnList()
    {
        var root = IsAttributeLayer ? _document.CreateSnapshot() : _document._rootSnapshot;
        if (GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is not { } graph) return [];
        var columns = new List<PointAttributeColumns.Column>();
        foreach (var card in graph.Nodes.Where(node => node.Kind.Value == LiberaFx.Converter.Cpu.PointSetTable.AttributesKind))
        {
            IReadOnlyList<PointAttributeColumns.Column> declared;
            try { declared = PointAttributeColumns.Of(card); }
            catch (InvalidDataException) { continue; }
            foreach (var column in declared)
                if (columns.All(known => known.Name != column.Name)) columns.Add(column);
        }
        foreach (var card in graph.Nodes)
        {
            if (LiberaFx.Converter.Cpu.BakedPointSources.Find(card.Kind.Value) is not { } source) continue;
            try
            {
                foreach (var column in source.Points(card, card.Name).Columns)
                    if (columns.All(known => known.Name != column.Name)) columns.Add(column);
            }
            catch (InvalidDataException) { } // an unfinished card; compiling says what it needs
        }
        // #193: Event Points of broken links gives each point its link's two ends.
        if (graph.Nodes.Any(node => node.Kind.Value == LiberaFx.Converter.Cpu.PointSetTable.EventsKind &&
                LiberaFx.Converter.Cpu.PointSetTable.EffectiveValue(node, "events").GetString() == LiberaFx.Converter.Cpu.PointSetTable.BrokenEventsValue))
            foreach (var name in new[] { LiberaFx.Converter.Cpu.PointSetTable.PointAColumn, LiberaFx.Converter.Cpu.PointSetTable.PointBColumn })
                if (columns.All(known => known.Name != name)) columns.Add(new PointAttributeColumns.Column(name, 1));
        return columns;
    }

    /// <summary>The names Event Points can read: the scope's particle systems, for broken links (#193) also its constrained Point Sets, for spray (#399) its waters.</summary>
    public IReadOnlyList<string> EventSourceNames(string events)
    {
        var root = IsAttributeLayer ? _document.CreateSnapshot() : _document._rootSnapshot;
        if (events == LiberaFx.Converter.Cpu.PointSetTable.SprayEventsValue)
            return LiberaFx.Services.Gpu.GpuPointSetSources.ScopeWaters(root).Select(node => node.Name).Distinct(StringComparer.Ordinal).ToArray();
        var names = LiberaFx.Converter.Cpu.WorldFieldTable.ScopeParticleSystems(root).Select(node => node.Name);
        return (events == LiberaFx.Converter.Cpu.PointSetTable.BrokenEventsValue ? names.Concat(LiberaFx.Converter.Cpu.PointSetTable.ConstrainedNames(root)) : names).Distinct(StringComparer.Ordinal).ToArray();
    }

    public IReadOnlyList<string> PointSetNames() =>
        LiberaFx.Converter.Cpu.PointSetTable.Names(IsAttributeLayer ? _document.CreateSnapshot() : _document._rootSnapshot);

    /// <summary>#155: Add Node ▸ ◆ name: a Direct Draw whose Direct Ribbon Renderer card draws the topology.</summary>
    public GraphNodeViewModel CreateTopologyDrawNode(string name, double? x = null, double? y = null)
    {
        if (!TopologyNames().Contains(name, StringComparer.Ordinal))
            throw new InvalidOperationException($"Topology '{name}' is not in this effect's World Topology graph.");
        return CreateDirectRibbonNode([new NodeParameterSnapshot(TopologyLayer.DrawParameter, "string",
            System.Text.Json.JsonSerializer.SerializeToElement(name))], out _, x, y);
    }

    /// <summary>
    /// #155: a Direct Draw with one Direct Ribbon Renderer card holding <paramref name="cardParameters"/> (its ◆ topology,
    /// texture...); without a topology the card draws the point list wired to the Direct Draw's Points pin for it.
    /// </summary>
    public GraphNodeViewModel CreateDirectRibbonNode(IReadOnlyList<NodeParameterSnapshot> cardParameters, out Guid card,
        double? x = null, double? y = null)
    {
        var child = DirectDrawSchema.CreateRibbonChild("", out card);
        var id = card;
        child = child with { Nodes = child.Nodes.Select(node => node.Id != id ? node : node with
        {
            Parameters = [.. (node.Parameters ?? []).Where(parameter => cardParameters.All(item => item.Id != parameter.Id)), .. cardParameters]
        }).ToArray() };
        return CreateNodeCore(DirectDrawSchema.Kind, x, y, false, childGraph: child);
    }

    /// <summary>Named entries of Add Node: ◇ Fields and ◆ topologies of this document.</summary>
    public IReadOnlyList<NamedNodePreset> NamedNodePresets() =>
        [.. VisibleLocalFieldNames().Concat(WorldFieldNames()).Distinct(StringComparer.Ordinal).Select(name => new NamedNodePreset(NamedNodePreset.Field, name)),
         .. TopologyNames().Select(name => new NamedNodePreset(NamedNodePreset.Topology, name)),
         // Built-in Procedural Material presets (post-process.md §1.4), where a Procedural Material can be added.
         .. AvailableNodeDefinitions.Any(definition => definition.Kind == NamedNodePreset.MaterialKind)
             ? ProceduralResourceSchema.MaterialPresets.Select(name => new NamedNodePreset(NamedNodePreset.Material, name))
             : [],
         // #165: External Points that read bones, under the name people look for.
         .. IsAttributeLayer ? [new NamedNodePreset(NamedNodePreset.Bones, "Bones")] : Array.Empty<NamedNodePreset>()];

    /// <summary>#165: an External Points card that reads bones and sockets of the character the effect is placed on.</summary>
    public GraphNodeViewModel CreateBonePoints(double? x = null, double? y = null)
    {
        static NodeParameterSnapshot Text(string id, string value) => new(id, "string", System.Text.Json.JsonSerializer.SerializeToElement(value));
        var node = CreateNodeCore(NamedNodePreset.BonesKind, x, y, false, [Text("source", "bones"), Text("slot", "Bones")],
            name: LiberaFx.Services.Settings.LocalizationService.Shared.Get("PointSet.Preset.Bones"));
        SelectNode(node);
        return node;
    }

    /// <summary>A Procedural Material whose recipe is the built-in preset (an ordinary, editable copy).</summary>
    public GraphNodeViewModel CreateMaterialPresetNode(string preset, double? x = null, double? y = null)
    {
        var recipe = ProceduralResourceSchema.MaterialPreset(preset);
        // New stage ids: the preset's own are the same in every material made from it.
        var ids = Guid.NewGuid();
        var node = CreateNodeCore(NamedNodePreset.MaterialKind, x, y, false,
            ProceduralPixelGraph.OwnerParameters(NamedNodePreset.MaterialKind, recipe),
            ProceduralPixelGraph.FromRecipe(recipe, ids, ownStages: false));
        node.Name = LiberaFx.Services.Settings.LocalizationService.Shared.Get(ProceduralResourceSchema.MaterialPresetKey(preset));
        return node;
    }

    public GraphNodeViewModel CreatePresetNode(NamedNodePreset preset, double? x = null, double? y = null) => preset.Kind switch
    {
        NamedNodePreset.Field => CreateWorldFieldNode(preset.Name, x, y),
        NamedNodePreset.Topology => CreateTopologyDrawNode(preset.Name, x, y),
        NamedNodePreset.Material => CreateMaterialPresetNode(preset.Name, x, y),
        NamedNodePreset.Bones => CreateBonePoints(x, y),
        _ => throw new InvalidOperationException($"Unknown node preset '{preset.Kind}'.")
    };

    public IReadOnlyList<string> EffectTags => GraphLayers.ReadTags(GraphLayers.Find(_document._rootSnapshot, GraphLayer.Field));

    public void SetEffectTags(IEnumerable<string> tags)
    {
        if (!ReferenceEquals(_document, this)) { _document.SetEffectTags(tags); return; }
        if (IsReadOnly) throw new InvalidOperationException("The graph is read-only.");
        var before = CreateSnapshot();
        var withLayer = GraphLayers.Ensure(before, GraphLayer.Field, out var container);
        var parameters = GraphLayers.WithTags(container.Parameters, tags);
        var after = withLayer with
        {
            Nodes = withLayer.Nodes.Select(node => node.Id == container.Id ? node with { Parameters = parameters } : node).ToArray()
        };
        if (GraphSnapshot.ContentEquals(before, after)) return;
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, "Edit effect tags"));
        OnPropertyChanged(nameof(EffectTags));
    }

    // W6-3: the "GPU 読み戻し" badge of a Collect Libera Particles node (world-layers.md §11), and of a
    // Collect Libera Fluids node (field-kinds.md §7.1).
    public string FieldReadbackSummary(GraphNodeViewModel node)
    {
        var collector = new GraphNodeSnapshot(node.Id, node.BaseDefinition.Kind, node.Name, 0, 0, node.BaseDefinition.PortType,
            node.BaseDefinition.PortCategory, Parameters: node.Parameters);
        if (collector.Kind.Value == LiberaFx.Converter.Cpu.WorldFieldTable.GatherKind)
            return ParticleFieldLag(_document._rootSnapshot, collector);
        var sources = LiberaFx.Services.Gpu.GpuFieldReadback.Sources(_document._rootSnapshot, collector);
        if (collector.Kind.Value == "WorldFieldCollectFluids")
        {
            const int low = LiberaFx.Services.Gpu.GpuFluidField.MinimumLatencyFrames, high = LiberaFx.Services.Gpu.GpuFluidField.MaximumLatencyFrames;
            var fluidKilobytes = Math.Round(sources.Sum(LiberaFx.Services.Gpu.GpuFluidField.TransferBytesOf) / 1024.0, 1);
            return sources.Count == 0
                ? LiberaFx.Services.Settings.LocalizationService.Shared.Get("Field.FluidReadback.Hint", low, high,
                    LiberaFx.Services.Gpu.GpuFluidField.MaxCells * LiberaFx.Services.Gpu.GpuFluidField.CellBytes / 1024)
                : LiberaFx.Services.Settings.LocalizationService.Shared.Get("Field.FluidReadback.Badge", low, high, fluidKilobytes, sources.Count);
        }
        var systems = sources.Count;
        var kilobytes = Math.Round(LiberaFx.Services.Gpu.GpuFieldReadback.TransferBytes / 1024.0 * Math.Max(systems, 1), 1);
        return systems == 0
            ? LiberaFx.Services.Settings.LocalizationService.Shared.Get("Field.Readback.Hint", LiberaFx.Services.Gpu.GpuFieldReadback.MinimumLatencyFrames,
                LiberaFx.Services.Gpu.GpuFieldReadback.MaximumLatencyFrames, kilobytes)
            : LiberaFx.Services.Settings.LocalizationService.Shared.Get("Field.Readback.Badge", LiberaFx.Services.Gpu.GpuFieldReadback.MinimumLatencyFrames,
                LiberaFx.Services.Gpu.GpuFieldReadback.MaximumLatencyFrames, kilobytes, systems);
    }

    // #140: a Particle Points / Topology Points node of GPU particles: GPU readers see the previous frame; CPU readers
    // (if any) read it back 2-3 frames late. Empty for CPU sources (their readers see the previous frame, as documented).
    public string PointSetSourceLag(GraphNodeViewModel node)
    {
        var source = new GraphNodeSnapshot(node.Id, node.BaseDefinition.Kind, node.Name, 0, 0, node.BaseDefinition.PortType,
            node.BaseDefinition.PortCategory, Parameters: node.Parameters);
        var text = LiberaFx.Services.Settings.LocalizationService.Shared;
        return LiberaFx.Services.Gpu.GpuPointSetSources.Lag(_document._rootSnapshot, source) switch
        {
            null => string.Empty,
            { ReadBack: false } => text.Get("PointSet.Gpu.Lag"),
            { Kilobytes: var kilobytes } => text.Get("PointSet.Gpu.Readback", LiberaFx.Services.Gpu.GpuPointSetSources.MinimumLatencyFrames,
                LiberaFx.Services.Gpu.GpuPointSetSources.MaximumLatencyFrames, kilobytes)
        };
    }

    // #120 §10.6: a Particle Field's lag (and its Local readers'): CPU source 1 frame, GPU source readback 2-3 frames.
    internal static string ParticleFieldLag(GraphSnapshot root, GraphNodeSnapshot gather)
    {
        var text = LiberaFx.Services.Settings.LocalizationService.Shared;
        var (found, gpu, kilobytes) = LiberaFx.Services.Gpu.GpuParticleFieldBinding.Lag(root, gather);
        return !found ? text.Get("Field.Gather.NoSystem")
            : !gpu ? text.Get("Field.Gather.Cpu")
            : text.Get("Field.Gather.Gpu", LiberaFx.Services.Gpu.GpuParticleFieldBinding.MinimumLatencyFrames,
                LiberaFx.Services.Gpu.GpuParticleFieldBinding.MaximumLatencyFrames, kilobytes);
    }

    public IReadOnlyList<string> NodeTags(Guid nodeId) =>
        GraphLayers.ReadTags(Nodes.FirstOrDefault(node => node.Id == nodeId) is { } node
            ? new GraphNodeSnapshot(node.Id, node.BaseDefinition.Kind, node.Name, 0, 0, node.BaseDefinition.PortType,
                node.BaseDefinition.PortCategory, Parameters: node.Parameters)
            : null);

    // Node tags on a node of the current graph.
    public void SetNodeTags(Guid nodeId, IEnumerable<string> tags)
    {
        if (IsReadOnly) throw new InvalidOperationException("The graph is read-only.");
        var node = Nodes.FirstOrDefault(item => item.Id == nodeId)
            ?? throw new ArgumentException("The node is not in the current graph.", nameof(nodeId));
        var parameters = GraphLayers.WithTags(node.Parameters, tags);
        var before = _document.CreateSnapshot();
        var after = MapNode(before, nodeId, item => item with { Parameters = parameters });
        if (GraphSnapshot.ContentEquals(before, after)) return;
        ExecuteEdit(new ReplaceGraphSnapshotCommand(_document, before, after, $"Edit {node.Name}: tags"));
    }

    private static GraphSnapshot MapNode(GraphSnapshot scope, Guid id, Func<GraphNodeSnapshot, GraphNodeSnapshot> map) => scope with
    {
        Nodes = scope.Nodes.Select(node => node.Id == id ? map(node)
            : node.ChildGraph is { } child ? node with { ChildGraph = MapNode(child, id, map) } : node).ToArray()
    };
}

/// <summary>An Add Node entry for one named thing of the document (a Field or a topology).</summary>
public sealed record NamedNodePreset(string Kind, string Name)
{
    public const string Field = "field";
    public const string Topology = "topology";
    /// <summary>A built-in Procedural Material preset (Name = its id, e.g. builtin:distortion-ring).</summary>
    public const string Material = "material";
    /// <summary>#165: External Points with From = Bones and sockets.</summary>
    public const string Bones = "bones";
    public static readonly GraphNodeKind BonesKind = new(LiberaFx.Converter.Cpu.PointSetTable.ExternalPointsKind);
    public static readonly GraphNodeKind MaterialKind = new(ProceduralResourceSchema.MaterialId);
    public GraphNodeKind NodeKind => Kind == Field ? GraphWorkspaceViewModel.WorldFieldReadKind : Kind == Material ? MaterialKind : Kind == Bones ? BonesKind : DirectDrawSchema.Kind;
    public string Identifier => Kind + ":" + Name;

    public static NamedNodePreset? Parse(string identifier) =>
        identifier.IndexOf(':') is var colon and > 0 && identifier[..colon] is Field or Topology or Material or Bones
            ? new(identifier[..colon], identifier[(colon + 1)..]) : null;
}
