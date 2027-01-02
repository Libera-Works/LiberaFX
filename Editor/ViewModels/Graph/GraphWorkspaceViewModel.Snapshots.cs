using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    // #141: the saved asset's identity (GraphSnapshot.AssetId). Document state outside the undo history: undo never
    // takes it away, and every snapshot carries it.
    public Guid? AssetId { get; set; }

    // #395: the names of the lines in the project's file, outside the undo history in the same way.
    public LiberaFx.Converter.Language.EffectLines? Lines { get; set; }

    public GraphSnapshot CreateSnapshot()
    {
        if (!ReferenceEquals(_document, this))
        {
            return _document.CreateSnapshot();
        }
        if (_restoringGraph)
        {
            return _rootSnapshot;
        }

        var level = CreateCurrentSnapshot();
        if (ReferenceEquals(_written.Root, _rootSnapshot) && ReferenceEquals(_written.Level, level) && _rootSnapshot.AssetId == AssetId && ReferenceEquals(_rootSnapshot.Lines, Lines))
            return _rootSnapshot;
        var current = level with
        {
            AutoDestroyWhenIdle = GetCurrentGraph().AutoDestroyWhenIdle
        };
        var replaced = ReplaceGraph(_rootSnapshot, _graphPath, 0, current);
        _rootSnapshot = replaced with
        {
            ResourceIdentities = _rootSnapshot.ResourceIdentities,
            TargetEngines = _rootSnapshot.TargetEngines,
            SortGroups = _rootSnapshot.SortGroups,
            LodLevels = _rootSnapshot.LodLevels,
            FixedStepRate = _rootSnapshot.FixedStepRate,
            FixedStepMaxSteps = _rootSnapshot.FixedStepMaxSteps,
            Seed = _rootSnapshot.Seed,
            GameTags = _rootSnapshot.GameTags,
            CurveLut = _rootSnapshot.CurveLut,
            PreviewRange = _rootSnapshot.PreviewRange,
            PreviewMotion = _rootSnapshot.PreviewMotion,
            AssetId = AssetId,
            Lines = Lines
        };
        _written = (_rootSnapshot, level);
        return _rootSnapshot;
    }

    private (GraphSnapshot? Root, GraphSnapshot? Level) _written; // the document that has the open graph as it was then
    private GraphSnapshot? _level;

    /// <summary>The graph on the canvas as an effect of its own: with the containers that no canvas shows, and with the World and
    /// Attribute graphs of the document, which any scope can read.</summary>
    public GraphSnapshot CreateCompileSnapshot()
    {
        var root = _document.CreateSnapshot();
        var level = GraphLayers.KeepHidden(CreateCurrentSnapshot(), GraphAt(root, _graphPath));
        return level with
        {
            Nodes = [.. level.Nodes, .. GraphLayers.Containers(root).Where(layer => level.Nodes.All(node => node.Id != layer.Id))],
            AutoDestroyWhenIdle = AutoDestroyWhenIdle, FixedStepRate = FixedStepRate, FixedStepMaxSteps = FixedStepMaxSteps
        };
    }

    // A node that did not change gives the same object again: an edit asks for the whole graph several times, and what compares two states of it sees at once what is equal.
    private static GraphNodeSnapshot SnapshotOf(GraphNodeViewModel node)
    {
        var definition = node.BaseDefinition;
        if (node.LastSnapshot is { } last && last.X.Equals(node.X) && last.Y.Equals(node.Y) && ReferenceEquals(last.Parameters, node.Parameters) && last.Name == node.Name &&
            ReferenceEquals(last.ChildGraph, node.ChildGraph) && ReferenceEquals(last.Curve, node.Curve) && ReferenceEquals(last.GroupAsset, node.GroupAsset) &&
            ReferenceEquals(last.GroupOverrides, node.GroupOverrides) && ReferenceEquals(last.SignalKeys, node.SignalKeys) && last.ExpressionOwner == node.ExpressionOwner &&
            last.ReadsParameter == node.ReadsParameter && last.ConstantKind == node.ConstantKind && last.IsPolymorphic == node.IsPolymorphic &&
            last.Kind == definition.Kind && last.PortType == definition.PortType && last.PortCategory == definition.PortCategory) return last;
        return node.LastSnapshot = new(
            node.Id,
            definition.Kind,
            node.Name,
            node.X,
            node.Y,
            definition.PortType,
            definition.PortCategory,
            node.Curve,
            node.ChildGraph,
            node.Parameters,
            node.GroupAsset,
            node.IsPolymorphic,
            node.GroupOverrides) { SignalKeys = node.SignalKeys, ExpressionOwner = node.ExpressionOwner, ReadsParameter = node.ReadsParameter, ConstantKind = node.ConstantKind };
    }

    /// <summary>How often a whole graph was read, and how often one was looked through for its types and problems. Tests hold them, as times say little on a busy machine.</summary>
    internal static int SnapshotsMade { get; private set; }
    internal static int GraphsChecked { get; private set; }

    public GraphSnapshot CreateCurrentSnapshot()
    {
        var currentGraph = GetCurrentGraph();
        // As long as nothing changed it is the same object, and who has worked on it sees that.
        if (_level is { } last && IsShown(last) && With(last.Nodes, last.Connections) == last) return last;
        SnapshotsMade++;
        return _level = With(Nodes.Select(SnapshotOf).ToArray(), Connections.Select(connection => connection.Snapshot).ToArray());

        GraphSnapshot With(IReadOnlyList<GraphNodeSnapshot> nodes, IReadOnlyList<GraphConnectionSnapshot> connections) => new(nodes, connections, currentGraph.ExposedItems)
        {
            WarmupTime = currentGraph.WarmupTime,
            WarmupFps = currentGraph.WarmupFps,
            RenderView = currentGraph.RenderView,
            GroupPlaces = currentGraph.GroupPlaces,
            Code = currentGraph.Code
        };
    }

    private bool IsShown(GraphSnapshot level)
    {
        if (level.Nodes.Count != Nodes.Count || level.Connections.Count != Connections.Count) return false;
        for (var index = 0; index < Nodes.Count; index++) if (!ReferenceEquals(SnapshotOf(Nodes[index]), level.Nodes[index])) return false;
        for (var index = 0; index < Connections.Count; index++) if (!ReferenceEquals(Connections[index].Snapshot, level.Connections[index])) return false;
        return true;
    }

    // The replacement comes from a canvas, and no canvas shows the hidden containers (Field / Topology layers, a particle's Connect): they stay.
    private static GraphSnapshot ReplaceGraph(GraphSnapshot root, IReadOnlyList<Guid> path, int depth, GraphSnapshot replacement)
    {
        if (depth == path.Count)
        {
            return GraphLayers.KeepHidden(replacement, root);
        }

        var found = false;
        var nodes = root.Nodes.Select(node =>
        {
            if (node.Id != path[depth] || node.ChildGraph is null)
            {
                return node;
            }

            found = true;
            return node with { ChildGraph = ReplaceGraph(node.ChildGraph, path, depth + 1, replacement) };
        }).ToArray();
        if (!found)
        {
            throw new InvalidOperationException("The graph hierarchy no longer exists.");
        }

        var changed = nodes.Single(node => node.Id == path[depth]);
        var connections = root.Connections;
        if (ParticleEmission.IsContainer(changed.Kind))
        {
            var definition = SpawnableGroupSchema.Effective(GraphNodeDefinition.All.Single(item => item.Kind == changed.Kind), changed.ChildGraph);
            var inputs = definition.InputPorts!.Select(port => port.Id).ToHashSet();
            var outputs = definition.OutputPorts!.Select(port => port.Id).ToHashSet();
            connections = connections.Where(edge =>
                (edge.TargetNodeId != changed.Id || edge.TargetPortId is { } input && inputs.Contains(input)) &&
                (edge.SourceNodeId != changed.Id || edge.SourcePortId is { } output && outputs.Contains(output))).ToArray();
        }
        else if (changed.Kind == GraphNodeKind.SpawnableGroup)
        {
            var valid = changed.ChildGraph!.Nodes.Where(node =>
                    SpawnableGroupSchema.IsInput(node.Kind) || SpawnableGroupSchema.IsSignalInput(node.Kind))
                .Select(node => SpawnableGroupSchema.PortId(node.Id)).Append("spawn").Append(SpawnableGroupSchema.PausedPortId).ToHashSet(StringComparer.Ordinal);
            // #262: the built-in Instance Matrix pin (absent on an Effect node's copy, which uses its Matrix pin).
            if (EffectNodeSchema.MatrixInput(changed.ChildGraph) is null) valid.Add(InstanceMatrixLowering.PortId);
            connections = root.Connections.Where(edge => edge.TargetNodeId != changed.Id ||
                edge.TargetPortId is not null && valid.Contains(edge.TargetPortId)).ToArray();
            var validOutputs = changed.ChildGraph.Nodes.Where(node =>
                    SpawnableGroupSchema.IsOutput(node.Kind) || SpawnableGroupSchema.IsSignalOutput(node.Kind))
                .Select(node => SpawnableGroupSchema.OutputPortId(node.Id)).Concat(["then", "destroy"]).ToHashSet();
            connections = connections.Where(edge => edge.SourceNodeId != changed.Id ||
                edge.SourcePortId is not null && validOutputs.Contains(edge.SourcePortId)).ToArray();
        }
        else if (changed.Kind == GraphNodeKind.GraphGroup || ParticleEmission.IsStage(changed.Kind))
        {
            var validInputs = changed.ChildGraph!.Nodes.Where(node => GroupBoundarySchema.IsInput(node.Kind))
                .Select(node => GroupBoundarySchema.InputPortId(node.Id)).ToHashSet(StringComparer.Ordinal);
            var validOutputs = changed.ChildGraph.Nodes.Where(node => GroupBoundarySchema.IsOutput(node.Kind))
                .Select(node => GroupBoundarySchema.OutputPortId(node.Id)).ToHashSet(StringComparer.Ordinal);
            connections = connections.Where(edge =>
                (edge.TargetNodeId != changed.Id || edge.TargetPortId is not null && validInputs.Contains(edge.TargetPortId)) &&
                (edge.SourceNodeId != changed.Id || edge.SourcePortId is not null && validOutputs.Contains(edge.SourcePortId))).ToArray();
        }
        return root with { Nodes = nodes, Connections = connections };
    }

    private static GraphSnapshot CloneGraph(GraphSnapshot source) => CloneGraph(source, new Dictionary<Guid, Guid>());

    // `ids` receives old id -> new id for every node of the clone, at every depth.
    private static GraphSnapshot CloneGraph(GraphSnapshot source, Dictionary<Guid, Guid> ids)
    {
        void Collect(GraphSnapshot graph)
        {
            foreach (var node in graph.Nodes)
            {
                ids.Add(node.Id, Guid.NewGuid());
                if (node.ChildGraph is { } child) Collect(child);
            }
        }
        Collect(source);
        GraphSnapshot Clone(GraphSnapshot graph)
        {
            var clonedChildren = graph.Nodes.ToDictionary(node => node.Id, node => node.ChildGraph is null ? null : Clone(node.ChildGraph));
            var nodes = graph.Nodes.Select(node => node with
            {
                Id = ids[node.Id], Parameters = GpuParticleEditorService.RemapReferences(node, ids, cloneRendererIdentity: true),
                ChildGraph = clonedChildren[node.Id],
                ExpressionOwner = node.ExpressionOwner is { } eo && ids.TryGetValue(eo.NodeId, out var newOwnerId)
                    ? new ExpressionOwner(newOwnerId, graph.Nodes.FirstOrDefault(item => item.Id == eo.NodeId) is { } ownerSpec
                        ? SpawnableGroupSchema.RemapPort(ownerSpec, clonedChildren[ownerSpec.Id], eo.PortId)
                        : eo.PortId)
                    : node.ExpressionOwner,
                ReadsParameter = Remap(node.ReadsParameter, ids)
            }).ToArray();
            return graph with
            {
                Nodes = nodes, ExposedItems = GroupExposedItems.Remap(graph.ExposedItems, ids),
                Connections = graph.Connections.Select(connection => new GraphConnectionSnapshot(
                    ids[connection.SourceNodeId], ids[connection.TargetNodeId],
                    SpawnableGroupSchema.RemapPort(graph.Nodes.Single(node => node.Id == connection.TargetNodeId),
                        nodes.Single(node => node.Id == ids[connection.TargetNodeId]).ChildGraph, connection.TargetPortId),
                    SpawnableGroupSchema.RemapPort(graph.Nodes.Single(node => node.Id == connection.SourceNodeId),
                        nodes.Single(node => node.Id == ids[connection.SourceNodeId]).ChildGraph, connection.SourcePortId))).ToArray()
            };
        }
        return Clone(source);
    }

    internal static GraphSnapshot? GraphAt(GraphSnapshot root, IReadOnlyList<Guid> path)
    {
        GraphSnapshot? graph = root;
        foreach (var id in path) graph = graph?.Nodes.FirstOrDefault(node => node.Id == id)?.ChildGraph;
        return graph;
    }

    /// <summary>The graph that is open on this canvas, in a snapshot of the whole document.</summary>
    internal GraphSnapshot OpenLevel(GraphSnapshot document) =>
        GraphAt(document, _graphPath) ?? throw new InvalidOperationException("The graph hierarchy no longer exists.");

    /// <summary>One undoable step that puts <paramref name="level"/> in the place of the open graph of <paramref name="document"/>.</summary>
    internal void ReplaceLevel(GraphSnapshot document, GraphSnapshot level, string history) =>
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, document, ReplaceGraph(document, _graphPath, 0, level), history) { Canvas = [.. _graphPath] });

    private GraphSnapshot GetCurrentGraph()
    {
        var graph = _rootSnapshot;
        foreach (var id in _graphPath)
        {
            graph = graph.Nodes.First(node => node.Id == id).ChildGraph!;
        }

        return graph;
    }

    private void RefreshBreadcrumbs()
    {
        if (!_inlinePathExists) return; // the graph was removed, and nothing shows this path any more
        RaiseLayerChanged();
        OnPropertyChanged(nameof(IsRootGraph));
        OnPropertyChanged(nameof(IsRootOverview));
        OnPropertyChanged(nameof(IsLayerFlow));
        OnPropertyChanged(nameof(IsParticleTopologyGraph));
        OnPropertyChanged(nameof(CurrentLayer));
        OnPropertyChanged(nameof(IsFieldLayer));
        OnPropertyChanged(nameof(IsTopologyLayer));
        OnPropertyChanged(nameof(IsEffectLayer));
        OnPropertyChanged(nameof(IsReadOnly));
        OnPropertyChanged(nameof(IsCpuParticleOverview));
        OnPropertyChanged(nameof(IsCodeGraph));
        OnPropertyChanged(nameof(IsCanvasShown));
        OnPropertyChanged(nameof(ShowInlineNavigationBar));
        OnPropertyChanged(nameof(ShowTopNavigationBar));
        Breadcrumbs.Clear();
        // Document = the root overview cards; the next crumb names the graph (Effect Graph,
        // World Field, World Topology), then the nested groups.
        Breadcrumbs.Add(new GraphBreadcrumb(DocumentName, 0, Models.Appearance.EditorIcon.Document, IsOverview: true));
        var localization = LiberaFx.Services.Settings.LocalizationService.Shared;
        if (IsLocalFieldOverview)
            Breadcrumbs.Add(new GraphBreadcrumb(localization.Get("Layers.LocalField"), 0, Models.Appearance.EditorIcon.Group, IsLocalField: true));
        else if (IsLocalFieldLayer && _graphPath.Count > 0)
        {
            Breadcrumbs.Add(new GraphBreadcrumb(localization.Get("Layers.LocalField"), 0, Models.Appearance.EditorIcon.Group, IsLocalField: true));
            if (_graphPath.Count == 1 && LocalFieldScopeTree().Children.Count == 0)
                return;
            var scopeName = _graphPath.Count == 1
                ? localization.Get("LocalField.RootScope")
                : null;
            if (scopeName is not null)
            {
                Breadcrumbs.Add(new GraphBreadcrumb(scopeName, _graphPath.Count, Models.Appearance.EditorIcon.Group, IsLayer: true));
            }
            else
            {
                var scopeGraph = _rootSnapshot;
                for (var depth = 0; depth < _graphPath.Count - 1; ++depth)
                {
                    var node = scopeGraph.Nodes.First(item => item.Id == _graphPath[depth]);
                    Breadcrumbs.Add(new GraphBreadcrumb(node.Name, depth + 1, Models.Appearance.EditorIcon.Play));
                    scopeGraph = node.ChildGraph!;
                }
            }
            return;
        }
        else if (IsDrawOrderOverview)
        {
            Breadcrumbs.Add(new GraphBreadcrumb(localization.Get("DrawOrder.Title"), 0, Models.Appearance.EditorIcon.Group, IsDrawOrder: true));
            if (IsQualityLodOverview) // #146/#185: the Draw Stack's Quality and LOD page
                Breadcrumbs.Add(new GraphBreadcrumb(localization.Get("QualityLod.Title"), 0, Models.Appearance.EditorIcon.Settings, IsDrawOrder: true));
        }
        else if (!IsRootOverview && (_graphPath.Count == 0 || _rootSnapshot.Nodes.FirstOrDefault(node => node.Id == _graphPath[0]) is not { } first ||
                !GraphLayers.IsLayer(first.Kind)))
            Breadcrumbs.Add(new GraphBreadcrumb(localization.Get("Layers.Effect"), 0, Models.Appearance.EditorIcon.Group, IsLayer: true));
        var graph = _rootSnapshot;
        for (var depth = 0; depth < _graphPath.Count; ++depth)
        {
            var node = graph.Nodes.First(item => item.Id == _graphPath[depth]);
            if (node.Kind == GraphLayers.ParticleConnectKind) { graph = node.ChildGraph!; continue; } // no page of its own (#469)
            var icon = node.Kind == GraphNodeKind.SpawnableGroup ? Models.Appearance.EditorIcon.Play :
                CardGraph.IsOwner(node.Kind) ? Models.Appearance.EditorIcon.Image :
                CpuParticleSchema.HasChild(node.Kind) ? Models.Appearance.EditorIcon.Settings : Models.Appearance.EditorIcon.Group;
            var name = node.Kind == GraphLayers.FieldKind ? localization.Get("Layers.Field")
                : node.Kind == GraphLayers.TopologyKind ? localization.Get("Layers.Topology")
                : node.Kind == GraphLayers.ParticleTopologyKind ? localization.Get("Layers.ParticleTopology")
                : node.Kind == GraphLayers.ParticleConstraintKind ? localization.Get("Layers.ParticleConstraint")
                : node.Kind == GraphLayers.LocalTopologyKind ? localization.Get("Layers.LocalTopology")
                : PreviewMotionGraph.Is(node.Kind) ? localization.Get("Layers.PreviewMotion")
                : CardGraph.IsOwner(node.Kind) && GraphNodeDefinition.Find(node.Kind) is { } owner && node.Name == owner.Name
                    ? localization.GetNodeLabel(owner.DisplayNameKey, node.Name) // the name the stack shows
                : node.Name;
            Breadcrumbs.Add(new GraphBreadcrumb(name, depth + 1, GraphLayers.IsHidden(node.Kind) ? Models.Appearance.EditorIcon.Group : icon,
                IsLayer: GraphLayers.IsLayer(node.Kind)));
            graph = node.ChildGraph!;
        }
        if (_navigationSpecializedNode is { } specializedId)
        {
            if (Nodes.FirstOrDefault(node => node.Id == specializedId) is { } specialized)
            {
                Breadcrumbs.Add(new GraphBreadcrumb(specialized.DisplayName, _graphPath.Count + 1,
                    specialized.IsGpuParticle ? Models.Appearance.EditorIcon.Settings : Models.Appearance.EditorIcon.Image, IsSpecialized: true));
            }
        }
        RefreshContainingSpawnable();
        RaiseCardDisplay();
    }

    private void RefreshContainingSpawnable()
    {
        var graph = _rootSnapshot;
        GraphNodeSnapshot? owner = null;
        foreach (var id in _graphPath)
        {
            owner = graph.Nodes.FirstOrDefault(node => node.Id == id);
            if (owner?.ChildGraph is not { } child) { owner = null; break; }
            graph = child;
        }
        if (owner?.Kind != GraphNodeKind.SpawnableGroup && owner?.ChildGraph?.Code is null)
        {
            owner = null;
        }

        if (owner is null && _containingSpawnable is null)
        {
            return;
        }

        if (owner is not null && _containingSpawnable is { } current &&
            current.Id == owner.Id && current.Name == owner.Name && current.GroupAsset == owner.GroupAsset &&
            GroupExposedItems.OverridesEqual(current.GroupOverrides, owner.GroupOverrides) &&
            GraphSnapshot.ContentEquals(current.ChildGraph!, owner.ChildGraph!))
        {
            return;
        }

        _containingSpawnable = owner is null ? null : new GraphNodeViewModel(this,
            GraphNodeDefinition.All.Single(definition => definition.Kind == owner.Kind),
            owner.Name, owner.X, owner.Y, owner.Id, owner.Curve, owner.ChildGraph,
            owner.Parameters, owner.GroupAsset, owner.IsPolymorphic, owner.GroupOverrides);
        OnPropertyChanged(nameof(ContainingSpawnable));
        OnPropertyChanged(nameof(InspectorNode));
    }

    public void InitializeFromSnapshot(GraphSnapshot snapshot)
    {
        if (IsInlineWorkspace)
        {
            throw new InvalidOperationException("Initialize the document, not an inline view.");
        }

        if (Nodes.Count != 0 || Connections.Count != 0 || _history.CanUndo || _history.CanRedo)
        {
            throw new InvalidOperationException("A graph can only be initialized once while empty.");
        }

        snapshot = Converter.Language.ExpressionNodes.DropInvalidMarks(ParticleEmission.Complete(snapshot));
        ValidateSnapshot(snapshot);
        _hierarchyCache.Clear();
        _rootSnapshot = snapshot;
        AssetId = snapshot.AssetId;
        Lines = snapshot.Lines;
        _graphPath.Clear();
        RestoreCurrentGraph(snapshot);
        RefreshBreadcrumbs();
        TellEffectSettings();
        _history.Clear();
    }

    public static void ValidateSnapshot(GraphSnapshot snapshot) => GraphValidator.Validate(snapshot);

    private static void ValidateSnapshot(GraphSnapshot snapshot, HashSet<Guid> allIds, int depth, GraphNodeKind? parent, OuterNames? outerNames = null)
    {
        GraphValidator.Validate(snapshot, allIds, depth, parent, outerNames);
    }

    // Undo, redo and a jump in the history come here, and so does every edit that makes a new snapshot of the whole graph.
    private void RestoreState(GraphSnapshot snapshot, bool fromHistory = false)
    {
        snapshot = Converter.Language.ExpressionNodes.DropInvalidMarks(ExpandForHistory(ParticleEmission.Complete(snapshot)));
        CheckDocument(snapshot);
        _hierarchyCache.Clear();
        _rootSnapshot = snapshot;
        TellEffectSettings();
        var graph = snapshot;
        var validDepth = 0;
        foreach (var id in _graphPath)
        {
            var child = graph.Nodes.FirstOrDefault(node => node.Id == id)?.ChildGraph;
            if (child is null)
            {
                break;
            }

            graph = child;
            validDepth++;
        }

        if (validDepth < _graphPath.Count)
        {
            // The open card of a particle's Connect is gone: the stage is no page of its own (#469).
            if (validDepth > 0 && ParticleConnect.IsStageGraph(graph)) graph = GraphAt(snapshot, _graphPath.Take(--validDepth).ToArray())!;
            _graphPath.RemoveRange(validDepth, _graphPath.Count - validDepth);
        }

        RestoreCurrentGraph(graph);
        RefreshBreadcrumbs();
        if (fromHistory) SetConnectionStatus("Messages.HistoryRestored");
        else if (_connectionStatusKey == "Messages.HistoryRestored") ConnectionStatus = ""; // no longer true after an edit
        SynchronizeInlineWorkspaces(snapshot);
    }

    internal void RestoreSnapshotForCommand(GraphSnapshot snapshot) => _document.RestoreState(snapshot);

    private void CacheCurrentHierarchy(string key) =>
        _hierarchyCache[key] = new CachedHierarchyState(Nodes.ToArray(), Connections.ToArray(), CommentNodes, ForegroundNodes);

    private void RestoreHierarchy(GraphSnapshot snapshot)
    {
        snapshot = GraphLayers.StripHidden(snapshot);
        if (_hierarchyCache.TryGetValue(CurrentHierarchyKey, out var cached) &&
            cached.Nodes.Length == snapshot.Nodes.Count &&
            cached.Connections.Length == snapshot.Connections.Count)
        {
            RestoreCachedHierarchy(cached, snapshot);
            ShowVertexAnimationPin();
            return;
        }
        RestoreCurrentGraph(snapshot);
        ShowVertexAnimationPin();
    }

    private void RestoreCachedHierarchy(CachedHierarchyState cached, GraphSnapshot snapshot)
    {
        var selectedIds = SelectedNodes.Select(node => node.Id).ToArray();
        var snapshotById = snapshot.Nodes.ToDictionary(n => n.Id);
        foreach (var node in cached.Nodes)
        {
            if (snapshotById.TryGetValue(node.Id, out var spec))
            {
                if (spec.ChildGraph is not null)
                    node.SetChildGraphValue(spec.ChildGraph);
                if (!Equals(node.ExpressionOwner, spec.ExpressionOwner))
                    node.ExpressionOwner = spec.ExpressionOwner;
                node.ReadsParameter = spec.ReadsParameter;
            }
        }
        _restoringGraph = true;
        try
        {
            SelectNode(null);
            ClearConnections();
            Nodes.ReplaceAll(cached.Nodes);
            Connections.ReplaceAll(cached.Connections);
            var nodesById = cached.Nodes.ToDictionary(n => n.Id);
            SetSelection(selectedIds.Where(nodesById.ContainsKey).Select(id => nodesById[id]));
            ForgetPendingWire();
        }
        finally { _restoringGraph = false; }
        RefreshWholeGraph();
        foreach (var refresh in cached.Missed)
            foreach (var node in cached.Nodes) refresh(node);
        cached.Missed.Clear();
    }

    private void ForgetPendingWire()
    {
        _nextNodeIndex = Nodes.Count;
        _pendingOutputNode = null;
        _pendingOutputPortId = null;
        _pendingInputNode = null;
        _pendingInputPortId = null;
        ConnectionPreviewPoint = null;
        OnPropertyChanged(nameof(PendingOutputNode));
        OnPropertyChanged(nameof(PendingInputNode));
        OnPropertyChanged(nameof(PendingOutputPortId));
    }

    private void RefreshWholeGraph()
    {
        RefreshAdvancedConnections();
        RefreshSelectedConnections();
        RefreshExpressionInputWires();
        RefreshTypeDiagnostics();
        RaiseFormulaNames(); // the rows were made before their graph was open
    }

    private void TellEffectSettings()
    {
        OnPropertyChanged(nameof(AutoDestroyWhenIdle));
        OnPropertyChanged(nameof(TargetEngines));
        OnPropertyChanged(nameof(WarmupTime));
        OnPropertyChanged(nameof(WarmupFps));
        OnPropertyChanged(nameof(FixedStepRate));
        OnPropertyChanged(nameof(FixedStepMaxSteps));
        OnPropertyChanged(nameof(Seed));
        OnPropertyChanged(nameof(GameTags));
        OnPropertyChanged(nameof(PreviewRange));
        OnPropertyChanged(nameof(PreviewMotion));
    }

    /// <summary>The connections go because another level opens, not because somebody removed them.</summary>
    internal bool IsLeavingLevel { get; private set; }

    private void ClearConnections()
    {
        IsLeavingLevel = true;
        try { Connections.Clear(); }
        finally { IsLeavingLevel = false; }
    }

    private void RestoreCurrentGraph(GraphSnapshot snapshot)
    {
        snapshot = GraphLayers.StripHidden(snapshot);
        var selectedIds = SelectedNodes.Select(node => node.Id).ToArray();
        var expandedNodes = Nodes.Where(node => node.IsDetailsExpanded).Select(node => node.Id).ToHashSet();
        var nodesById = new Dictionary<Guid, GraphNodeViewModel>(snapshot.Nodes.Count);
        // A node that stays as it is keeps its card: to undo one edit made every card of the graph again.
        var shown = Nodes.ToDictionary(node => node.Id);
        var same = GraphSharing.ById(GraphSharing.Share(new GraphSnapshot(snapshot.Nodes, []),
            new GraphSnapshot([.. snapshot.Nodes.Where(item => shown.ContainsKey(item.Id)).Select(item => SnapshotOf(shown[item.Id]))], [])));
        var edited = new List<(GraphNodeViewModel Card, GraphNodeSnapshot Of)>();
        foreach (var specification in snapshot.Nodes)
        {
            var definition = GraphNodeDefinition.Find(specification.Kind)
                ?? throw new KeyNotFoundException($"Graph node definition '{specification.Kind}' was not found.");
            if (ReferenceEquals(same.GetValueOrDefault(specification.Id), specification) && ReferenceEquals(shown[specification.Id].BaseDefinition, definition))
            {
                nodesById.Add(specification.Id, shown[specification.Id]);
                continue;
            }
            // Its card has another place, name or value: it is set there, as the edit itself did.
            if (shown.TryGetValue(specification.Id, out var card) && ReferenceEquals(card.BaseDefinition, definition) && !card.IsComment && same.GetValueOrDefault(specification.Id) is { } before &&
                before with { X = specification.X, Y = specification.Y, Name = specification.Name, Parameters = specification.Parameters } == specification)
            {
                edited.Add((card, specification));
                nodesById.Add(specification.Id, card);
                continue;
            }
            var node = new GraphNodeViewModel(
                this,
                definition,
                specification.Name,
                specification.X,
                specification.Y,
                specification.Id,
                specification.Curve,
                specification.ChildGraph,
                specification.Parameters,
                specification.GroupAsset,
                specification.IsPolymorphic,
                specification.GroupOverrides, specification.SignalKeys, specification.ExpressionOwner,
                specification.ReadsParameter, specification.ConstantKind)
            {
                IsDetailsExpanded = expandedNodes.Contains(specification.Id)
            };
            nodesById.Add(node.Id, node);
        }

        var wires = Connections.ToLookup(wire => (wire.Source, wire.Target, wire.TargetPortId, wire.SourcePortId));
        var used = new HashSet<GraphConnectionViewModel>();
        var connections = new List<GraphConnectionViewModel>(snapshot.Connections.Count);
        foreach (var specification in snapshot.Connections)
        {
            var source = nodesById[specification.SourceNodeId];
            var target = nodesById[specification.TargetNodeId];
            connections.Add(wires[(source, target, specification.TargetPortId, specification.SourcePortId)].FirstOrDefault(used.Add) ??
                new GraphConnectionViewModel(source, target, specification.TargetPortId, specification.SourcePortId));
        }

        // Every node listens to these lists: a few changes are told one by one, many at once.
        var nodes = snapshot.Nodes.Select(specification => nodesById[specification.Id]).ToArray();
        var changedWires = Connections.Except(connections).Concat(connections.Except(Connections)).ToArray();
        var fewChanges = nodes.Intersect(Nodes).Any() &&
            Nodes.Except(nodes).Count() + nodes.Except(Nodes).Count() + changedWires.Length <= 24;

        // While the cards that are selected stay, the Inspector does too: it follows them as it follows a pinned one.
        var keepsSelection = SelectedNode is not null && SelectedConnections.Count == 0 && SelectedNodes.All(node => ReferenceEquals(nodesById.GetValueOrDefault(node.Id), node));

        _restoringGraph = true;
        try
        {
        if (!keepsSelection) SelectNode(null);
        _edits++; // all of it is one edit, and the look comes at its end
        try
        {
            foreach (var (card, of) in edited)
            {
                card.SetPosition(of.X, of.Y);
                card.SetNameValue(of.Name);
                card.SetParametersValue(of.Parameters);
            }
        }
        finally { _edits--; }
        if (fewChanges)
        {
            Connections.Become([.. Connections.Intersect(connections)]);
            // In its place, in one step: a view that is open on the node (the stack of a model) closes when the node is gone.
            for (var index = 0; index < Nodes.Count; index++)
                if (nodesById.TryGetValue(Nodes[index].Id, out var node) && !ReferenceEquals(node, Nodes[index])) Nodes[index] = node;
            Nodes.Become(nodes);
            Connections.Become(connections);
            foreach (var node in changedWires.SelectMany(wire => new[] { wire.Source, wire.Target }).Distinct()) node.RefreshWidth();
        }
        else
        {
            ClearConnections();
            Nodes.ReplaceAll(nodes);
            Connections.ReplaceAll(connections);
        }

        foreach (var (card, _) in edited) card.RefreshAdvancedPresentation(); // a wire can show a pin
        if (!keepsSelection) SetSelection(selectedIds.Where(nodesById.ContainsKey).Select(id => nodesById[id]));
        ForgetPendingWire();
        }
        finally { _restoringGraph = false; }
        RefreshWholeGraph();
        // A card that stays may offer names that another node, or another graph of the effect, has: Point Sets, variables, Fields.
        foreach (var node in nodes.Where(node => ReferenceEquals(shown.GetValueOrDefault(node.Id), node)))
            foreach (var parameter in node.InlineParameters) parameter.RefreshNameChoices();
        GraphRestored?.Invoke(this, EventArgs.Empty);
    }

    /// <summary>The open graph was set again (undo, redo, an edit of the whole effect), perhaps with every node as it was. A view that shows
    /// anything of other graphs of the effect follows this; the lists of nodes and connections tell only what changed in this one.</summary>
    internal event EventHandler? GraphRestored;

    public GraphNodeViewModel GetNode(Guid id)
    {
        return Nodes.FirstOrDefault(node => node.Id == id)
            ?? throw new KeyNotFoundException($"Graph node '{id}' was not found.");
    }
}
