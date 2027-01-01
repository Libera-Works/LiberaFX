using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    public void SelectNode(GraphNodeViewModel? node)
    {
        SetSelection(node is null ? [] : [node]);
    }

    public void ToggleSelection(GraphNodeViewModel node)
    {
        if (!Nodes.Contains(node))
        {
            return;
        }

        SetSelection(_selectedNodes.Contains(node)
            ? _selectedNodes.Where(selected => selected != node).ToArray()
            : _selectedNodes.Append(node).ToArray(), SelectedConnections.ToArray());
    }

    public void SetSelection(IEnumerable<GraphNodeViewModel> nodes) => SetSelection(nodes, []);

    public void SetSelection(IEnumerable<GraphNodeViewModel> nodes, IEnumerable<GraphConnectionViewModel> connections)
    {
        var wireSelection = connections.Where(Connections.Contains).Distinct().ToArray();
        foreach (var old in SelectedConnections)
        {
            old.IsSelected = false;
        }
        SelectedConnections.Clear();
        foreach (var connection in wireSelection)
        {
            connection.IsSelected = true;
            SelectedConnections.Add(connection);
        }
        var selection = nodes.Where(node => Nodes.Contains(node) && !node.IsExpressionNode).Distinct().ToArray();
        if (SelectedNode is not null)
        {
            SelectedNode.PropertyChanged -= OnSelectedNodePropertyChanged;
        }

        foreach (var old in _selectedNodes)
        {
            old.SetSelected(false);
        }

        _selectedNodes.Clear();
        _selectedNodes.AddRange(selection);
        foreach (var selected in _selectedNodes)
        {
            selected.SetSelected(true);
        }

        SelectedNode = _selectedNodes.LastOrDefault();
        if (SelectedNode is not null)
        {
            SelectedNode.PropertyChanged += OnSelectedNodePropertyChanged;
        }

        OnPropertyChanged(nameof(SelectionCount));
        OnPropertyChanged(nameof(HasAnySelection));
        DeleteSelectedNodeCommand.NotifyCanExecuteChanged();
    }

    public void SelectConnection(GraphConnectionViewModel connection, bool toggle = false)
    {
        if (!Connections.Contains(connection))
        {
            return;
        }
        if (!toggle)
        {
            SetSelection([], [connection]);
            return;
        }
        var wires = SelectedConnections.Contains(connection)
            ? SelectedConnections.Where(item => item != connection).ToArray()
            : SelectedConnections.Append(connection).ToArray();
        SetSelection(_selectedNodes.ToArray(), wires);
    }

    public void DeleteSelection()
    {
        var wireOwnedIds = SelectedConnections.Where(Connections.Contains)
            .SelectMany(edge => CollectOwnedExpressionNodes(edge.Target.Id, edge.TargetPortId))
            .Select(node => node.Id);
        var selectedIds = ExpandWithOwnedExpressions(
            _selectedNodes.Where(Nodes.Contains).Select(node => node.Id).Concat(wireOwnedIds));
        var nodes = Nodes.Where(node => selectedIds.Contains(node.Id)).ToArray();
        var wires = SelectedConnections.Where(Connections.Contains)
            .Where(edge => !selectedIds.Contains(edge.Source.Id) && !selectedIds.Contains(edge.Target.Id)).ToArray();
        if (nodes.Length == 0 && wires.Length == 0)
        {
            return;
        }
        var commands = wires.Select(edge => (IUndoableCommand)new RemoveGraphConnectionCommand(this, edge)).ToList();
        commands.AddRange(nodes.Select(node => new DeleteGraphNodeCommand(this, node)));
        ExecuteEdit(new CompositeUndoableCommand(LocalizationService.Shared.Get("Messages.History.DeleteSelection"), commands),
            updatedResourceIdentities: RemoveSelectedResourceUses(selectedIds));
    }

    public GraphSnapshot CreateSelectionSnapshot()
    {
        var ids = ExpandWithOwnedExpressions(_selectedNodes.Select(node => node.Id));
        var snapshot = CreateCurrentSnapshot();
        return new GraphSnapshot(
            snapshot.Nodes.Where(node => ids.Contains(node.Id)).ToArray(),
            snapshot.Connections.Where(connection =>
                ids.Contains(connection.SourceNodeId) && ids.Contains(connection.TargetNodeId)).ToArray())
        {
            ResourceIdentities = CopySelectedResourceIdentities(ids)
        };
    }

    private HashSet<Guid> ExpandWithOwnedExpressions(IEnumerable<Guid> rootIds)
    {
        var ids = rootIds.ToHashSet();
        bool added;
        do
        {
            added = false;
            foreach (var node in Nodes)
            {
                if (node.ExpressionOwner is { } exprOwner && ids.Contains(exprOwner.NodeId) && ids.Add(node.Id))
                    added = true;
            }
        }
        while (added);
        return ids;
    }

    /// <summary>
    /// Pastes a whole document (a sample) into the root graph as one edit: its effect nodes, and the contents of its World
    /// Field / World Topology / Attribute graphs merged into this document's. A shape or a fluid whose name is taken gets a
    /// free one, so that the pasted emitters keep the shape and the fluid they came with.
    /// </summary>
    public void PasteDocument(GraphSnapshot snapshot, double x, double y) =>
        _history.RunCompound(LocalizationService.Shared.Get("Messages.History.PasteNodes"), () =>
            PasteDocumentParts(WithFreeFluids(WithFreeShapes(snapshot, _document.PointSetNames()), _document.CreateSnapshot()), x, y));

    private void PasteDocumentParts(GraphSnapshot snapshot, double x, double y)
    {
        snapshot = PreviewMotionGraph.Strip(snapshot); // it moves the preview of the document it was copied from
        // The root's Local Field graph (#120) merges like the World layers: a document holds one per scope.
        static bool Merged(GraphNodeSnapshot node) => GraphLayers.IsLayer(node.Kind) || GraphLayers.IsScopeContainer(node.Kind);
        var layers = snapshot.Nodes.Where(Merged).ToArray();
        var effect = snapshot with { Nodes = snapshot.Nodes.Where(node => !Merged(node)).ToArray() };
        if (layers.Length > 0 && (_graphPath.Count != 0 || !ReferenceEquals(_document, this)))
            throw new InvalidOperationException("A document with World Field or World Topology graphs is pasted at the root graph.");
        // #183: fluids in the Local Field graph and the GPU particles / draws of the effect refer to each other by node id
        // (field providers, generated texture consumers). Both sides take the same new ids.
        var localIds = new Dictionary<Guid, Guid>();
        void Collect(GraphSnapshot graph)
        {
            foreach (var node in graph.Nodes)
            {
                localIds.Add(node.Id, Guid.NewGuid());
                if (node.ChildGraph is { } child) Collect(child);
            }
        }
        foreach (var local in layers.Where(layer => layer.Kind == GraphLayers.LocalFieldKind && layer.ChildGraph is not null))
            Collect(local.ChildGraph!);
        var ids = effect.Nodes.Count > 0 ? PasteSnapshotCore(effect, x, y, localIds) : localIds;
        if (layers.Length == 0) return;
        var before = CreateSnapshot();
        var after = before;
        foreach (var layer in layers)
        {
            GraphNodeSnapshot container;
            if (layer.Kind == GraphLayers.LocalFieldKind) after = GraphLayers.EnsureLocalField(after, out container);
            else if (layer.Kind == GraphLayers.LocalTopologyKind) after = GraphLayers.EnsureLocalTopology(after, out container);
            else after = GraphLayers.Ensure(after, GraphLayers.LayerOf(new GraphSnapshot([layer], []), [layer.Id]), out container);
            var merged = layer.Kind == GraphLayers.LocalFieldKind
                ? RemapGraph(layer.ChildGraph ?? new GraphSnapshot([], []), ids)
                : CloneGraph(layer.ChildGraph ?? new GraphSnapshot([], []));
            var graph = container.ChildGraph ?? new GraphSnapshot([], []);
            var updated = container with { ChildGraph = graph with
            {
                Nodes = [.. graph.Nodes, .. merged.Nodes], Connections = [.. graph.Connections, .. merged.Connections]
            } };
            after = after with { Nodes = after.Nodes.Select(node => node.Id == container.Id ? updated : node).ToArray() };
        }
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, LocalizationService.Shared.Get("Messages.History.PasteNodes")));
    }

    // A copy of a graph with every node id (at every depth) and every id reference taken from ids.
    private static GraphSnapshot RemapGraph(GraphSnapshot graph, IReadOnlyDictionary<Guid, Guid> ids) => graph with
    {
        Nodes = graph.Nodes.Select(node => node with
        {
            Id = ids[node.Id],
            Parameters = ParticleTopology.CloneIdentity(CpuSpriteTopology.RemapReferences(
                GpuParticleEditorService.RemapReferences(node, ids, cloneRendererIdentity: true), ids)),
            ChildGraph = node.ChildGraph is { } child ? RemapGraph(child, ids) : null,
            ExpressionOwner = node.ExpressionOwner is { } eo && ids.TryGetValue(eo.NodeId, out var newOwnerId)
                ? eo with { NodeId = newOwnerId } : node.ExpressionOwner,
            ReadsParameter = Remap(node.ReadsParameter, ids)
        }).ToArray(),
        Connections = graph.Connections.Select(edge => edge with
        {
            SourceNodeId = ids[edge.SourceNodeId], TargetNodeId = ids[edge.TargetNodeId]
        }).ToArray()
    };

    // A copy reads the copy of the node when that was copied too, else the same node as before.
    private static ParameterReference? Remap(ParameterReference? read, IReadOnlyDictionary<Guid, Guid> ids) =>
        read is not null && ids.TryGetValue(read.NodeId, out var copy) ? read with { NodeId = copy } : read;

    public void PasteSnapshot(GraphSnapshot snapshot, double x, double y) => PasteSnapshotCore(snapshot, x, y, null);

    // Returns old id -> new id of every pasted node. outside: ids of nodes pasted elsewhere in the same edit, so
    // references to them are remapped too (PasteDocument's Local Field graph).
    private IReadOnlyDictionary<Guid, Guid> PasteSnapshotCore(GraphSnapshot snapshot, double x, double y, IReadOnlyDictionary<Guid, Guid>? outside)
    {
        // Node creation migrates particle containers (Emission stage); migrate the source the same way so
        // the copies and the originals have the same children and ports.
        snapshot = WithCodeForHere(PrepareEffectPaste(ParticleEmission.Complete(snapshot)));
        if (IsAttributeLayer) snapshot = ShapeCards.WithFreeNames(snapshot, PointSetNames());
        var owner = CurrentOwnerKind();
        ValidateSnapshot(snapshot, new HashSet<Guid>(), _graphPath.Count,
            InnerGameIoLowering.IsPlace(owner) || GraphLayers.TakesOwnerMatrix(owner) ? owner : null);
        ValidateSpawnPlacement(snapshot.Nodes.Select(node => node.Kind), pasting: true);

        if (snapshot.Nodes.Count == 0 || !double.IsFinite(x) || !double.IsFinite(y))
        {
            throw new ArgumentException("Pasted nodes and a finite paste position are required.");
        }

        var minX = snapshot.Nodes.Min(node => node.X);
        var minY = snapshot.Nodes.Min(node => node.Y);
        var nodesByOldId = new Dictionary<Guid, GraphNodeViewModel>();
        var commands = new List<IUndoableCommand>();
        var nestedIds = new Dictionary<Guid, Guid>();
        foreach (var specification in snapshot.Nodes)
        {
            var newX = x + (specification.X - minX);
            var newY = y + (specification.Y - minY);
            if (!double.IsFinite(newX) || !double.IsFinite(newY))
            {
                throw new ArgumentException("Pasted node coordinates are invalid.");
            }

            var definition = GraphNodeDefinition.All.Single(item => item.Kind == specification.Kind);
            var node = new GraphNodeViewModel(this, definition, specification.Name, newX, newY,
                curve: specification.Curve, childGraph: specification.ChildGraph is null ? null : CloneGraph(specification.ChildGraph, nestedIds),
                parameters: specification.Parameters, groupAsset: specification.GroupAsset,
                isPolymorphic: specification.IsPolymorphic, groupOverrides: specification.GroupOverrides,
                signalKeys: specification.SignalKeys, expressionOwner: specification.ExpressionOwner,
                readsParameter: specification.ReadsParameter, constantKind: specification.ConstantKind);
            nodesByOldId.Add(specification.Id, node);
            commands.Add(new AddGraphNodeCommand(this, node, Nodes.Count + commands.Count));
        }

        // Nested nodes pair by id, not position: creating a node may add children (an Emission stage
        // migrated into a particle container), so the copied child graph can differ from the original.
        var pastedNodeIds = nodesByOldId.ToDictionary(pair => pair.Key, pair => pair.Value.Id);
        foreach (var (oldId, newId) in nestedIds) pastedNodeIds.TryAdd(oldId, newId);
        foreach (var (oldId, newId) in outside ?? new Dictionary<Guid, Guid>()) pastedNodeIds.TryAdd(oldId, newId);
        GraphSnapshot RewriteNested(GraphSnapshot original, GraphSnapshot replacement)
        {
            var originals = original.Nodes.ToDictionary(node => pastedNodeIds.GetValueOrDefault(node.Id, node.Id));
            return replacement with
            {
                Nodes = replacement.Nodes.Select(newNode => originals.TryGetValue(newNode.Id, out var oldNode) ? newNode with
                {
                    Parameters = ParticleTopology.CloneIdentity(CpuSpriteTopology.RemapReferences(
                        GpuParticleEditorService.RemapReferences(oldNode, pastedNodeIds, cloneRendererIdentity: true), pastedNodeIds)),
                    ChildGraph = oldNode.ChildGraph is { } oldChild && newNode.ChildGraph is { } newChild
                        ? RewriteNested(oldChild, newChild) : newNode.ChildGraph
                } : newNode).ToArray()
            };
        }
        var links = IsCardGraph ? Nodes.Select(node => ProceduralPixelGraph.LinkOf(node.Parameters)).OfType<Guid>().ToHashSet() : [];
        var snapshotById = snapshot.Nodes.ToDictionary(node => node.Id);
        foreach (var original in snapshot.Nodes)
        {
            var replacement = nodesByOldId[original.Id];
            replacement.SetParametersValue(ProceduralPixelGraph.WithOwnLink(replacement.Id, ParticleTopology.CloneIdentity(CpuSpriteTopology.RemapReferences(
                GpuParticleEditorService.RemapReferences(original, pastedNodeIds, cloneRendererIdentity: true), pastedNodeIds)), links));
            if (original.ChildGraph is { } oldChild && replacement.ChildGraph is { } newChild)
                replacement.SetChildGraphValue(RewriteNested(oldChild, newChild));
            if (original.ExpressionOwner is { } eo)
            {
                if (nodesByOldId.TryGetValue(eo.NodeId, out var newOwner))
                {
                    var remappedPort = SpawnableGroupSchema.RemapPort(snapshotById[eo.NodeId], newOwner.ChildGraph, eo.PortId);
                    replacement.ExpressionOwner = new ExpressionOwner(newOwner.Id, remappedPort);
                }
                else
                {
                    replacement.ExpressionOwner = null;
                }
            }
            replacement.ReadsParameter = Remap(original.ReadsParameter, pastedNodeIds);
            WithParticleAttributes(replacement);
        }
        WithFreeSeeds(nodesByOldId.Values);

        var connectionIndex = Connections.Count;
        foreach (var connection in snapshot.Connections)
        {
            var oldTarget = snapshot.Nodes.Single(node => node.Id == connection.TargetNodeId);
            var newTarget = nodesByOldId[connection.TargetNodeId];
            commands.Add(new AddGraphConnectionCommand(
                this, nodesByOldId[connection.SourceNodeId], newTarget, connectionIndex++,
                targetPortId: SpawnableGroupSchema.RemapPort(oldTarget, newTarget.ChildGraph, connection.TargetPortId),
                sourcePortId: SpawnableGroupSchema.RemapPort(snapshot.Nodes.Single(node => node.Id == connection.SourceNodeId),
                    nodesByOldId[connection.SourceNodeId].ChildGraph, connection.SourcePortId)));
        }

        var pastedIdentities = RemapPastedResourceIdentities(snapshot, nodesByOldId);
        ExecuteEdit(new CompositeUndoableCommand(LocalizationService.Shared.Get("Messages.History.PasteNodes"), commands),
            updatedResourceIdentities: pastedIdentities);
        _nextNodeIndex += snapshot.Nodes.Count;
        SetSelection(snapshot.Nodes.Select(node => nodesByOldId[node.Id]).Where(node => !node.IsExpressionNode));
        SetConnectionStatus("Messages.NodesPasted", snapshot.Nodes.Count(node => node.ExpressionOwner is null));
        return pastedNodeIds;
    }

    public void DeleteNodes(IEnumerable<GraphNodeViewModel> nodes)
    {
        var selectedIds = ExpandWithOwnedExpressions(nodes.Where(Nodes.Contains).Select(node => node.Id));
        var selected = Nodes.Where(node => selectedIds.Contains(node.Id)).ToArray();
        if (selected.Length == 0)
        {
            return;
        }

        ExecuteEdit(new CompositeUndoableCommand(
            LocalizationService.Shared.Get("Messages.History.DeleteNodes"),
            selected.Select(node => new DeleteGraphNodeCommand(this, node))),
            updatedResourceIdentities: RemoveSelectedResourceUses(selectedIds));
    }

    public void DeleteNode(GraphNodeViewModel node)
    {
        if (!Nodes.Contains(node))
        {
            throw new InvalidOperationException("The node is not in this graph.");
        }

        var ids = ExpandWithOwnedExpressions([node.Id]);
        var targets = Nodes.Where(item => ids.Contains(item.Id)).ToArray();
        var command = targets.Length == 1
            ? (IUndoableCommand)new DeleteGraphNodeCommand(this, node)
            : new CompositeUndoableCommand(
                LocalizationService.Shared.Get("Messages.History.DeleteNodes"),
                targets.Select(item => new DeleteGraphNodeCommand(this, item)));
        ExecuteEdit(command, updatedResourceIdentities: RemoveSelectedResourceUses(ids));
    }

    private void DeleteSelectedNode()
    {
        DeleteSelection();
    }

    private void OnSelectedNodePropertyChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(GraphNodeViewModel.Name))
        {
            OnPropertyChanged(nameof(SelectedNodeName));
        }
    }
}
