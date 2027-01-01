using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #114: the two displays of an owner with a card graph (CardGraph): Stack is the card editor above the owner's graph,
// Nodes is the owner's own graph on the canvas.
public sealed partial class GraphWorkspaceViewModel
{
    // What the open owner's setting was when its display opened; an undo that changes it changes the display.
    private (Guid Owner, bool ShownAsNodes, bool AsNodes)? _cardSetting;
    private bool _changingCardDisplay;

    /// <summary>The owner of the graph on the canvas when that is a card graph, else null.</summary>
    internal GraphNodeSnapshot? CanvasCardOwner => CardOwnerIn(_rootSnapshot);

    private GraphNodeSnapshot? CardOwnerIn(GraphSnapshot graph)
    {
        GraphNodeSnapshot? owner = null;
        foreach (var id in _graphPath)
        {
            owner = graph.Nodes.FirstOrDefault(node => node.Id == id);
            if (owner?.ChildGraph is not { } child) return null;
            graph = child;
        }
        return owner is not null && CardGraph.IsOwner(owner.Kind) ? owner : null;
    }

    private GraphNodeViewModel? OpenStackOwner => _navigationSpecializedNode is { } id &&
        Nodes.FirstOrDefault(node => node.Id == id) is { } node && CardGraph.IsOwner(node.BaseDefinition.Kind) ? node : null;

    public bool IsCardGraph => CanvasCardOwner is not null;
    public bool IsCardStackOpen => OpenStackOwner is not null;
    public bool HasCardDisplays => IsCardGraph || IsCardStackOpen;

    /// <summary>The stack editor should select this stage: it was selected in Nodes.</summary>
    public event EventHandler<Guid>? CardStageSelectionRequested;

    /// <summary>Changes the display of the owner that is open in this document.</summary>
    public void SwitchCardDisplay(bool nodes)
    {
        if (OpenStackOwner is { } stack)
        {
            if (nodes) OpenCardDisplay(stack, true);
            return;
        }
        if (nodes || CanvasCardOwner is not { } canvas) return;
        var selected = SelectedNode?.Id;
        if (PictureGroups.Has(canvas.ChildGraph) || Nodes.Any(node => node.IsGraphGroup))
        {
            SetConnectionStatus("PictureNodes.Groups.NodesOnly");
            return;
        }
        LeaveCardGraph();
        if (Nodes.FirstOrDefault(node => node.Id == canvas.Id) is not { } owner) return;
        OpenCardDisplay(owner, false, selected is { } id ? [id] : null);
    }

    /// <summary>Opens <paramref name="owner"/> as Stack or Nodes and remembers the choice on it.</summary>
    public void OpenCardDisplay(GraphNodeViewModel owner, bool nodes, IReadOnlyCollection<Guid>? select = null)
    {
        if (!Nodes.Contains(owner) || !CardGraph.IsOwner(owner.BaseDefinition.Kind))
            throw new InvalidOperationException("The node has no card graph.");
        if (!nodes && PictureGroups.Has(owner.ChildGraph))
        {
            SetConnectionStatus("PictureNodes.Groups.NodesOnly");
            return;
        }
        if (CardGraph.OpensAsNodes(owner.Parameters) != nodes && !IsReadOnly)
        {
            _document._changingCardDisplay = true;
            try
            {
                ExecuteEdit(new SetNodeParametersCommand(owner, owner.Parameters, CardGraph.WithDisplay(owner.Parameters, nodes),
                    LocalizationService.Shared.Get(nodes ? "Procedural.ShowNodes" : "Procedural.ShowStack")));
            }
            finally { _document._changingCardDisplay = false; }
        }
        ShowCardGraph(owner, nodes, select);
    }

    private void ShowCardGraph(GraphNodeViewModel owner, bool nodes, IReadOnlyCollection<Guid>? select)
    {
        if (!nodes)
        {
            _document.ProceduralEditorRequested?.Invoke(this, owner.Id);
            if (select is { Count: > 0 }) _document.CardStageSelectionRequested?.Invoke(_document, select.First());
            return;
        }
        if (_graphPath.Count >= MaxGraphDepth)
        {
            SetConnectionStatus("Messages.MaxGraphDepth");
            return;
        }
        if (!MaximizeChildGraph(owner)) return;
        _document.CameraStates.Remove(_document.CurrentHierarchyKey); // the canvas then shows the whole graph
        if (select is not { Count: > 0 }) return;
        _document.SetSelection(_document.Nodes.Where(node => select.Contains(node.Id)).ToArray());
        _document.FrameSelectionRequested?.Invoke(_document, EventArgs.Empty);
    }

