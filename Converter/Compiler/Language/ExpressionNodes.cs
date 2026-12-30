using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>The nodes and wires built for an input field expression (#621).</summary>
internal sealed record ConvertedExpression(
    IReadOnlyList<GraphNodeSnapshot> Nodes,
    IReadOnlyList<GraphConnectionSnapshot> Wires);

/// <summary>Turns an <see cref="EffectExpression"/> into ordinary graph nodes and wires for one input of a node, and back into text.</summary>
internal static class ExpressionNodes
{
    public static ConvertedExpression ToNodes(
        GraphSnapshot graph,
        Guid ownerId,
        string? portId,
        string text,
        GraphNodeKind? graphOwner = null,
        IReadOnlyDictionary<Guid, string>? knownNames = null)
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
        try { resolvedBase = GraphPolymorphism.Resolve(baseGraph); }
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
            knownNames ?? graph.Lines?.Names ?? new Dictionary<Guid, string>(), root: graphOwner is null);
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

                var (sourceNode, sourcePins, sourceClosed) = ResolveSource(wireValue, exprByName, existingByName);
                if (downstreamOfOwner.Contains(sourceNode.Id))
                    throw LineParser.Error(wireValue.Column, sourceNode.Id == ownerId ? "A line cannot use its own value." : "The wires would make a cycle.");

                var outputPin = EffectReader.ResolveLineOutput(sourcePins, sourceClosed, wireValue, signal: false, any: false, allowPinIdNote: false, out _);
                if (sourcePins.Definition is { } sourceDef && sourceDef.GetOutputPortCategory(outputPin) == GraphPortCategory.Signal)
                    throw LineParser.Error(wireValue.Column, $"This pin takes a value, and '{wireValue.Name}' gives a Signal.");

                createdWires.Add((new GraphConnectionSnapshot(sourceNode.Id, node.Id, inputPin, outputPin), wireValue.Column));
            }

            idToName[node.Id] = line.Name!;
            exprByName[line.Name!] = (node, pins);
            createdNodes.Add(node);
        }

        var resultWire = (WireOperand)resultOperand;
        var (rootSource, rootPins, rootClosed) = ResolveSource(resultWire, exprByName, existingByName);
        if (downstreamOfOwner.Contains(rootSource.Id))
            throw LineParser.Error(resultWire.Column, rootSource.Id == ownerId ? "A line cannot use its own value." : "The wires would make a cycle.");

        var rootOutputPin = EffectReader.ResolveLineOutput(rootPins, rootClosed, resultWire, signal: false, any: false, allowPinIdNote: false, out _);
        if (rootPins.Definition is { } rootDef && rootDef.GetOutputPortCategory(rootOutputPin) == GraphPortCategory.Signal)
            throw LineParser.Error(resultWire.Column, $"This pin takes a value, and '{resultWire.Name}' gives a Signal.");
        createdWires.Add((new GraphConnectionSnapshot(rootSource.Id, ownerId, portId, rootOutputPin), resultWire.Column));

        var combined = baseGraph with
        {
            Nodes = [.. baseNodes, .. createdNodes],
            Connections = [.. baseWires, .. createdWires.Select(item => item.Wire)]
        };

        IReadOnlyDictionary<Guid, GraphNodeDefinition> resolved;
        try { resolved = GraphPolymorphism.Resolve(combined); }
        catch (Exception error) when (error is InvalidDataException or KeyNotFoundException or InvalidOperationException or ArgumentException)
        {
            throw LineParser.Error(1, error.Message);
        }

        var allById = combined.Nodes.ToDictionary(node => node.Id);
        foreach (var (wire, column) in createdWires)
        {
            if (EffectReader.WireTypeProblem(resolved, allById[wire.SourceNodeId], allById[wire.TargetNodeId], wire) is { } problem)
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
        if (EffectPrinter.ExpressionLines(graph, ownerId, portId, graphOwner, knownNames) is not var (lines, result))
            return null;
        return EffectExpression.Write(result, wire => lines.GetValueOrDefault(wire.Name));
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

    private static (GraphNodeSnapshot Node, NodePins Pins, bool Closed) ResolveSource(
        WireOperand value,
        IReadOnlyDictionary<string, (GraphNodeSnapshot Node, NodePins Pins)> exprByName,
        IReadOnlyDictionary<string, (GraphNodeSnapshot Node, NodePins Pins, bool Closed)> existingByName)
    {
        if (exprByName.TryGetValue(value.Name, out var internalSource))
            return (internalSource.Node, internalSource.Pins, false);
        if (existingByName.TryGetValue(value.Name, out var externalSource) && !externalSource.Closed)
            return externalSource;
        throw LineParser.Error(value.Column, $"There is no line '{value.Name}'.");
    }

    private static HashSet<Guid> ReachableDownstream(Guid startId, IReadOnlyList<GraphConnectionSnapshot> wires)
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
