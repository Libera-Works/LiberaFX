using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    private sealed record NavigationEntry(Guid[] Path, Guid? SpecializedNode, string? Kernel, bool Overview = false, bool LocalField = false,
        bool DrawOrder = false);
    private readonly List<NavigationEntry> _navigationHistory = [new([], null, null)];
    private int _navigationIndex;
    private bool _restoringNavigation;
    private Guid? _navigationSpecializedNode;
    private string? _navigationKernel;
    public bool CanNavigateBack => _navigationHistory.Take(_navigationIndex).Any(IsNavigationEntryValid);
    public bool CanNavigateForward => _navigationHistory.Skip(_navigationIndex + 1).Any(IsNavigationEntryValid);
    public event EventHandler<(Guid? Node, string? Kernel)>? SpecializedNavigationRequested;

    private void RecordNavigation(Guid? specializedNode = null, string? kernel = null)
    {
        _navigationSpecializedNode = specializedNode;
        _navigationKernel = kernel;
        RefreshBreadcrumbs();
        if (_restoringNavigation)
        {
            return;
        }
        var entry = new NavigationEntry(_graphPath.ToArray(), specializedNode, kernel, IsRootOverview, IsLocalFieldOverview,
            IsDrawOrderOverview);
        var current = _navigationHistory[_navigationIndex];
        if (current.Path.SequenceEqual(entry.Path) && current.SpecializedNode == entry.SpecializedNode && current.Kernel == entry.Kernel &&
            current.Overview == entry.Overview && current.LocalField == entry.LocalField && current.DrawOrder == entry.DrawOrder)
        {
            return;
        }
        if (_navigationIndex + 1 < _navigationHistory.Count)
        {
            _navigationHistory.RemoveRange(_navigationIndex + 1, _navigationHistory.Count - _navigationIndex - 1);
        }
        _navigationHistory.Add(entry);
        _navigationIndex = _navigationHistory.Count - 1;
        OnPropertyChanged(nameof(CanNavigateBack));
        OnPropertyChanged(nameof(CanNavigateForward));
    }

    public void RecordSpecializedNavigation(Guid nodeId, string? kernel = null) =>
        RecordNavigation(nodeId, kernel);
    public void RecordGraphNavigation() => RecordNavigation();
    public void NavigateBack() => NavigateHistory(-1);
    public void NavigateForward() => NavigateHistory(1);

    private bool IsNavigationEntryValid(NavigationEntry entry)
    {
        var graph = _rootSnapshot;
        GraphNodeSnapshot? currentContainer = null;
        foreach (var id in entry.Path)
        {
            currentContainer = graph.Nodes.FirstOrDefault(node => node.Id == id);
            var child = currentContainer?.ChildGraph;
            if (child is null)
            {
                return false;
            }
            graph = child;
        }
        if (entry.SpecializedNode is not { } nodeId)
        {
            return true;
        }
        if (entry.Path.Length > 0 && entry.Path[^1] == nodeId && currentContainer is not null)
        {
            return ParticleTopology.IsContainer(currentContainer.Kind);
        }
        var node = graph.Nodes.FirstOrDefault(item => item.Id == nodeId);
        return node is not null && (GpuParticleEditorService.IsGpu(node.Kind) ||
            ProceduralResourceSchema.IsMetadata(node.Kind) ||
            ParticleTopology.IsContainer(node.Kind));
    }

    private void NavigateHistory(int direction)
    {
        var next = _navigationIndex + direction;
        while (next >= 0 && next < _navigationHistory.Count)
        {
            var entry = _navigationHistory[next];
            if (IsNavigationEntryValid(entry))
            {
                _restoringNavigation = true;
                try
                {
                    NavigateToNode(entry.Path, Guid.Empty, frameSelection: false);
                    if (!_graphPath.SequenceEqual(entry.Path))
                    {
                        return;
                    }
                    _navigationIndex = next;
                    _rootOverview = entry.Overview;
                    _localFieldOverview = entry.LocalField;
                    _drawOrderOverview = entry.DrawOrder;
                    RecordNavigation(entry.SpecializedNode, entry.Kernel);
                    RaiseLayerChanged();
                    SpecializedNavigationRequested?.Invoke(this, (entry.SpecializedNode, entry.Kernel));
                }
                finally
                {
                    _restoringNavigation = false;
                    OnPropertyChanged(nameof(CanNavigateBack));
                    OnPropertyChanged(nameof(CanNavigateForward));
                }
                return;
            }
            next += direction;
        }
    }

    public void ReportStatus(string status)
    {
        if (MessageLocalization.ErrorKey(status) is { } key)
        {
            SetConnectionStatus(key);
        }
        else
        {
            ConnectionStatus = status;
        }
    }

    public bool EnterGraph(GraphNodeViewModel node)
    {
        // #180: an Effect node's content is another file; it opens there (its copy here is read-only).
        if (node.IsEffectNode) return OpenEffectFile(node);
        if (!ReferenceEquals(_document, this))
        {
            return MaximizeInlineGraph(node);
        }

        return EnterGraphCore(node, inspectLocked: false);
    }

    private bool EnterGraphCore(GraphNodeViewModel node, bool inspectLocked)
    {
        if (!Nodes.Contains(node) || node.ChildGraph is null || _graphPath.Count >= MaxGraphDepth)
        {
            return false;
        }

        if (node.GroupAsset is { } reference)
        {
            try
            {
                var asset = GroupAssets?.Load(reference.Id)
                    ?? throw new InvalidOperationException("The group library is unavailable.");
                if (asset.Locked && !inspectLocked)
                {
                    SetConnectionStatus("Messages.GroupLocked");
                    return false;
                }
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or
                                       InvalidOperationException or ArgumentException)
            {
                SetConnectionStatus("Messages.EditLinkedGroupFailed", ex.Message);
                return false;
            }
        }
        LeaveRootOverview();
        var previousKey = CurrentHierarchyKey;
        CacheCurrentHierarchy(previousKey);
        CreateSnapshot();
        HierarchyChanging?.Invoke(this, previousKey);
        _graphPath.Add(node.Id);
        RestoreHierarchy(node.ChildGraph);
        RefreshBreadcrumbs();
        SetConnectionStatus("Messages.EditingNestedGraph");
        HierarchyChanged?.Invoke(this, CurrentHierarchyKey);
        RecordNavigation();
        return true;
    }

    public void NavigateToGraph(int depth)
    {
        if (IsInlineWorkspace && depth < _inlineRootDepth)
        {
            depth = _inlineRootDepth;
        }
        if (depth < 0 || depth > _graphPath.Count)
        {
            return;
        }
        // The stage Connect is no page of its own: its cards are in the particle's Flow (#469).
        if (depth > 0 && depth < _graphPath.Count && GraphAt(_document._rootSnapshot, _graphPath.Take(depth).ToArray()) is { } level &&
            ParticleConnect.IsStageGraph(level)) depth--;
        LeaveRootOverview();
        if (depth == _graphPath.Count)
        {
            if (_navigationSpecializedNode is not null)
            {
                _navigationSpecializedNode = null;
                _navigationKernel = null;
                SpecializedNavigationRequested?.Invoke(this, (null, null));
                RefreshBreadcrumbs();
            }
            return;
        }

        var previousKey = CurrentHierarchyKey;
        CacheCurrentHierarchy(previousKey);
        CreateSnapshot();
        HierarchyChanging?.Invoke(this, previousKey);
        _graphPath.RemoveRange(depth, _graphPath.Count - depth);
        RestoreHierarchy(GetCurrentGraph());
        RefreshBreadcrumbs();
        SetConnectionStatus("Messages.GraphLevelChanged");
        HierarchyChanged?.Invoke(this, CurrentHierarchyKey);
        RecordNavigation();
    }

    public void NavigateToNode(IReadOnlyList<Guid> parentPath, Guid nodeId, bool frameSelection = true)
    {
        if (nodeId != Guid.Empty || !_graphPath.SequenceEqual(parentPath)) LeaveRootOverview();
        if (!_graphPath.SequenceEqual(parentPath))
        {
            CacheCurrentHierarchy(CurrentHierarchyKey);
            CreateSnapshot();
            var previousKey = CurrentHierarchyKey;
            var current = _rootSnapshot;
            foreach (var id in parentPath)
            {
                var group = current.Nodes.FirstOrDefault(node => node.Id == id);
                if (group?.ChildGraph is null) return;
                if (group.GroupAsset is { } reference)
                {
                    var asset = GroupAssets?.Assets.FirstOrDefault(item => item.Id == reference.Id);
                    if (asset is null)
                    {
                        try { asset = GroupAssets?.Load(reference.Id); }
                        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or
                                                   InvalidOperationException or ArgumentException)
                        {
                            SetConnectionStatus("Messages.EditLinkedGroupFailed", ex.Message);
                            return;
                        }
                    }
                    if (asset is null)
                    {
                        SetConnectionStatus("Messages.EditLinkedGroupFailed", "The group library is unavailable.");
                        return;
                    }
                    if (asset.Locked)
                    {
                        SetConnectionStatus("Messages.GroupLocked");
                        return;
                    }
                }
                current = group.ChildGraph;
            }
            HierarchyChanging?.Invoke(this, previousKey);
            _graphPath.Clear();
            _graphPath.AddRange(parentPath);
            RestoreHierarchy(current);
            RefreshBreadcrumbs();
            SetConnectionStatus("Messages.GraphLevelChanged");
            HierarchyChanged?.Invoke(this, CurrentHierarchyKey);
            RecordNavigation();
        }
        var target = Nodes.FirstOrDefault(node => node.Id == nodeId);
        if (target is not null)
        {
            SelectNode(target);
            if (frameSelection)
            {
                FrameSelectionRequested?.Invoke(this, EventArgs.Empty);
            }
        }
    }

    public bool GroupSelection()
    {
        if (_selectedNodes.Count == 0)
        {
            return false;
        }

        if (_graphPath.Count >= MaxGraphDepth)
        {
            SetConnectionStatus("Messages.MaxGraphDepth");
            return false;
        }
        var selected = _selectedNodes.ToArray();
        var ids = ExpandWithOwnedExpressions(selected.Select(node => node.Id));
        if (Connections.Any(connection => ids.Contains(connection.Source.Id) != ids.Contains(connection.Target.Id)))
        {
            SetConnectionStatus("Messages.CannotGroupExternalConnections");
            return false;
        }
        var deleted = Nodes.Where(node => ids.Contains(node.Id)).ToArray();
        var selection = CreateSelectionSnapshot();
        var minX = selected.Min(node => node.X);
        var minY = selected.Min(node => node.Y);
        var child = selection with
        {
            Nodes = selection.Nodes.Select(node => node with { X = node.X - minX + 80, Y = node.Y - minY + 80 }).ToArray()
        };
        try { ValidateSnapshot(child, new HashSet<Guid>(), _graphPath.Count + 1, GraphNodeKind.GraphGroup); }
        catch (InvalidDataException ex)
        {
            ReportStatus(ex.Message);
            return false;
        }
        var definition = GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.GraphGroup);
        var group = new GraphNodeViewModel(this, definition, definition.Name, minX, minY, childGraph: child);
        var commands = deleted.Select(node => (IUndoableCommand)new DeleteGraphNodeCommand(this, node)).ToList();
        commands.Add(new AddGraphNodeCommand(this, group, Nodes.Count - deleted.Length));
        ExecuteEdit(new CompositeUndoableCommand(LocalizationService.Shared.Get("Messages.History.GroupNodes"), commands));
        SetConnectionStatus("Messages.NodesGrouped", selected.Length);
        return true;
    }

    public bool CanCreateNode(GraphNodeKind kind, out string? reason)
    {
        if (IsReadOnly)
        {
            reason = LocalizationService.Shared.Get("Inline.Locked");
            return false;
        }
        if (IsCodeGraph)
        {
            reason = LocalizationService.Shared.Get("Code.OnlyByText");
            return false;
        }
        if ((kind == GraphNodeKind.GraphGroup || kind == GraphNodeKind.SpawnableGroup ||
             CpuParticleSchema.HasChild(kind)) && _graphPath.Count >= MaxGraphDepth)
        {
            reason = "The graph hierarchy has reached its maximum depth.";
            return false;
        }
        reason = SpawnPlacementError([kind]);
        return reason is null;
    }

    internal HashSet<GraphNodeKind> CreatableNodeKinds()
    {
        if (IsReadOnly) return [];
        return AvailableNodeDefinitions.Where(d =>
            !((d.Kind == GraphNodeKind.GraphGroup || d.Kind == GraphNodeKind.SpawnableGroup || CpuParticleSchema.HasChild(d.Kind)) &&
              _graphPath.Count >= MaxGraphDepth) && SpawnPlacementError([d.Kind]) is null).Select(d => d.Kind).ToHashSet();
    }

    private void ValidateSpawnPlacement(IEnumerable<GraphNodeKind> kinds, bool pasting = false)
    {
        if (SpawnPlacementError(kinds, pasting) is { } reason) throw new InvalidOperationException(reason);
    }

    /// <summary>
    /// Why <paramref name="kinds"/> cannot be added here, or null. Where a node is usable comes from its definition's
    /// places (#121, NodeAvailability); the rest are structural rules (direct parents, counts). With
    /// <paramref name="pasting"/>, a node that is merely not usable here is accepted (it gets a red frame) when the
    /// document stays valid.
    /// </summary>
    private string? SpawnPlacementError(IEnumerable<GraphNodeKind> kinds, bool pasting = false)
    {
        var additions = kinds.ToArray();
        var parent = _rootSnapshot;
        GraphNodeSnapshot? owner = null;
        var insideCpuStage = false;
        foreach (var id in _graphPath)
        {
            owner = parent.Nodes.First(node => node.Id == id);
            insideCpuStage |= CpuParticleSchema.IsStage(owner.Kind);
            parent = owner.ChildGraph!;
        }
        if (additions.Any(GraphLayers.IsLayer))
        {
            return "Field, Topology and Attribute graphs are created with the document and cannot be added.";
        }
        // Render Output is owned by its renderer: exactly one, never placed by hand.
        if (additions.Any(kind => kind.Value == RenderGraphSchema.OutputKind))
        {
            return "Render Output is created with its renderer and cannot be added.";
        }
        var place = NodeAvailability.PlaceOf(_rootSnapshot, _graphPath);
        if (additions.Where(kind => !pasting || !MayStayUnusable(kind, place))
                .Select(kind => PlacementMessage(kind, place))
                .FirstOrDefault(error => error is not null) is { } placeError)
        {
            return placeError;
        }
        if (!pasting && additions.Any(RenderGraphSchema.IsRibbonOnly) && RenderGraphSchema.IsOfOtherRenderer(_rootSnapshot, _graphPath))
        {
            return LocalizationService.Shared.Get("NodeAvailability.RibbonOnly", LocalizationService.Shared.Get("RenderGraph.Node.RibbonFacing"));
        }
        if (additions.Any(kind => (CpuParticleSchema.IsBoundary(kind) &&
                !CpuParticleSchema.IsRendererInput(kind)) ||
                CpuParticleSchema.Name(kind) == "CpuParticleStageEvent") &&
            (owner is null || !CpuParticleSchema.IsStage(owner.Kind)))
        {
            return "CPU boundary nodes and Stage Event must be directly in Spawn/Update.";
        }
        // Any renderer with a Direct Draw card (Sprite, Model, Ribbon, project-defined), as DirectDrawSchema.Validate.
        if (owner is not null && DirectDrawSchema.IsNode(owner.Kind) && additions.Any(kind =>
                DirectDrawSchema.Card(kind) is null && !CpuParticleSchema.IsRendererInput(kind) && kind != GraphNodeKind.Comment))
        {
            return "A Direct Draw holds only its renderers and their Material inputs.";
        }
        if (additions.Any(kind => DirectDrawSchema.IsNode(kind)) && (insideCpuStage || owner is not null && CpuParticleSchema.HasChild(owner.Kind)))
        {
            return "Direct Draw cannot be placed inside a particle, kernel or another Direct Draw.";
        }
        if (additions.Any(kind => kind == RibbonRendererSchema.GpuKind) &&
            (owner is null || !Services.Gpu.GpuParticleEditorService.IsGpu(owner.Kind)))
        {
            return "The GPU Ribbon Renderer belongs directly inside a GPU Particle.";
        }
        if (additions.Any(kind => CpuParticleSchema.IsStage(kind) || kind == RibbonRendererSchema.CpuKind ||
                CpuParticleSchema.IsRenderer(kind)) &&
            (owner is null || !CpuParticleSchema.IsContainer(owner.Kind) && !DirectDrawSchema.IsNode(owner.Kind)))
        {
            return "CPU Spawn/Update, Renderer, and Particle Input Material belong directly inside CpuParticle.";
        }
        // #181: renderer inputs (Material / Model pins) sit beside the cards they feed: CPU / GPU Particle, Direct Draw.
        if (additions.Any(CpuParticleSchema.IsRendererInput) && (owner is null || !RendererInputs.IsHolder(owner.Kind)))
        {
            return "CPU Spawn/Update, Renderer, and Particle Input Material belong directly inside CpuParticle.";
        }

        var ownerDestroyCount = additions.Count(kind => kind.Value == "OwnerDestroy");
        if (ownerDestroyCount != 0 && (owner?.Kind != GraphNodeKind.SpawnableGroup ||
            Nodes.Count(node => node.Definition.Kind.Value == "OwnerDestroy") + ownerDestroyCount > 1))
        {
            return LocalizationService.Shared.Get("Messages.OwnerDestroyPlacement");
        }

        var lifeTimeCount = additions.Count(kind => kind.Value == "LifeTime");
        if (lifeTimeCount != 0 && (owner is not null && owner.Kind != GraphNodeKind.SpawnableGroup ||
            Nodes.Count(node => node.Definition.Kind.Value == "LifeTime") + lifeTimeCount > 1))
        {
            return LocalizationService.Shared.Get("Messages.LifeTimePlacement");
        }

        var onDestroyCount = additions.Count(kind => kind.Value == "OnDestroy");
        if (onDestroyCount != 0 && (owner is not null && owner.Kind != GraphNodeKind.SpawnableGroup ||
            Nodes.Count(node => node.Definition.Kind.Value == "OnDestroy") + onDestroyCount > 1))
        {
            return LocalizationService.Shared.Get("Messages.OnDestroyPlacement");
        }

        // The effect graph, a Graph Group or a Spawnable Group; Owner Matrix also beside what it places (as GraphValidator).
        if (owner is not null && !InnerGameIoLowering.IsPlace(owner.Kind) && additions.Any(kind => GameIoSchema.IsNode(kind) && !GameIoSchema.IsInstanceNode(kind) &&
                !(OwnerMatrixLowering.IsNode(kind) && GraphLayers.TakesOwnerMatrix(owner.Kind))))
        {
            return "Game I/O nodes must be placed directly in the effect graph, a Graph Group or a Spawnable Group.";
        }

        if (additions.Any(GameIoSchema.IsInstanceNode) && owner?.Kind != GraphNodeKind.SpawnableGroup)
        {
            return "Instance Game I/O nodes must be placed directly inside a Spawnable Group.";
        }

        if (additions.Any(kind => GroupBoundarySchema.IsInput(kind) || GroupBoundarySchema.IsOutput(kind)) &&
            owner?.Kind != GraphNodeKind.GraphGroup && (owner is null || !ParticleEmission.IsStage(owner.Kind)))
        {
            return "Group boundary nodes must be placed directly inside a Graph Group.";
        }

        var newInputLanes = additions.Where(SpawnableGroupSchema.IsInput)
            .Sum(kind => SpawnableGroupSchema.InputWidth(GraphNodeDefinition.All.Single(item => item.Kind == kind).PortType));
        if (newInputLanes != 0)
        {
            if (owner?.Kind != GraphNodeKind.SpawnableGroup)
            {
                return "Spawn inputs must be placed directly inside a Spawnable Group.";
            }

            var existingInputLanes = Nodes.Where(node => SpawnableGroupSchema.IsInput(node.Definition.Kind))
                .Sum(node => SpawnableGroupSchema.InputWidth(node.Definition.PortType));
            if (existingInputLanes + newInputLanes > SpawnableGroupSchema.MaxInputLanes)
            {
                return $"A Spawnable Group supports at most {SpawnableGroupSchema.MaxInputLanes} input value lanes.";
            }
        }
        return null;
    }

    private bool InsideSpawnable()
    {
        var graph = _rootSnapshot;
        foreach (var id in _graphPath)
        {
            var node = graph.Nodes.First(item => item.Id == id);
            if (node.Kind == GraphNodeKind.SpawnableGroup)
            {
                return true;
            }

            graph = node.ChildGraph!;
        }
        return false;
    }

}
