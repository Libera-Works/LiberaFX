using System.Text.Json;
using Avalonia;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    public void BeginConnection(GraphNodeViewModel source, string? sourcePortId = null)
    {
        SelectNode(source);
        _pendingOutputPortId = sourcePortId;
        _pendingOutputNode = source;
        OnPropertyChanged(nameof(PendingOutputNode));
        OnPropertyChanged(nameof(PendingOutputPortId));
        SetConnectionStatus("Messages.ChooseInput", source.Name,
            GraphNodeDefinition.DisplayPortType(source.Definition.GetOutputPortType(sourcePortId) ?? source.PortType));
    }

    // Drag from an input: the wire runs from the pointer to this input until it is dropped on an output.
    public void BeginReverseConnection(GraphNodeViewModel target, string? targetPortId = null)
    {
        SelectNode(target);
        _pendingOutputNode = null;
        _pendingOutputPortId = null;
        _pendingInputNode = target;
        _pendingInputPortId = targetPortId;
        OnPropertyChanged(nameof(PendingOutputNode));
        OnPropertyChanged(nameof(PendingInputNode));
        OnPropertyChanged(nameof(PendingInputPortId));
        SetConnectionStatus("Messages.ChooseOutput", target.Name,
            GraphNodeDefinition.DisplayPortType(target.Definition.GetInputPortType(targetPortId) ?? target.PortType));
    }

    public void PreviewConnection(Point point)
    {
        if (_pendingOutputNode is not null || _pendingInputNode is not null)
        {
            ConnectionPreviewPoint = point;
        }
    }

    public void CancelConnection()
    {
        _pendingOutputNode = null;
        _pendingOutputPortId = null;
        _pendingInputNode = null;
        _pendingInputPortId = null;
        ConnectionPreviewPoint = null;
        OnPropertyChanged(nameof(PendingOutputNode));
        OnPropertyChanged(nameof(PendingOutputPortId));
        OnPropertyChanged(nameof(PendingInputNode));
        OnPropertyChanged(nameof(PendingInputPortId));
        ReportStatus(string.Empty);
    }

    // Ends a drag from an input on an output of source.
    public void CompleteReverseConnection(GraphNodeViewModel source, string? sourcePortId = null)
    {
        if (_pendingInputNode is not { } target)
        {
            SetConnectionStatus("Messages.ConnectionFailed");
            return;
        }
        var targetPortId = _pendingInputPortId;
        CancelConnection();
        _pendingOutputNode = source;
        _pendingOutputPortId = sourcePortId;
        CompleteConnection(target, targetPortId, sourcePortId);
    }

    public void CompleteConnection(GraphNodeViewModel target, string? targetPortId = null, string? sourcePortId = null)
    {
        SelectNode(target);

        if (_pendingOutputNode is null)
        {
            SetConnectionStatus("Messages.ChooseOutputFirst");
            return;
        }

        var source = _pendingOutputNode;
        sourcePortId ??= _pendingOutputPortId;
        _pendingOutputNode = null;
        _pendingOutputPortId = null;
        ConnectionPreviewPoint = null;
        OnPropertyChanged(nameof(PendingOutputNode));
        OnPropertyChanged(nameof(PendingOutputPortId));
        var kinds = (source.BaseDefinition.Kind, target.BaseDefinition.Kind);
        if (TryConnectNodes(source, target, out var error, targetPortId, sourcePortId,
            replaceExisting: true, allowAutoConversion: true))
        {
            // #361: a card that took the type of the wire has said so already.
            if (Nodes.Where(node => node.Id == source.Id || node.Id == target.Id).All(node => node.BaseDefinition.Kind == (node.Id == source.Id ? kinds.Item1 : kinds.Item2)))
                SetConnectionStatus("Messages.NodesConnected", source.Name, target.Name);
        }
        else
        {
            if (error is null)
            {
                SetConnectionStatus("Messages.ConnectionFailed");
            }
            else if (MessageLocalization.ErrorKey(error) is { } key)
            {
                SetConnectionStatus(key);
            }
            else
            {
                ConnectionStatus = error;
            }
        }
    }

    /// <summary>#346: connects to the next pin of a group of pins, which the card gets with this wire. One undo step.</summary>
    internal bool TryConnectNextInput(GraphNodeViewModel source, GraphNodeViewModel target, DynamicPinGroupDefinition group, out string? error, string? sourcePortId = null)
    {
        var count = DynamicPinSchema.Count(group, target.Parameters);
        string? refused = null;
        try
        {
            _history.RunCompound(HostTexts.Get("History.Connect", "Connect {0} to {1}", source.DisplayName, target.DisplayName), () =>
            {
                SetParameter(target, group.ParameterId, JsonSerializer.SerializeToElement(count + 1));
                if (!TryConnectNodes(source, target, out refused, DynamicPinSchema.PinId(group, count), sourcePortId)) throw new InvalidOperationException(refused ??= "");
            });
        }
        catch (InvalidOperationException) when (refused is not null) { }
        error = refused;
        return refused is null;
    }

    /// <param name="allowAutoConversion">A conversion node comes between two types that do not fit; it includes <paramref name="takeType"/>.</param>
    /// <param name="takeType">An input or output card without a wire takes the type of this one (#361). The cards of the graph are then new objects with the same IDs.</param>
    public bool TryConnectNodes(
        GraphNodeViewModel source,
        GraphNodeViewModel target,
        out string? error,
        string? targetPortId = null,
        string? sourcePortId = null,
        bool replaceExisting = false,
        bool allowAutoConversion = false,
        bool takeType = false)
    {
        sourcePortId = NamedOutput(source, sourcePortId);
        if (!CanConnectNodes(source, target, out error, targetPortId, sourcePortId, replaceExisting, allowAutoConversion, takeType))
            return false;
        targetPortId = NamedInput(source, sourcePortId, target, targetPortId);
        if ((allowAutoConversion || takeType) && TypeFromWire(CurrentScene(), source, sourcePortId, target, targetPortId, replaceExisting) is { } taken)
        {
            ConnectWithType(source, target, targetPortId, taken, replaceExisting);
            return true;
        }
        var commands = new List<IUndoableCommand>();
        var owned = Array.Empty<GraphNodeViewModel>();
        if (replaceExisting &&
            (target.IsReroute || target.IsNamedRerouteDeclaration ||
             target.Definition.GetInputPortCategory(targetPortId) != GraphPortCategory.Signal))
        {
            owned = CollectOwnedExpressionNodes(target.Id, targetPortId);
            var ownedIds = owned.Select(node => node.Id).ToHashSet();
            var existing = Connections.Where(connection =>
                connection.Target == target && connection.TargetPortId == targetPortId &&
                !ownedIds.Contains(connection.Source.Id) && !ownedIds.Contains(connection.Target.Id)).ToArray();
            foreach (var old in existing)
                commands.Add(new RemoveGraphConnectionCommand(this, old));
            foreach (var oldNode in owned)
                commands.Add(new DeleteGraphNodeCommand(this, oldNode));
        }

        if (allowAutoConversion &&
            TryResolveAutoConversion(CurrentScene(), source, target, targetPortId, sourcePortId, replaceExisting, out var conversionRule) &&
            conversionRule is not null)
        {
            var midX = Math.Round((source.X + target.X) * 0.5);
            var midY = Math.Round((source.Y + target.Y) * 0.5);
            var converter = new GraphNodeViewModel(
                this,
                conversionRule.Node,
                conversionRule.Node.Name,
                midX,
                midY,
                id: Guid.NewGuid());
            commands.Add(new AddGraphNodeCommand(this, converter, Nodes.Count - owned.Length));
            commands.Add(new AddGraphConnectionCommand(this, source, converter,
                targetPortId: conversionRule.InputPortId, sourcePortId: sourcePortId));
            commands.Add(new AddGraphConnectionCommand(this, converter, target,
                targetPortId: targetPortId, sourcePortId: conversionRule.OutputPortId));
            ExecuteEdit(new CompositeUndoableCommand(
                HostTexts.Get("History.ConnectVia", "Connect {0} to {1} via {2}", source.DisplayName, target.DisplayName, converter.DisplayName), commands));
            return true;
        }

        var add = new AddGraphConnectionCommand(this, source, target,
            targetPortId: targetPortId, sourcePortId: sourcePortId);
        if (commands.Count > 0)
        {
            commands.Add(add);
            ExecuteEdit(new CompositeUndoableCommand(add.Description, commands));
            return true;
        }
        ExecuteEdit(add);
        return true;
    }

    public bool CanConnectNodes(GraphNodeViewModel source, GraphNodeViewModel target, out string? error,
        string? targetPortId = null, string? sourcePortId = null, bool replaceExisting = false,
        bool allowAutoConversion = false, bool takeType = false)
    {
        error = WireProblem(CurrentScene(), source, target, NamedInput(source, NamedOutput(source, sourcePortId), target, targetPortId), NamedOutput(source, sourcePortId), replaceExisting, allowAutoConversion, takeType);
        return error is null;
    }

    internal const string InputTaken = "The target input is already connected.";

    private readonly record struct Wire(GraphNodeViewModel Source, string? SourcePortId, GraphNodeViewModel Target, string? TargetPortId);

    /// <summary>What a new wire is judged against: the graph as it is, or with the nodes and the wires that a plan brings before it.</summary>
    private readonly record struct WireScene(IReadOnlyCollection<GraphNodeViewModel> Nodes, IReadOnlyCollection<Wire> Connections);

    private WireScene CurrentScene() => new(Nodes, Connections.Select(connection =>
        new Wire(connection.Source, connection.SourcePortId, connection.Target, connection.TargetPortId)).ToArray());

    private static string? NamedOutput(GraphNodeViewModel source, string? port) =>
        port ?? (source.BaseDefinition.Kind.Value == "InstanceAge" ? "value" : GraphPortMessages.OnlyOutput(source.Definition));

    /// <summary>Without a name the first input, or, when it cannot take the value, the first one of its type: a vector goes to Position of a Transform, whose first pin is Parent.</summary>
    internal static string? NamedInput(GraphNodeViewModel source, string? sourcePort, GraphNodeViewModel target, string? port)
    {
        if (port is not null || target.Definition.InputPorts?.FirstOrDefault() is not { } first) return port;
        if (GraphPolymorphism.ShapingInputs(target.BaseDefinition.Kind, target.IsPolymorphic) is not null || source.IsAnyReroute || source.Definition.GetOutputPortType(sourcePort) is not { } type) return first.Id;
        string? TypeOf(GraphInputPortDefinition input) => target.Definition.GetInputPortType(input.Id);
        return TypeOf(first) == type || GraphMatrixTypes.IsMatrix(TypeOf(first)) == GraphMatrixTypes.IsMatrix(type) ? first.Id
            : target.Definition.InputPorts.FirstOrDefault(input => TypeOf(input) == type)?.Id ?? first.Id;
    }

    /// <summary>The one rule for a new wire, of a single wire and of every wire of a plan: why it is refused, or null.</summary>
    private string? WireProblem(WireScene scene, GraphNodeViewModel source, GraphNodeViewModel target, string? targetPortId, string? sourcePortId,
        bool replaceExisting = false, bool allowAutoConversion = false, bool takeType = false)
    {
        string? error;
        if (IsReadOnly) return LocalizationService.Shared.Get("Inline.Locked");
        if (!scene.Nodes.Contains(source) || !scene.Nodes.Contains(target))
        {
            error = "Both nodes must belong to this graph.";
            return error;
        }

        if (source == target)
        {
            error = "A node cannot connect to itself.";
            return error;
        }

        if (source.IsComment || target.IsComment)
        {
            error = "Comment nodes do not have ports.";
            return error;
        }
        if (target.Definition.InputPorts is { } ports)
        {
            if (targetPortId is null || !ports.Any(port => port.Id == targetPortId))
            {
                error = "The target input port does not exist.";
                return error;
            }
            if (!replaceExisting &&
                (target.IsReroute || target.IsNamedRerouteDeclaration ||
                 target.Definition.GetInputPortCategory(targetPortId) != GraphPortCategory.Signal) &&
                scene.Connections.Any(connection => connection.Target == target && connection.TargetPortId == targetPortId))
            {
                error = InputTaken;
                return error;
            }
            if (replaceExisting && CollectOwnedExpressionNodes(target.Id, targetPortId).Contains(source))
            {
                error = "A node of the replaced expression cannot be the new source.";
                return error;
            }
        }
        else if (targetPortId is not null)
        {
            error = "The target input port does not exist.";
            return error;
        }

        if (source.Definition.OutputPorts is { } outputPorts)
        {
            if (sourcePortId is null || !outputPorts.Any(port => port.Id == sourcePortId))
            {
                error = "The source output port does not exist.";
                return error;
            }
        }
        else if (sourcePortId is not null)
        {
            error = "The source output port does not exist.";
            return error;
        }

        // The wire that the new one takes the place of says nothing about the types.
        var typed = replaceExisting ? Without(scene, target, targetPortId) : scene;
        var sourceEffective = OutputEnd(typed, source, sourcePortId);
        var targetEffective = InputEnd(typed, target, targetPortId);

        // #121: a wire carries only value types this place can carry (no Signals in a Render Graph, only GPU values
        // in a GPU Render Graph). Reroutes and group boundaries take their type from the wire, so this guards them.
        var place = CurrentPlace;
        foreach (var end in new[] { sourceEffective, targetEffective })
        {
            if (end is not { } carried) continue;
            var type = carried.Category == GraphPortCategory.Signal ? "Signal" : carried.PortType;
            if (!NodeAvailability.Carries(place, type))
            {
                error = LocalizationService.Shared.Get("NodeAvailability.WireType",
                    GraphNodeDefinition.DisplayPortType(type), PlaceLabel(place));
                return error;
            }
        }

        if (sourceEffective?.Category == GraphPortCategory.Signal &&
            scene.Connections.Any(connection => connection.Source == source && connection.SourcePortId == sourcePortId))
        {
            error = LocalizationService.Shared.Get("Editor.Sequence.SingleDestination");
            return error;
        }

        if (sourceEffective is { } srcEff && targetEffective is { } dstEff &&
            !SelectTakes(scene, source, srcEff.PortType, srcEff.Category, target, dstEff.PortType, targetPortId) &&
            (srcEff.Category != dstEff.Category || !MayFit(typed, srcEff, dstEff)))
        {
            if ((allowAutoConversion || takeType) && TypeFromWire(scene, source, sourcePortId, target, targetPortId, replaceExisting) is not null)
            {
                // The card takes the type of the wire.
            }
            else if (allowAutoConversion &&
                TryResolveAutoConversion(scene, source, target, targetPortId, sourcePortId, replaceExisting, out _))
            {
                // A unique explicit conversion node will be auto-inserted on connection.
            }
            else
            {
                error = "Port categories and data types must match.";
                if (srcEff.Category == GraphPortCategory.Parameter && dstEff.Category == GraphPortCategory.Parameter)
                {
                    error = LocalizationService.Shared.Get("Messages.Error.PortTypeMismatch") + " " +
                        GraphConversionPresentation.Describe(
                            new GraphConversionRegistry(AvailableNodeDefinitions).Resolve(
                                srcEff.PortType, dstEff.PortType));
                }

                return error;
            }
        }

        if (scene.Connections.Any(connection =>
                connection.Source == source && connection.Target == target &&
                connection.TargetPortId == targetPortId && connection.SourcePortId == sourcePortId))
        {
            error = "These ports are already connected.";
            return error;
        }

        if (WouldCreateCycle(source.Id, target.Id,
                scene.Connections.Select(connection => (connection.Source.Id, connection.Target.Id))))
        {
            error = "Connections cannot create a cycle.";
            return error;
        }

        return null;
    }

    public void DisconnectConnection(GraphConnectionViewModel connection)
    {
        if (!Connections.Contains(connection)) return;
        var owned = CollectOwnedExpressionNodes(connection.Target.Id, connection.TargetPortId);
        if (owned.Length == 0)
        {
            ExecuteEdit(new RemoveGraphConnectionCommand(this, connection));
        }
        else
        {
            var ownedIds = owned.Select(node => node.Id).ToHashSet();
            var commands = new List<IUndoableCommand>();
            var remove = new RemoveGraphConnectionCommand(this, connection);
            if (!ownedIds.Contains(connection.Source.Id) && !ownedIds.Contains(connection.Target.Id))
                commands.Add(remove);
            foreach (var oldNode in owned)
                commands.Add(new DeleteGraphNodeCommand(this, oldNode));
            ExecuteEdit(commands.Count == 1
                ? commands[0]
                : new CompositeUndoableCommand(remove.Description, commands));
        }
        SetConnectionStatus("Messages.ConnectionRemoved");
    }

    /// <summary>#359: a Select without a wire takes the type of its first one (<see cref="SelectSchema"/>); its chooser takes a number or a Bool.</summary>
    private bool SelectTakes(WireScene scene, GraphNodeViewModel source, string sourceType, GraphPortCategory category, GraphNodeViewModel target,
        string targetType, string? targetPortId)
    {
        if (category != GraphPortCategory.Parameter) return false;
        bool Untyped(GraphNodeViewModel select, string? replaced) => !scene.Connections.Any(connection =>
            connection.Target == select && connection.TargetPortId != replaced && SelectSchema.IsValuePort(connection.TargetPortId));
        if (SelectSchema.IsNode(target.BaseDefinition.Kind) && SelectSchema.Accepts(target.Definition, targetPortId, sourceType,
                Untyped(target, targetPortId) && scene.Connections.Where(connection => connection.Source == target).All(connection =>
                    connection.Target.IsAnyReroute || InputEnd(scene, connection.Target, connection.TargetPortId) is { Node: { } taker } next &&
                        WireTypes.MayFit([sourceType], taker.BaseDefinition.Kind, taker.IsPolymorphic, next.Port, next.PortType, PictureGroups.IsPicture(CurrentPlace))))) return true;
        return SelectSchema.IsNode(source.BaseDefinition.Kind) && !target.IsAnyReroute && SelectSchema.Carries(targetType) &&
            Untyped(source, null) && !scene.Connections.Any(connection => connection.Source == source) &&
            target.Definition.GetInputPortCategory(targetPortId) == GraphPortCategory.Parameter;
    }

    private bool TryResolveAutoConversion(
        WireScene scene,
        GraphNodeViewModel source,
        GraphNodeViewModel target,
        string? targetPortId,
        string? sourcePortId,
        bool replaceExisting,
        out GraphConversionRule? rule)
    {
        rule = null;
        var typed = replaceExisting ? Without(scene, target, targetPortId) : scene;
        var sourceEffective = OutputEnd(typed, source, sourcePortId);
        var targetEffective = InputEnd(typed, target, targetPortId);
        if (sourceEffective is not { Category: GraphPortCategory.Parameter } srcEff ||
            targetEffective is not { Category: GraphPortCategory.Parameter } dstEff ||
            MayFit(typed, srcEff, dstEff) ||
            SelectTakes(scene, source, srcEff.PortType, srcEff.Category, target, dstEff.PortType, targetPortId))
        {
            return false;
        }

        var resolution = new GraphConversionRegistry(AvailableNodeDefinitions).Resolve(srcEff.PortType, dstEff.PortType);
        if (resolution.Status != GraphConversionStatus.Unique)
        {
            return false;
        }

        var candidate = resolution.Candidates[0];
        if (!CanCreateNode(candidate.Node.Kind, out _))
        {
            return false;
        }

        rule = candidate;
        return true;
    }

    private void RefreshSelectedConnections()
    {
        foreach (var stale in SelectedConnections.Where(connection => !Connections.Contains(connection)).ToArray())
        {
            stale.IsSelected = false;
            SelectedConnections.Remove(stale);
        }
        OnPropertyChanged(nameof(HasAnySelection));
        DeleteSelectedNodeCommand?.NotifyCanExecuteChanged();
        IncidentConnections.Clear();
        if (SelectedNode is null)
        {
            return;
        }

        foreach (var connection in Connections.Where(connection =>
                     !connection.Source.IsExpressionNode && !connection.Target.IsExpressionNode &&
                     (connection.Source == SelectedNode || connection.Target == SelectedNode)))
        {
            IncidentConnections.Add(connection);
        }
    }

    private static bool WouldCreateCycle(
        Guid sourceId,
        Guid targetId,
        IEnumerable<(Guid SourceId, Guid TargetId)> connections)
    {
        var outgoing = connections.ToLookup(connection => connection.SourceId, connection => connection.TargetId);
        var visited = new HashSet<Guid>();
        var pending = new Stack<Guid>();
        pending.Push(targetId);
        while (pending.TryPop(out var node))
        {
            if (node == sourceId)
            {
                return true;
            }

            if (visited.Add(node))
            {
                foreach (var next in outgoing[node])
                {
                    pending.Push(next);
                }
            }
        }

        return false;
    }

    public GraphNodeViewModel? InsertRerouteOnConnection(GraphConnectionViewModel connection, double x, double y)
    {
        if (IsReadOnly || !Connections.Contains(connection) ||
            connection.Source.IsExpressionNode || connection.Target.IsExpressionNode)
        {
            SetConnectionStatus("Messages.RerouteUnavailable");
            return null;
        }
        var definition = AvailableNodeDefinitions.FirstOrDefault(item => item.Kind.Value == "Reroute");
        if (definition is null)
        {
            SetConnectionStatus("Messages.RerouteUnavailable");
            return null;
        }

        var reroute = new GraphNodeViewModel(
            this,
            definition,
            definition.Name,
            x - 12,
            y - 12,
            id: Guid.NewGuid());
        var first = new GraphConnectionViewModel(connection.Source, reroute, "in", connection.SourcePortId);
        var second = new GraphConnectionViewModel(reroute, connection.Target, connection.TargetPortId, "out");
        ExecuteEdit(new InsertOnWireCommand(this, connection, reroute, first, second));
        SelectNode(reroute);
        return reroute;
    }

    public void InsertReroutesOnConnections(IEnumerable<GraphConnectionViewModel> connections)
    {
        var selected = connections.Where(connection =>
            Connections.Contains(connection) && !connection.Source.IsExpressionNode && !connection.Target.IsExpressionNode)
            .Distinct().ToArray();
        if (selected.Length == 0)
        {
            return;
        }
        var definition = AvailableNodeDefinitions.FirstOrDefault(item => item.Kind.Value == "Reroute")
            ?? throw new InvalidOperationException(LocalizationService.Shared.Get("Messages.RerouteUnavailable"));
        var commands = new List<IUndoableCommand>();
        var created = new List<GraphNodeViewModel>();
        // Wires from one output share one reroute, which stands before the nearest of their ends (#358).
        foreach (var bundle in selected.GroupBy(connection => (connection.Source, connection.SourcePortId)))
        {
            var wires = bundle.ToArray();
            var place = wires.Length == 1
                ? new Point((wires[0].StartX + wires[0].EndX) / 2, (wires[0].StartY + wires[0].EndY) / 2)
                : new Point((wires[0].StartX + wires.Min(wire => wire.EndX)) / 2, wires[0].StartY);
            var reroute = new GraphNodeViewModel(this, definition, definition.Name, place.X - 12, place.Y - 12);
            created.Add(reroute);
            for (var index = 0; index < wires.Length; index++)
                commands.Add(new InsertOnWireCommand(this, wires[index], reroute,
                    index == 0 ? new GraphConnectionViewModel(wires[0].Source, reroute, "in", wires[0].SourcePortId) : null,
                    new GraphConnectionViewModel(reroute, wires[index].Target, wires[index].TargetPortId, "out")));
        }
        ExecuteEdit(new CompositeUndoableCommand(LocalizationService.Shared.Get("Messages.History.InsertReroutes"), commands));
        SetSelection(created);
    }

    public void RemoveRerouteAndReconnect(GraphNodeViewModel reroute)
    {
        if (IsReadOnly || !Nodes.Contains(reroute) || !reroute.IsReroute)
        {
            throw new InvalidOperationException("An editable reroute in the current graph is required.");
        }
        var incoming = Connections.Where(edge => edge.Target == reroute).ToArray();
        var outgoing = Connections.Where(edge => edge.Source == reroute).ToArray();
        if (incoming.Length != 1 || outgoing.Length == 0)
        {
            throw new InvalidOperationException("The reroute must have one input and at least one output to reconnect.");
        }
        var source = incoming[0];
        var commands = new List<IUndoableCommand> { new DeleteGraphNodeCommand(this, reroute) };
        foreach (var edge in outgoing)
        {
            commands.Add(new AddGraphConnectionCommand(this, source.Source, edge.Target,
                targetPortId: edge.TargetPortId, sourcePortId: source.SourcePortId));
        }
        ExecuteEdit(new CompositeUndoableCommand(LocalizationService.Shared.Get("Messages.History.RemoveReroute"), commands));
    }

    internal static string? GetNamedRerouteName(GraphNodeViewModel node) =>
        node.Parameters?.FirstOrDefault(p => p.Id == "name")?.Value is
            { ValueKind: System.Text.Json.JsonValueKind.String } value
            ? value.GetString()?.Trim()
            : null;

    /// <summary>What a wire ends at: a real port, with the type that it has now, or the value of a name of the graph around. That one has no node
    /// here (<paramref name="Node"/> is null), gives a value and keeps its type <paramref name="Outer"/> whatever is connected.</summary>
    private readonly record struct WireEnd(GraphNodeViewModel? Node, string? Port, bool IsOutput, (GraphPortCategory Category, string Type) Outer = default)
    {
        public GraphPortCategory Category => Node is null ? Outer.Category : IsOutput ? Node.Definition.GetOutputPortCategory(Port) : Node.Definition.GetInputPortCategory(Port);
        public string PortType => Node is null ? Outer.Type : (IsOutput ? Node.Definition.GetOutputPortType(Port) : Node.Definition.GetInputPortType(Port)) ?? Node.PortType;
    }

    private static WireEnd? OutputEnd(WireScene scene, GraphNodeViewModel node, string? port) => node.IsAnyReroute ? ResolveReroutePort(scene, node) : new(node, port, true);
    private static WireEnd? InputEnd(WireScene scene, GraphNodeViewModel node, string? port) => node.IsAnyReroute ? ResolveReroutePort(scene, node) : new(node, port, false);

    private static WireScene Without(WireScene scene, GraphNodeViewModel target, string? port) =>
        scene with { Connections = scene.Connections.Where(wire => wire.Target != target || wire.TargetPortId != port).ToArray() };

    /// <summary>#644: whether the types of a wire fit, or can still fit once the nodes that take their type from their wires have all of them (<see cref="WireTypes"/>).</summary>
    private bool MayFit(WireScene scene, WireEnd source, WireEnd target)
    {
        var gives = TypesOf(scene, source);
        var picture = PictureGroups.IsPicture(CurrentPlace);
        // Two outputs meet where a name or a reroute has its value already; no pin of a node takes part there.
        return target is { IsOutput: false, Node: { } taker } ? WireTypes.MayFit(gives, taker.BaseDefinition.Kind, taker.IsPolymorphic, target.Port, target.PortType, picture)
            : gives.Any(type => TypesOf(scene, target).Any(other => WireTypes.Fits(type, other, default, false, null, picture)));
    }

    private static IEnumerable<string> TypesOf(WireScene scene, WireEnd end) => end.Node is not { } node ? [end.PortType] : !end.IsOutput
        ? WireTypes.OfInput(node.BaseDefinition.Kind, node.IsPolymorphic, end.Port, end.PortType)
        : IsOpen(scene, node) && GraphPolymorphism.TryFamily(node.BaseDefinition.Kind, out var family)
            ? family.Variants.Values.Select(variant => variant.GetOutputPortType(end.Port) ?? variant.PortType).Distinct()
        : node.BaseDefinition.AnyPins.Contains(Converter.Language.ContentText.AnyOutput(end.Port ?? "value")) && IsOpen(scene, node) ? Converter.Language.ContentText.Widths : [end.PortType];

    /// <summary>The types that an output can have, for a list of nodes that could follow it.</summary>
    internal IReadOnlyList<string> OutputTypes(GraphNodeViewModel node, string? port) => [.. TypesOf(CurrentScene(), new(node, port, true))];

    /// <summary>Whether a further wire can still change the type of a node that takes it from its wires.</summary>
    private static bool IsOpen(WireScene scene, GraphNodeViewModel node, HashSet<GraphNodeViewModel>? visited = null)
    {
        if (!(visited ??= []).Add(node)) return false;
        if (SelectSchema.IsNode(node.BaseDefinition.Kind))
            return !scene.Connections.Any(wire => wire.Target == node && SelectSchema.IsValuePort(wire.TargetPortId));
        if (GraphPolymorphism.ShapingInputs(node.BaseDefinition.Kind, node.IsPolymorphic) is not { } shaping) return false;
        var open = false;
        foreach (var port in shaping)
        {
            var wire = scene.Connections.FirstOrDefault(item => item.Target == node && item.TargetPortId == port);
            if (wire.Source is null || OutputEnd(scene, wire.Source, wire.SourcePortId) is not { IsOutput: true } given || given.Node is { } giver && IsOpen(scene, giver, visited)) open = true;
            else if (given.PortType != GraphPolymorphism.ScalarType) return false;
        }
        return open;
    }

    /// <summary>The first real port in the chain of a reroute, or the name of the graph around that it reads.</summary>
    private static WireEnd? ResolveReroutePort(
        WireScene scene, GraphNodeViewModel node, HashSet<Guid>? visited = null)
    {
        visited ??= [];
        if (!visited.Add(node.Id)) return null;
        if (node.IsNamedRerouteUsage && GetNamedRerouteName(node) is { Length: > 0 } usageName)
        {
            var declaration = scene.Nodes.FirstOrDefault(candidate =>
                candidate.IsNamedRerouteDeclaration &&
                string.Equals(GetNamedRerouteName(candidate), usageName, StringComparison.Ordinal));
            if (declaration is not null && ResolveReroutePort(scene, declaration, visited) is { } declared)
            {
                return declared;
            }
            if (declaration is null && node.OuterName(usageName) is { } outer) return new(null, null, true, outer);
        }
        foreach (var edge in scene.Connections)
        {
            if (edge.Target == node)
            {
                if (!edge.Source.IsAnyReroute)
                {
                    return new(edge.Source, edge.SourcePortId, true);
                }
                if (ResolveReroutePort(scene, edge.Source, visited) is { } upstream) return upstream;
            }
            if (edge.Source == node)
            {
                if (!edge.Target.IsAnyReroute)
                {
                    return new(edge.Target, edge.TargetPortId, false);
                }
                if (ResolveReroutePort(scene, edge.Target, visited) is { } downstream) return downstream;
            }
        }
        if (node.IsNamedRerouteDeclaration && GetNamedRerouteName(node) is { Length: > 0 } declName)
        {
            foreach (var usage in scene.Nodes.Where(candidate =>
                candidate.IsNamedRerouteUsage &&
                string.Equals(GetNamedRerouteName(candidate), declName, StringComparison.Ordinal)))
            {
                if (ResolveReroutePort(scene, usage, visited) is { } fromUsage) return fromUsage;
            }
        }
        return null;
    }

    /// <param name="first">The wire into the reroute; null when an earlier command of the edit has added the reroute.</param>
    private sealed class InsertOnWireCommand(
        GraphWorkspaceViewModel graph,
        GraphConnectionViewModel original,
        GraphNodeViewModel reroute,
        GraphConnectionViewModel? first,
        GraphConnectionViewModel second,
        string? description = null) : IUndoableCommand
    {
        private int _originalIndex;
        public string Description => description ?? LocalizationService.Shared.Get("Messages.History.InsertReroute",
            original.Source.Name, original.Target.Name);

        public void Execute()
        {
            _originalIndex = graph.Connections.IndexOf(original);
            graph.RemoveConnection(original);
            if (first is not null)
            {
                graph.AddNode(reroute, graph.Nodes.Count);
                graph.AddConnection(first, graph.Connections.Count);
            }
            graph.AddConnection(second, graph.Connections.Count);
        }

        public void Undo()
        {
            graph.RemoveConnection(second);
            if (first is not null)
            {
                graph.RemoveConnection(first);
                graph.RemoveNode(reroute);
            }
            graph.AddConnection(original, _originalIndex >= 0 ? _originalIndex : graph.Connections.Count);
        }
    }
}