    /// <summary>Selects a node of a picture, also one in a Graph Group there.</summary>
    internal void ShowPictureNode(GraphNodeViewModel owner, Guid node)
    {
        static Guid[]? Find(GraphSnapshot graph, Guid id) => graph.Nodes.Any(item => item.Id == id) ? [] : graph.Nodes
            .Select(item => item.ChildGraph is { } child && Find(child, id) is { } below ? (Guid[])[item.Id, .. below] : null).FirstOrDefault(found => found is not null);
        if (owner.ChildGraph is not { } picture || Find(picture, node) is not { } groups) return;
        if (groups.Length == 0 && _document.CanvasCardOwner?.Id != owner.Id) ShowCardGraph(owner, CardGraph.OpensAsNodes(owner.Parameters, picture), [node]);
        else _document.NavigateToNode([.. _graphPath, owner.Id, .. groups], node);
    }

    /// <summary>Whether this value of a node on the canvas can be a pin of the owner.</summary>
    public bool CanExposePin(GraphNodeViewModel node, string parameterId) => IsCardGraph && !IsReadOnly && !node.IsLocked && Nodes.Contains(node) &&
        ProceduralGraph.CanExpose(node.BaseDefinition.Kind, parameterId);

    /// <summary>Makes a value a pin of the owner, or takes the pin and its wire away.</summary>
    public void SetPinExposed(GraphNodeViewModel node, string parameterId, bool exposed)
    {
        if (!CanExposePin(node, parameterId)) throw new InvalidOperationException("This value cannot be a pin.");
        SetParameter(node, ProceduralGraph.ExposedParameter,
            ProceduralGraph.WithExposed(node.BaseDefinition.Kind, node.Parameters, parameterId, exposed));
    }

    /// <summary>#357, #348: the Noise, Curl Noise, Tiles or Shape on the canvas as the compiler reads it, and the pixels of its texture (null in a material).</summary>
    internal (ProceduralPixelOperation Card, int? Resolution)? PictureCardOnCanvas(GraphNodeViewModel node)
    {
        if (CanvasCardOwner is not { } owner) return null;
        var definition = node.BaseDefinition;
        var graph = new GraphSnapshot([new(node.Id, definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters: node.Parameters)], []);
        var card = ProceduralPixelGraph.PinOperations(graph).FirstOrDefault(op => PictureCards.Has(op.Kind));
        var size = owner.Parameters?.FirstOrDefault(parameter => parameter.Id == "resolution")?.Value.GetInt32() ?? new ProceduralRecipe().Resolution;
        return card is null ? null : (card, ProceduralResourceSchema.Name(owner.Kind) == "ProceduralTexture" ? size : null);
    }

