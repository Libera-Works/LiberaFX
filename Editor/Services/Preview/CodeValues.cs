using System.Globalization;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Services.Preview;

/// <summary>#612: the value of each line of a Code node at the time of the timeline, calculated by Core with the values of the inputs that stand in the text (<see cref="FormulaSampler"/>). What only a running effect has gives no value, and what differs from pixel to pixel is a "–" (<see cref="PictureValue"/>).</summary>
internal sealed class CodeValues : IDisposable
{
    private const int Most = 100; // lines that are looked at; each one is a small program
    private readonly Action _changed;
    private Dictionary<string, (ILineValue? Sampler, bool IsBool)> _samplers = new(StringComparer.Ordinal);
    private Task _work = Task.CompletedTask;
    private int _asked;
    private bool _disposed;
    private static int _underWay;

    /// <summary>How many calculations of any text are not shown yet. A test waits for them, and not for a time that a busy machine does not keep.</summary>
    internal static int UnderWay => Volatile.Read(ref _underWay);

    public CodeValues(Action changed)
    {
        _changed = changed;
        FormulaClock.TimeChanged += changed;
    }

    /// <summary>Whether the values are those of the last text.</summary>
    public bool IsReady { get; private set; }

    /// <param name="places">Where each node stands in the text. With them the lines between curly brackets have the value of their first turn.</param>
    public void Follow(GraphSnapshot level, IReadOnlyDictionary<Guid, CodePlace>? places = null)
    {
        if (_disposed) return;
        var asked = ++_asked;
        IsReady = false;
        Interlocked.Increment(ref _underWay);
        _work = _work.ContinueWith(_ =>
        {
            Dictionary<string, (ILineValue?, bool)>? values = null;
            try { values = Calculate(); }
            finally
            {
                Dispatcher.UIThread.Post(() =>
                {
                    Interlocked.Decrement(ref _underWay);
                    if (values is not null) Take(asked, values);
                });
            }
        }, CancellationToken.None, TaskContinuationOptions.None, TaskScheduler.Default);

        Dictionary<string, (ILineValue?, bool)>? Calculate()
        {
            if (_disposed || asked != _asked) return null;
            var found = new Dictionary<string, (ILineValue?, bool)>(StringComparer.Ordinal);
            var picture = PictureTypes.IsPicture(level.Nodes);
            var graph = picture ? level : WithConstants(level);
            // The last calculation of a line is its value.
            var inTurn = places is null ? [] : level.Nodes.Where(node => CodeTurns.Of(node.Name) is (0, _) && places.ContainsKey(node.Id))
                .GroupBy(node => places[node.Id].Line).ToDictionary(group => group.MaxBy(node => CodeTurns.Of(node.Name)!.Value.Number)!.Id, group => group.Key);
            foreach (var node in level.Nodes.Where(node => (!node.Name.Contains('#') || inTurn.ContainsKey(node.Id)) && !EffectReader.IsClosed(node.Kind)).Take(Most))
            {
                var name = inTurn.TryGetValue(node.Id, out var line) ? InTurn(line) : node.Name;
                if (asked != _asked) break;
                var (source, port) = (node.Id, (string?)null);
                if (GroupBoundarySchema.IsOutput(node.Kind))
                {
                    if (graph.Connections.FirstOrDefault(wire => wire.TargetNodeId == node.Id) is not { } wire) continue;
                    (source, port) = (wire.SourceNodeId, wire.SourcePortId);
                }
                else if (graph.Connections.FirstOrDefault(wire => wire.SourceNodeId == node.Id) is { } read) port = read.SourcePortId;
                else port = GraphNodeDefinition.Find(graph.Nodes.First(item => item.Id == node.Id).Kind)?.OutputPorts is { Count: > 0 } ports ? ports[0].Id : null;
                // In a picture a line without a number is one that each pixel has its own of.
                if (picture) found[name] = (PictureValue.Create(graph, source, port), false);
                else if (FormulaSampler.Create(graph, source, port) is { } sampler) found[name] = (sampler, TypeOf(level, node.Id, GroupBoundarySchema.IsOutput(node.Kind) ? null : port) == "Bool" || TypeOf(graph, source, port) == "Bool");
            }
            return found;
        }
    }

