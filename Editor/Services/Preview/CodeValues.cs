using System.Globalization;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Services.Preview;

/// <summary>#612: the value of each line of a Code node at the time of the timeline, calculated by Core with the values of the inputs that stand in the text (<see cref="FormulaSampler"/>). What only a running effect has gives no value.</summary>
internal sealed class CodeValues : IDisposable
{
    private const int Most = 100; // lines that are looked at; each one is a small program
    private readonly Action _changed;
    private Dictionary<string, (FormulaSampler Sampler, bool IsBool)> _samplers = new(StringComparer.Ordinal);
    private Task _work = Task.CompletedTask;
    private int _asked;
    private bool _disposed;

    public CodeValues(Action changed)
    {
        _changed = changed;
        FormulaClock.TimeChanged += changed;
    }

    /// <summary>Whether the values are those of the last text.</summary>
    public bool IsReady { get; private set; }

    public void Follow(GraphSnapshot level)
    {
        if (_disposed) return;
        var asked = ++_asked;
        IsReady = false;
        _work = _work.ContinueWith(_ =>
        {
            if (_disposed || asked != _asked) return;
            var found = new Dictionary<string, (FormulaSampler, bool)>(StringComparer.Ordinal);
            var graph = WithConstants(level);
            foreach (var node in level.Nodes.Where(node => !node.Name.Contains('#') && !EffectReader.IsClosed(node.Kind)).Take(Most))
            {
                if (asked != _asked) break;
                var (source, port) = (node.Id, (string?)null);
                if (GroupBoundarySchema.IsOutput(node.Kind))
                {
                    if (graph.Connections.FirstOrDefault(wire => wire.TargetNodeId == node.Id) is not { } wire) continue;
                    (source, port) = (wire.SourceNodeId, wire.SourcePortId);
                }
                else if (graph.Connections.FirstOrDefault(wire => wire.SourceNodeId == node.Id) is { } read) port = read.SourcePortId;
                else port = GraphNodeDefinition.Find(graph.Nodes.First(item => item.Id == node.Id).Kind)?.OutputPorts is { Count: > 0 } ports ? ports[0].Id : null;
                if (FormulaSampler.Create(graph, source, port) is { } sampler) found[node.Name] = (sampler, TypeOf(graph, source, port) == "Bool");
            }
            Dispatcher.UIThread.Post(() => Take(asked, found));
        }, CancellationToken.None, TaskContinuationOptions.None, TaskScheduler.Default);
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
            if (!GroupBoundarySchema.IsInput(node.Kind) || GraphNodeDefinition.Find(new(node.PortType)) is not { } constant || constant.Parameters.FirstOrDefault(item => item.Id == ParameterReads.Value) is not { } value) return node;
            inputs[node.Id] = constant.OutputPorts is { Count: > 0 } ports ? ports[0].Id : null;
            var said = node.Parameters?.FirstOrDefault(item => item.Id == "value")?.Value ?? GraphNodeDefinition.Find(node.Kind)?.Parameters.FirstOrDefault(item => item.Id == "value")?.DefaultValue;
            return node with { Kind = constant.Kind, PortType = constant.PortType, PortCategory = constant.PortCategory, Parameters = [new(value.Id, value.Type, said is { } number ? number : value.DefaultValue)] };
        }).ToArray();
        return level with { Code = null, Nodes = nodes, Connections = [.. level.Connections.Select(wire => inputs.TryGetValue(wire.SourceNodeId, out var port) ? wire with { SourcePortId = port } : wire)] };
    }

    private void Take(int asked, Dictionary<string, (FormulaSampler Sampler, bool IsBool)> found)
    {
        var old = found;
        if (!_disposed && asked == _asked) (old, _samplers, IsReady) = (_samplers, found, true);
        foreach (var (sampler, _) in old.Values) sampler.Dispose();
        if (ReferenceEquals(_samplers, found)) _changed();
    }

    /// <summary>The value of a line now, as it is shown; null when there is none.</summary>
    public string? Now(string line)
    {
        if (!_samplers.TryGetValue(line, out var found) || found.Sampler.At(FormulaClock.Seconds) is not { } now) return null;
        return found.IsBool ? now[0] != 0 ? "true" : "false" : string.Join("  ", now.Select(number => NumberText.Brief(number, CultureInfo.CurrentCulture)));
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        FormulaClock.TimeChanged -= _changed;
        foreach (var (sampler, _) in _samplers.Values) sampler.Dispose();
        _samplers = [];
    }
}