    /// <summary>Puts a preset on a Noise on the canvas, with the nodes it needs, as one undo step.</summary>
    internal void ApplyNoisePreset(GraphNodeViewModel node, string preset)
    {
        var before = CreateSnapshot();
        if (CardOwnerIn(before) is not { } owner || IsReadOnly || node.IsLocked || !Nodes.Contains(node)) throw new InvalidOperationException("The noise cannot be edited.");
        if (PictureGroups.Has(owner.ChildGraph)) throw new InvalidOperationException(LocalizationService.Shared.Get("PictureNodes.Groups.NodesOnly"));
        var recipe = ProceduralPixelGraph.ToRecipe(owner.Kind, owner.ChildGraph!, owner.Parameters);
        var next = NoisePresets.Apply(recipe, Array.FindIndex(recipe.Operations, op => op.Id == node.Id), preset);
        ProceduralResourceSchema.Validate(next, ProceduralResourceSchema.Name(owner.Kind)!);
        var after = DropLostPins(ReplaceGraph(before, _graphPath, 0, ProceduralPixelGraph.FromRecipe(next, owner.Id, owner.ChildGraph)));
        ValidateSnapshot(after);
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, LocalizationService.Shared.Get("Procedural.Edit")) { Canvas = [.. _graphPath] });
    }

    // An edit on the canvas of a card graph can take pins away from its owner: the wires to them go in the same step, as
    // they do for an edit in the stack.
    private GraphSnapshot DropLostPins(GraphSnapshot document)
    {
        LostOuterWires = [];
        var graph = document;
        for (var depth = 0; depth < _graphPath.Count; depth++)
        {
            if (graph.Nodes.FirstOrDefault(node => node.Id == _graphPath[depth]) is not { ChildGraph: { } child } owner) return document;
            if (CardGraph.IsOwner(owner.Kind))
            {
                var pins = GraphNodeViewModel.EffectiveDefinition(GraphNodeDefinition.Find(owner.Kind)!, owner.Parameters, child)
                    .InputPorts!.Select(port => port.Id).ToHashSet(StringComparer.Ordinal);
                var kept = graph.Connections.Where(edge => edge.TargetNodeId != owner.Id || edge.TargetPortId is { } port && pins.Contains(port)).ToArray();
                LostOuterWires = graph.Connections.Except(kept).Select(edge => new LostOuterWire(edge.SourceNodeId,
                    graph.Nodes.FirstOrDefault(node => node.Id == edge.SourceNodeId)?.Name ?? "", edge.SourcePortId, owner.Id, owner.Name, edge.TargetPortId)).ToArray();
                return kept.Length == graph.Connections.Count ? document
                    : ReplaceGraph(document, _graphPath.Take(depth).ToArray(), 0, graph with { Connections = kept });
            }
            graph = child;
        }
        return document;
    }

    internal sealed record LostOuterWire(Guid SourceId, string SourceName, string? SourcePortId, Guid TargetId, string TargetName, string? TargetPortId);

    /// <summary>The wires outside this graph that the last edit removed, because their pin on the owner is gone. Undo brings them back.</summary>
    internal IReadOnlyList<LostOuterWire> LostOuterWires { get; private set; } = [];

    // A material that samples a texture slot without a wire does not compile, once something uses the material.
    private IEnumerable<(Guid NodeId, string Message)> UnwiredTextureProblems() =>
        from node in Nodes
        where ProceduralResourceSchema.Name(node.Definition.Kind) == "ProceduralMaterial" && Connections.Any(edge => edge.Source == node)
        from port in node.Definition.InputPorts ?? []
        where ProceduralResourceSchema.TextureSlot(port.Id) is not null && !Connections.Any(edge => edge.Target == node && edge.TargetPortId == port.Id)
        select (node.Id, LocalizationService.Shared.Get("Messages.MaterialTextureUnwired", node.Name, port.Id[7..]));

    internal sealed record CardPictures(GraphNodeSnapshot Owner, IReadOnlyList<GraphNodeSnapshot?> Textures, IReadOnlyList<GraphConnectionSnapshot> Around);

    // The owner whose picture the nodes on the canvas belong to, also from inside a Graph Group in its graph, and how many steps of the path lead to its level.
    private (GraphNodeSnapshot Owner, int Depth)? PictureOwner()
    {
        if (CanvasCardOwner is { } direct) return (direct, _graphPath.Count - 1);
        (GraphNodeSnapshot, int)? found = null;
        var graph = _rootSnapshot;
        for (var depth = 0; depth < _graphPath.Count; depth++)
        {
            if (graph.Nodes.FirstOrDefault(node => node.Id == _graphPath[depth]) is not { ChildGraph: { } child } owner) return null;
            if (CardGraph.IsOwner(owner.Kind)) found = (owner, depth);
            else if (owner.Kind != GraphNodeKind.GraphGroup) found = null;
            graph = child;
        }
        return found;
    }

    /// <summary>What the pictures on the nodes are drawn from: the owner with the graph on the canvas, the textures wired to it, and the wires around it.</summary>
    internal CardPictures? CardPictureSource()
    {
        if (PictureOwner() is not { } picture) return null;
        var (owner, depth) = picture;
        var around = LiberaFx.Services.CardPictures.ReferencedResources.WithoutReroutes(GraphAt(_rootSnapshot, _graphPath.Take(depth).ToArray())!);
        return new(owner, Enumerable.Range(0, ProceduralResourceSchema.TextureSlots).Select(slot => around.Connections.FirstOrDefault(edge =>
                edge.TargetNodeId == owner.Id && edge.TargetPortId == "texture" + slot) is { } edge &&
            around.Nodes.FirstOrDefault(node => node.Id == edge.SourceNodeId) is { } source &&
            ProceduralResourceSchema.Name(source.Kind) == "ProceduralTexture" ? source : null).ToArray(), around.Connections);
    }

    // To the owner's graph, without a step for Back: the stack opens next.
    private void LeaveCardGraph()
    {
        _restoringNavigation = true;
        try { NavigateToGraph(_graphPath.Count - 1); }
        finally { _restoringNavigation = false; }
    }

    private (Guid Owner, bool ShownAsNodes, bool AsNodes)? CurrentCardSetting() => CanvasCardOwner is { } canvas
        ? (canvas.Id, true, CardGraph.OpensAsNodes(canvas.Parameters))
        : OpenStackOwner is { } stack ? (stack.Id, false, CardGraph.OpensAsNodes(stack.Parameters)) : null;

    private void RaiseCardDisplay()
    {
        var setting = CurrentCardSetting();
        if (setting?.Owner != _cardSetting?.Owner || setting?.ShownAsNodes != _cardSetting?.ShownAsNodes) _cardSetting = setting;
        OnPropertyChanged(nameof(IsCardGraph));
        OnPropertyChanged(nameof(IsCardStackOpen));
        OnPropertyChanged(nameof(HasCardDisplays));
    }

    // Undo and redo of a switch also show the display they bring back.
    private void FollowCardDisplay()
    {
        if (_changingCardDisplay || !HasCardDisplays) return;
        var (before, now) = (_cardSetting, CurrentCardSetting());
        if (before == now) return;
        _cardSetting = now;
        Dispatcher.UIThread.Post(() =>
        {
            if (CurrentCardSetting() is not { } setting || setting != now || setting.AsNodes == setting.ShownAsNodes) return;
            if (setting.AsNodes)
            {
                if (OpenStackOwner is { } stack) ShowCardGraph(stack, true, null);
                return;
            }
            LeaveCardGraph();
            if (Nodes.FirstOrDefault(node => node.Id == setting.Owner) is { } owner) ShowCardGraph(owner, false, null);
        });
    }
}