    private static string? TypeOf(GraphSnapshot graph, Guid node, string? port)
    {
        try { return GraphPolymorphism.Resolve(graph).GetValueOrDefault(node)?.GetOutputPortType(port); }
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or ArgumentException) { return null; }
    }

    // An input is its value here.
    private static GraphSnapshot WithConstants(GraphSnapshot level)
    {
        var inputs = new Dictionary<Guid, string?>();
        var nodes = level.Nodes.Select(node =>
        {
            // Of a node that was registered later, such as Color, the kind is its type id and not its name.
            if (!GroupBoundarySchema.IsInput(node.Kind) || (GraphNodeDefinition.Find(new(node.PortType)) ?? (GraphNodeDefinition.TryFind("LiberaFx." + node.PortType, out var registered) ? registered : null)) is not { } constant || constant.Parameters.FirstOrDefault(item => item.Id == ParameterReads.Value) is not { } value) return node;
            inputs[node.Id] = constant.OutputPorts is { Count: > 0 } ports ? ports[0].Id : null;
            var said = node.Parameters?.FirstOrDefault(item => item.Id == "value")?.Value ?? GraphNodeDefinition.Find(node.Kind)?.Parameters.FirstOrDefault(item => item.Id == "value")?.DefaultValue;
            return node with { Kind = constant.Kind, PortType = constant.PortType, PortCategory = constant.PortCategory, Parameters = [new(value.Id, value.Type, said is { } number ? number : value.DefaultValue)] };
        }).ToArray();
        return Comparisons(level with { Code = null, Nodes = nodes, Connections = [.. level.Connections.Select(wire => inputs.TryGetValue(wire.SourceNodeId, out var port) ? wire with { SourcePortId = port } : wire)] });
    }

    // A Compare can send a Signal, so the graph that calculates a formula does not take it. Its condition is the same as that of Steps, which are 1 from the edge on.
    private static GraphSnapshot Comparisons(GraphSnapshot graph)
    {
        if (!graph.Nodes.Any(node => GraphLogicalSchema.IsCompare(node.Kind))) return graph;
        var (nodes, wires) = (graph.Nodes.Where(node => !GraphLogicalSchema.IsCompare(node.Kind)).ToList(), graph.Connections.ToList());
        foreach (var node in graph.Nodes.Where(node => GraphLogicalSchema.IsCompare(node.Kind)))
        {
            var into = wires.Where(wire => wire.TargetNodeId == node.Id).ToArray();
            // B without a wire is the number on the card.
            var number = into.Any(wire => wire.TargetPortId == GraphLogicalSchema.InputB) ? null : node.Parameters?.FirstOrDefault(item => item.Id == GraphLogicalSchema.InputB)?.Value;
            wires.RemoveAll(wire => wire.TargetNodeId == node.Id);
            Guid Add(GraphNodeDefinition definition, Guid id, params NodeParameterSnapshot[] values)
            {
                nodes.Add(new(id, definition.Kind, node.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters: values));
                return id;
            }
            void Wire(Guid source, Guid target, string pin) =>
                wires.Add(new(source, target, pin, GraphNodeDefinition.Find(nodes.First(item => item.Id == source).Kind)!.OutputPorts is { Count: > 0 } ports ? ports[0].Id : null));
            Guid Number(string kind, params (string Pin, Guid Source)[] pins)
            {
                var id = Add(GraphNodeDefinition.Find(new(kind))!, Guid.NewGuid());
                foreach (var (pin, source) in pins) Wire(source, id, pin);
                return id;
            }
            // 1 when the first is as large as the second, or larger.
            Guid Reaches(string first, string second)
            {
                var id = Number("Step");
                foreach (var wire in into) if (wire.TargetPortId is { } pin) wires.Add(wire with { TargetNodeId = id, TargetPortId = pin == first ? "a" : "b" });
                if (number is { } said) nodes[^1] = nodes[^1] with { Parameters = [new(first == GraphLogicalSchema.InputB ? "a" : "b", "float", said)] };
                return id;
            }
            Guid Not(Guid value)
            {
                var one = Add(GraphNodeDefinition.Find(GraphNodeKind.Float)!, Guid.NewGuid(), new NodeParameterSnapshot("value", "float", System.Text.Json.JsonSerializer.SerializeToElement(1d)));
                var id = Number("Subtract", ("b", value));
                Wire(one, id, "a");
                return id;
            }
            const string a = GraphLogicalSchema.InputA, b = GraphLogicalSchema.InputB;
            var value = Converter.Language.CodeSigns.SignOf(node) switch
            {
                "<" => Not(Reaches(a, b)), "<=" => Reaches(b, a), ">=" => Reaches(a, b), ">" => Not(Reaches(b, a)), "==" => Number("Min", ("a", Reaches(a, b)), ("b", Reaches(b, a))),
                _ => Not(Number("Min", ("a", Reaches(a, b)), ("b", Reaches(b, a))))
            };
            Add(GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == "LogicRuntimeBool"), node.Id);
            Wire(value, node.Id, "a");
            for (var index = 0; index < wires.Count; index++) if (wires[index].SourceNodeId == node.Id) wires[index] = wires[index] with { SourcePortId = null };
        }
        return graph with { Nodes = nodes, Connections = wires };
    }

    private void Take(int asked, Dictionary<string, (ILineValue? Sampler, bool IsBool)> found)
    {
        var old = found;
        if (!_disposed && asked == _asked) (old, _samplers, IsReady) = (_samplers, found, true);
        foreach (var (sampler, _) in old.Values) sampler?.Dispose();
        if (ReferenceEquals(_samplers, found)) _changed();
    }

    private static string InTurn(int line) => $"#{line}"; // no line has such a name

    /// <summary>The value of a line between curly brackets in its first turn.</summary>
    public string? FirstTurn(int line) => Now(InTurn(line)) is { } value ? "0: " + value : null;

    /// <summary>The value of a line now, as it is shown; null when there is none.</summary>
    public string? Now(string line)
    {
        if (!_samplers.TryGetValue(line, out var found)) return null;
        if (found.Sampler is not { } sampler) return "–";
        if (sampler.At(FormulaClock.Seconds) is not { } now) return null;
        return found.IsBool ? now[0] != 0 ? "true" : "false" : string.Join("  ", now.Select(number => NumberText.Brief(number, CultureInfo.CurrentCulture)));
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        FormulaClock.TimeChanged -= _changed;
        foreach (var (sampler, _) in _samplers.Values) sampler?.Dispose();
        _samplers = [];
    }
}
