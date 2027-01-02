using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>The nodes and wires built for an input field expression (#621).</summary>
internal sealed record ConvertedExpression(
    IReadOnlyList<GraphNodeSnapshot> Nodes,
    IReadOnlyList<GraphConnectionSnapshot> Wires);

/// <summary>Turns an <see cref="EffectExpression"/> into ordinary graph nodes and wires for one input of a node, and back into text.</summary>
internal static partial class ExpressionNodes
{
    public static ConvertedExpression ToNodes(
        GraphSnapshot graph,
        Guid ownerId,
        string? portId,
        string text,
        GraphNodeKind? graphOwner = null,
        IReadOnlyDictionary<Guid, string>? knownNames = null,
        OuterNames? outer = null)
    {
        ArgumentNullException.ThrowIfNull(graph);
        ArgumentNullException.ThrowIfNull(text);

        var owner = graph.Nodes.FirstOrDefault(node => node.Id == ownerId)
            ?? throw new InvalidOperationException($"Owner node '{ownerId}' was not found in the graph.");
        if (owner.Kind == GraphNodeKind.Comment || EffectReader.IsClosed(owner.Kind) || UnknownNodes.IsUnknown(owner.Kind))
            throw new InvalidOperationException($"'{owner.Name}' cannot own an expression.");

        var removedIds = CollectOwnedExpressionIds(graph.Nodes, ownerId, portId);
        var baseNodes = graph.Nodes.Where(node => !removedIds.Contains(node.Id)).ToArray();
        var baseWires = graph.Connections.Where(wire =>
            !removedIds.Contains(wire.SourceNodeId) &&
            !removedIds.Contains(wire.TargetNodeId) &&
            !(wire.TargetNodeId == ownerId && wire.TargetPortId == portId)).ToArray();
        var baseGraph = graph with { Nodes = baseNodes, Connections = baseWires };

        IReadOnlyDictionary<Guid, GraphNodeDefinition> resolvedBase;
        try { resolvedBase = GraphPolymorphism.Resolve(baseGraph, outer); }
        catch (Exception error) when (error is InvalidDataException or KeyNotFoundException or InvalidOperationException or ArgumentException)
        {
            throw new InvalidOperationException($"Could not resolve graph types: {error.Message}", error);
        }

        var ownerDefinition = resolvedBase[ownerId];
        if (!GraphValidator.HasExpressionInput(ownerDefinition, portId))
            throw new InvalidOperationException($"'{owner.Name}' has no input '{portId}'.");
        if (ownerDefinition.GetInputPortCategory(portId) == GraphPortCategory.Signal)
            throw LineParser.Error(1, "A Signal input cannot take a value expression.");

        var nonComments = baseNodes.Where(node => node.Kind != GraphNodeKind.Comment)
            .Select(node => (node, EffectReader.IsClosed(node.Kind))).ToArray();
        var lineNames = LineNames.Of(nonComments, baseWires,
            knownNames ?? graph.Lines?.Names ?? new Dictionary<Guid, string>(), root: graphOwner is null, nameUnwired: true);
        var idToName = new Dictionary<Guid, string>(nonComments.Length);
        var takenNames = new HashSet<string>(lineNames, StringComparer.Ordinal);
        for (var index = 0; index < nonComments.Length; index++)
            idToName[nonComments[index].node.Id] = lineNames[index];

        var existingByName = new Dictionary<string, (GraphNodeSnapshot Node, NodePins Pins, bool Closed)>(StringComparer.Ordinal);
        for (var index = 0; index < nonComments.Length; index++)
        {
            var (node, closed) = nonComments[index];
            if (node.ExpressionOwner is not null) continue;
            var pins = NodePins.Of(closed ? null : resolvedBase[node.Id], node.ChildGraph, idToName.GetValueOrDefault);
            existingByName[lineNames[index]] = (node, pins, closed);
        }

        var downstreamOfOwner = ReachableDownstream(ownerId, baseWires);

        var nextTemp = 0;
        string NextName(int _)
        {
            while (true)
            {
                var candidate = $"v{nextTemp++}";
                if (takenNames.Add(candidate)) return candidate;
            }
        }

        var expression = EffectExpression.Read(text, NextName);
        IReadOnlyList<EffectLine> linesToBuild = expression.Lines;
        Operand resultOperand = expression.Result;
        if (linesToBuild.Count == 0 && expression.Result is LiteralOperand soloLiteral)
        {
            var valueName = NextName(0);
            linesToBuild = [new EffectLine(LineForm.Value, valueName, "", soloLiteral.Column, [new(null, soloLiteral, soloLiteral.Column)])];
            resultOperand = new WireOperand(valueName, null, soloLiteral.Column);
        }

        var mark = new ExpressionOwner(ownerId, portId);
        var ownerRenderer = graphOwner is { } containerKind ? GraphNodeDefinition.Find(containerKind) : null;
        var exprByName = new Dictionary<string, (GraphNodeSnapshot Node, NodePins Pins)>(StringComparer.Ordinal);
        var createdNodes = new List<GraphNodeSnapshot>(linesToBuild.Count);
        var createdWires = new List<(GraphConnectionSnapshot Wire, int Column)>();
        var total = linesToBuild.Count;

        // A mistake says the part of the formula, as nobody knows the names of the hidden nodes.
        string Said(GraphNodeSnapshot node)
        {
            if (node.ReadsParameter is { } read) return $"{idToName[read.NodeId]}.{(baseNodes.FirstOrDefault(item => item.Id == read.NodeId) is { } from ? NodePins.Of(GraphNodeDefinition.Find(from.Kind), null, static _ => null).ReadText(read.ParameterId) : read.ParameterId)}";
            if (linesToBuild.Any(line => line.Name == node.Name) && createdNodes.Contains(node))
                return EffectExpression.Write(new WireOperand(node.Name, null, 1), wire => wire.Pin is null ? linesToBuild.FirstOrDefault(line => line.Name == wire.Name) : null);
            return createdNodes.Contains(node) ? EffectCalls.Name(node.Kind) ?? node.Name : node.Name;
        }

        // node.value, where that is no output: a constant that follows the number on the card of that node. Read twice, it is one node.
        (GraphNodeSnapshot Node, NodePins Pins, bool Closed) Source(ref WireOperand value)
        {
            // A value that takes nothing needs no brackets: time is time(). A node of that name goes first.
            if (value.Pin is null && !exprByName.ContainsKey(value.Name) && !existingByName.ContainsKey(value.Name) && Alone(value.Name) is { } alone)
            {
                if (createdNodes.FirstOrDefault(node => node.Kind == alone.Kind && node.Parameters is null or { Count: 0 }) is not { } own)
                {
                    var name = NextName(0);
                    own = new(Guid.NewGuid(), alone.Kind, name, owner.X - 280 * (total + 1), owner.Y + 80 * createdNodes.Count, alone.PortType, alone.PortCategory) { ExpressionOwner = mark };
                    idToName[own.Id] = name;
                    exprByName[name] = (own, NodePins.Of(alone, null, idToName.GetValueOrDefault));
                    createdNodes.Add(own);
                }
                value = value with { Name = idToName[own.Id] };
            }
            var found = ResolveSource(value, exprByName, existingByName);
            if (value.Pin is not { } pin || found.Closed || exprByName.ContainsKey(value.Name) || found.Pins.Output(pin) is not null ||
                ParameterReads.Find(found.Pins, pin) is not { } parameter) return found;
            if (baseWires.Any(wire => wire.TargetNodeId == found.Node.Id && (wire.TargetPortId ?? ParameterReads.Value) == parameter.Id))
                throw LineParser.Error(value.Column, $"'{value.Name}.{pin}' has no number: a wire or a formula gives its value.");
            var made = createdNodes.FirstOrDefault(node => node.ReadsParameter == new ParameterReference(found.Node.Id, parameter.Id));
            if (made is null)
            {
                var name = NextName(0);
                made = ParameterReads.Make(found.Node, parameter, Guid.NewGuid(), name) with { X = owner.X - 280 * (total + 1), Y = owner.Y + 80 * createdNodes.Count, ExpressionOwner = mark };
                idToName[made.Id] = name;
                exprByName[name] = (made, NodePins.Of(GraphNodeDefinition.Find(made.Kind), null, idToName.GetValueOrDefault));
                createdNodes.Add(made);
            }
            value = value with { Name = idToName[made.Id], Pin = null };
            return (made, exprByName[value.Name].Pins, false);
        }

        for (var lineIndex = 0; lineIndex < linesToBuild.Count; lineIndex++)
        {
            var line = linesToBuild[lineIndex];
            if (line.Form == LineForm.Infix && line.Word is not ("+" or "-" or "*" or "/"))
                throw LineParser.Error(line.WordColumn, $"'{line.Word}' cannot be used in an expression.");
            if (line.Form is not (LineForm.Infix or LineForm.Call or LineForm.Value))
                throw LineParser.Error(line.WordColumn, $"'{line.Word}' cannot be used in an expression.");

            var (definition, kind) = EffectReader.IdentifyLine(line, graphOwner, allowUnknown: false);
            if (definition is null || UnknownNodes.IsUnknown(definition) ||
                definition.Kind == GraphNodeKind.Comment || definition.Kind == NamedValues.Declaration ||
                EffectReader.NeedsGraph(definition.Kind))
                throw LineParser.Error(line.WordColumn, $"'{line.Word}' cannot be used in an expression.");

            var tempPins = NodePins.Of(definition, null, idToName.GetValueOrDefault);
            if (!tempPins.First(false, out _))
                throw LineParser.Error(line.WordColumn, $"'{line.Word}' gives no value.");

            var nodeId = Guid.NewGuid();
            var built = EffectReader.BuildLineNode(
                line, definition, kind, line.Name!, nodeId, child: null, idToName.GetValueOrDefault,
                data: null, ownerRenderer: ownerRenderer, linkId: null, layoutNameOverride: null,
                addKeyIds: static (_, _) => { }, readComponents: static (_, _, col) => throw LineParser.Error(col, "Data values ('@') cannot be written inside an expression."),
                allowData: false, allowHeld: false);

            var node = built with
            {
                X = owner.X - 280 * Math.Max(1, total - lineIndex),
                Y = owner.Y + (lineIndex % 2 == 0 ? 0 : 80),
                IsPolymorphic = GraphPolymorphism.TryFamily(definition.Kind, out _),
                ExpressionOwner = mark
            };
            var pins = NodePins.Of(NodePins.Effective(node), null, idToName.GetValueOrDefault);

            var argIndex = -1;
            var usedInputs = new HashSet<string>(StringComparer.Ordinal);
            foreach (var argument in EffectReader.LineArguments(line))
            {
                argIndex++;
                if (argument.Value is not WireOperand wireValue) continue;

                var inputPin = EffectReader.ResolveLineInput(pins, line.Form, argument, argIndex, allowPinIdNote: false, out _);
                if (definition.GetInputPortCategory(inputPin) == GraphPortCategory.Signal)
                    throw LineParser.Error(argument.Column, "A Signal input cannot be wired in an expression.");
                if (!usedInputs.Add(inputPin ?? string.Empty))
                    throw LineParser.Error(wireValue.Column, "This pin has a wire already.");
                if (inputPin is not null && built.Parameters?.Any(parameter => parameter.Id == inputPin) == true)
                    throw LineParser.Error(argument.Column, $"'{inputPin}' has two values.");

                var (sourceNode, sourcePins, sourceClosed) = Source(ref wireValue);
                if (downstreamOfOwner.Contains(sourceNode.Id))
                    throw LineParser.Error(wireValue.Column, sourceNode.Id == ownerId ? "A line cannot use its own value." : "The wires would make a cycle.");

                var outputPin = EffectReader.ResolveLineOutput(sourcePins, sourceClosed, wireValue, signal: false, any: false, allowPinIdNote: false, out _);
                if (sourcePins.Definition is { } sourceDef && sourceDef.GetOutputPortCategory(outputPin) == GraphPortCategory.Signal)
                    throw LineParser.Error(wireValue.Column, $"This pin takes a value, and '{Said(sourceNode)}' gives a Signal.");

                createdWires.Add((new GraphConnectionSnapshot(sourceNode.Id, node.Id, inputPin, outputPin), wireValue.Column));
            }

            idToName[node.Id] = line.Name!;
            exprByName[line.Name!] = (node, pins);
            createdNodes.Add(node);
        }

        var resultWire = (WireOperand)resultOperand;
        var (rootSource, rootPins, rootClosed) = Source(ref resultWire);
        if (downstreamOfOwner.Contains(rootSource.Id))
            throw LineParser.Error(resultWire.Column, rootSource.Id == ownerId ? "A line cannot use its own value." : "The wires would make a cycle.");

        var rootOutputPin = EffectReader.ResolveLineOutput(rootPins, rootClosed, resultWire, signal: false, any: false, allowPinIdNote: false, out _);
        if (rootPins.Definition is { } rootDef && rootDef.GetOutputPortCategory(rootOutputPin) == GraphPortCategory.Signal)
            throw LineParser.Error(resultWire.Column, $"This pin takes a value, and '{Said(rootSource)}' gives a Signal.");
        createdWires.Add((new GraphConnectionSnapshot(rootSource.Id, ownerId, portId, rootOutputPin), resultWire.Column));

        var combined = baseGraph with
        {
            Nodes = [.. baseNodes, .. createdNodes],
            Connections = [.. baseWires, .. createdWires.Select(item => item.Wire)]
        };

        IReadOnlyDictionary<Guid, GraphNodeDefinition> resolved;
        try { resolved = GraphPolymorphism.Resolve(combined, outer); }
        catch (Exception error) when (error is InvalidDataException or KeyNotFoundException or InvalidOperationException or ArgumentException)
        {
            throw LineParser.Error(1, error.Message);
        }

        var allById = combined.Nodes.ToDictionary(node => node.Id);
        foreach (var (wire, column) in createdWires)
        {
            if (EffectReader.WireTypeProblem(resolved, combined.Nodes, allById[wire.SourceNodeId], allById[wire.TargetNodeId], wire, Said(allById[wire.SourceNodeId])) is { } problem)
                throw LineParser.Error(column, problem);
        }

        return new ConvertedExpression(createdNodes, createdWires.Select(item => item.Wire).ToArray());
    }

    public static string? ToText(
        GraphSnapshot graph,
        Guid ownerId,
        string? portId,
        GraphNodeKind? graphOwner = null,
        IReadOnlyDictionary<Guid, string>? knownNames = null)
    {
        ArgumentNullException.ThrowIfNull(graph);
        return new EffectPrinter.Expressions(graph, graphOwner, knownNames).Text(ownerId, portId);
    }

    internal static HashSet<Guid> CollectOwnedExpressionIds(IEnumerable<GraphNodeSnapshot> nodes, Guid ownerId, string? portId)
    {
        var allNodes = nodes as IReadOnlyCollection<GraphNodeSnapshot> ?? nodes.ToArray();
        var ids = new HashSet<Guid>();
        var target = new ExpressionOwner(ownerId, portId);
        foreach (var node in allNodes)
        {
            if (node.ExpressionOwner == target) ids.Add(node.Id);
        }
        bool added;
        do
        {
            added = false;
            foreach (var node in allNodes)
            {
                if (node.ExpressionOwner is { } eo && ids.Contains(eo.NodeId) && ids.Add(node.Id))
                    added = true;
            }
        }
        while (added);
        return ids;
    }

    public static GraphSnapshot DropInvalidMarks(GraphSnapshot snapshot, bool dropChildren = true)
    {
        ArgumentNullException.ThrowIfNull(snapshot);
        var changed = false;
        var nodes = snapshot.Nodes;
        if (dropChildren && nodes.Any(node => node.ChildGraph is not null))
        {
            var updatedChildren = new GraphNodeSnapshot[nodes.Count];
            for (var index = 0; index < nodes.Count; index++)
            {
                var node = nodes[index];
                if (node.ChildGraph is not null)
                {
                    var normalizedChild = DropInvalidMarks(node.ChildGraph, dropChildren: true);
                    if (!ReferenceEquals(normalizedChild, node.ChildGraph))
                    {
                        node = node with { ChildGraph = normalizedChild };
                        changed = true;
                    }
                }
                updatedChildren[index] = node;
            }
            if (changed) nodes = updatedChildren;
        }

        if (!nodes.Any(node => node.ExpressionOwner is not null || node.ReadsParameter is not null || node.ConstantKind is not null))
            return changed ? snapshot with { Nodes = nodes } : snapshot;

        var byId = nodes.ToDictionary(node => node.Id);
        var effectiveDefinitions = new Dictionary<Guid, GraphNodeDefinition>(nodes.Count);
        foreach (var node in nodes)
        {
            if (GraphNodeDefinition.TryFind(node.Kind.Value, out var definition) && definition is not null)
                effectiveDefinitions[node.Id] = EffectiveDefinition(definition, node);
        }

        var incomingByTarget = snapshot.Connections.ToLookup(edge => edge.TargetNodeId);
        var validMarkedIds = new HashSet<Guid>();
        var candidateOwners = nodes
            .Select(node => node.ExpressionOwner)
            .OfType<ExpressionOwner>()
            .Distinct()
            .ToArray();

        bool IsEligibleMarkedNode(Guid nodeId, ExpressionOwner mark) =>
            nodeId != mark.NodeId &&
            byId.TryGetValue(nodeId, out var candidate) &&
            candidate.ExpressionOwner == mark &&
            candidate.Kind != GraphNodeKind.Comment &&
            (!effectiveDefinitions.TryGetValue(candidate.Id, out var candidateDefinition) ||
             !UnknownNodes.IsUnknown(candidateDefinition));

        foreach (var mark in candidateOwners)
        {
            if (mark.NodeId == Guid.Empty ||
                !byId.TryGetValue(mark.NodeId, out var owner) ||
                owner.Kind == GraphNodeKind.Comment ||
                !effectiveDefinitions.TryGetValue(owner.Id, out var ownerDefinition) ||
                UnknownNodes.IsUnknown(ownerDefinition) ||
                !GraphValidator.HasExpressionInput(ownerDefinition, mark.PortId))
                continue;

            var queue = new Queue<Guid>();
            foreach (var edge in incomingByTarget[owner.Id])
            {
                if (edge.TargetPortId == mark.PortId &&
                    IsEligibleMarkedNode(edge.SourceNodeId, mark) &&
                    validMarkedIds.Add(edge.SourceNodeId))
                {
                    queue.Enqueue(edge.SourceNodeId);
                }
            }

            while (queue.Count > 0)
            {
                var current = queue.Dequeue();
                foreach (var edge in incomingByTarget[current])
                {
                    if (IsEligibleMarkedNode(edge.SourceNodeId, mark) &&
                        validMarkedIds.Add(edge.SourceNodeId))
                    {
                        queue.Enqueue(edge.SourceNodeId);
                    }
                }
            }
        }

        // A card looks like a constant only while something of it is a formula.
        var formulas = nodes.Where(node => validMarkedIds.Contains(node.Id)).Select(node => node.ExpressionOwner!.NodeId).ToHashSet();
        var dropped = false;
        var resultNodes = new GraphNodeSnapshot[nodes.Count];
        for (var index = 0; index < nodes.Count; index++)
        {
            var node = nodes[index];
            var kept = ParameterReads.Follow(node, byId);
            if (node.ExpressionOwner is not null && !validMarkedIds.Contains(node.Id)) kept = kept with { ExpressionOwner = null };
            if (node.ConstantKind is not null && !formulas.Contains(node.Id)) kept = kept with { ConstantKind = null };
            resultNodes[index] = kept;
            dropped |= !ReferenceEquals(kept, node);
        }

        if (!dropped)
            return changed ? snapshot with { Nodes = nodes } : snapshot;
        return snapshot with { Nodes = resultNodes };
    }

    private static GraphNodeDefinition EffectiveDefinition(GraphNodeDefinition definition, GraphNodeSnapshot node) =>
        GroupBoundarySchema.Effective(SpawnableGroupSchema.Effective(
            DynamicPinSchema.Effective(SequenceSchema.Effective(GameIoSchema.Effective(
                RenderNodeSchema.Effective(definition, node.Parameters), node.Parameters), node.Parameters),
                node.Parameters),
            node.ChildGraph), node.ChildGraph);

    private static (GraphNodeSnapshot Node, NodePins Pins, bool Closed) ResolveSource(
        WireOperand value,
        IReadOnlyDictionary<string, (GraphNodeSnapshot Node, NodePins Pins)> exprByName,
        IReadOnlyDictionary<string, (GraphNodeSnapshot Node, NodePins Pins, bool Closed)> existingByName)
    {
        if (exprByName.TryGetValue(value.Name, out var internalSource))
            return (internalSource.Node, internalSource.Pins, false);
        if (existingByName.TryGetValue(value.Name, out var externalSource) && !externalSource.Closed)
            return externalSource;
        throw LineParser.Error(value.Column, $"There is no line '{value.Name}'." + Words.TypeHint(value.Name));
    }

    /// <summary>The node of a call that gives one value and takes none, such as the time; null for another word.</summary>
    internal static GraphNodeDefinition? Alone(string call) => EffectCalls.Find(call) is { InputPorts: { Count: 0 }, Parameters.Count: 0, PortCategory: GraphPortCategory.Parameter } definition &&
        !UnknownNodes.IsUnknown(definition) && !EffectReader.NeedsGraph(definition.Kind) && definition.OutputPorts is null or { Count: 1 } ? definition : null;

    [System.Text.RegularExpressions.GeneratedRegex(@"`[^`]*`|'[^']*'|(?<![\w.])(?<word>[A-Za-z_]\w*)\(\)")]
    private static partial System.Text.RegularExpressions.Regex EmptyCalls();

    /// <summary>The text of an expression as somebody writes it in a field: time in place of time(), as long as no node has that name.</summary>
    public static string Bare(string text, GraphSnapshot graph, GraphNodeKind? graphOwner, IReadOnlyDictionary<Guid, string>? knownNames)
    {
        if (!text.Contains("()", StringComparison.Ordinal)) return text;
        return Bare(text, new Lazy<HashSet<string>>(() => TakenNames(graph, graphOwner, knownNames)));
    }

    /// <summary>The names that a word without brackets would mean instead of a call.</summary>
    internal static HashSet<string> TakenNames(GraphSnapshot graph, GraphNodeKind? graphOwner, IReadOnlyDictionary<Guid, string>? knownNames) => [.. AllNames(graph, graphOwner, knownNames)];

    internal static string Bare(string text, Lazy<HashSet<string>> taken)
    {
        if (!text.Contains("()", StringComparison.Ordinal)) return text;
        return EmptyCalls().Replace(text, call =>
        {
            if (call.Groups["word"] is not { Success: true, Value: var word } || Alone(word) is null) return call.Value;
            return taken.Value.Contains(word) ? call.Value : word;
        });
    }

    private static string[] AllNames(GraphSnapshot graph, GraphNodeKind? graphOwner, IReadOnlyDictionary<Guid, string>? knownNames)
    {
        var nodes = graph.Nodes.Where(node => node.Kind != GraphNodeKind.Comment && node.ExpressionOwner is null).Select(node => (node, EffectReader.IsClosed(node.Kind))).ToArray();
        var shown = nodes.Select(item => item.node.Id).ToHashSet();
        return [.. LineNames.Of(nodes, [.. graph.Connections.Where(wire => shown.Contains(wire.SourceNodeId) && shown.Contains(wire.TargetNodeId))], knownNames ?? graph.Lines?.Names ?? new Dictionary<Guid, string>(), root: graphOwner is null, nameUnwired: true)];
    }

    /// <summary>The nodes whose values an expression can name, by the names it says: all but the ones that are calculated from this input.</summary>
    internal static IReadOnlyList<(string Name, GraphNodeSnapshot Node, GraphNodeDefinition Definition, NodePins Pins)> Readable(GraphSnapshot graph, Guid ownerId, GraphNodeKind? graphOwner, IReadOnlyDictionary<Guid, string>? knownNames, OuterNames? outer = null)
    {
        var nodes = graph.Nodes.Where(node => node.Kind != GraphNodeKind.Comment && node.ExpressionOwner is null).Select(node => (node, EffectReader.IsClosed(node.Kind))).ToArray();
        var hidden = graph.Nodes.Where(node => node.ExpressionOwner is not null).Select(node => node.Id).ToHashSet();
        var wires = graph.Connections.Where(wire => !hidden.Contains(wire.SourceNodeId) && !hidden.Contains(wire.TargetNodeId)).ToArray();
        var names = LineNames.Of(nodes, wires, knownNames ?? graph.Lines?.Names ?? new Dictionary<Guid, string>(), root: graphOwner is null, nameUnwired: true);
        var ids = nodes.Select((item, index) => (item.node.Id, names[index])).ToDictionary(item => item.Id, item => item.Item2);
        var later = ReachableDownstream(ownerId, graph.Connections);
        var resolved = GraphPolymorphism.Resolve(graph, outer);
        return [.. nodes.Select((item, index) => (item.node, item.Item2, Name: names[index])).Where(item => !item.Item2 && !later.Contains(item.node.Id))
            .Select(item => (item.Name, item.node, resolved[item.node.Id], NodePins.Of(resolved[item.node.Id], item.node.ChildGraph, ids.GetValueOrDefault)))];
    }

    internal static HashSet<Guid> ReachableDownstream(Guid startId, IReadOnlyList<GraphConnectionSnapshot> wires)
    {
        var lookup = wires.ToLookup(wire => wire.SourceNodeId, wire => wire.TargetNodeId);
        var visited = new HashSet<Guid> { startId };
        var queue = new Queue<Guid>();
        queue.Enqueue(startId);
        while (queue.Count > 0)
        {
            var current = queue.Dequeue();
            foreach (var next in lookup[current])
            {
                if (visited.Add(next)) queue.Enqueue(next);
            }
        }
        return visited;
    }
}
