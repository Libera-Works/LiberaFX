using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;

namespace LiberaFx.ViewModels.Graph;

/// <summary>#621: the value of one formula while a field shows it, at the time of the timeline and around it. The graph is compiled beside the editor, so typing does not wait for it.</summary>
internal sealed class FormulaValue : IDisposable
{
    private readonly GraphWorkspaceViewModel _graph;
    private readonly GraphNodeViewModel _node;
    private readonly NodeParameterDefinition _definition;
    private readonly Action _changed;
    private FormulaSampler? _sampler;
    private Task _work = Task.CompletedTask;
    private int _asked;
    private bool _disposed;

    /// <summary>The formula was looked at once; before that, nothing is known and nothing is said.</summary>
    public bool IsReady { get; private set; }
    public double[]? Now { get; private set; }

    public FormulaValue(GraphWorkspaceViewModel graph, GraphNodeViewModel node, NodeParameterDefinition definition, Action changed)
    {
        (_graph, _node, _definition, _changed) = (graph, node, definition, changed);
        FormulaClock.TimeChanged += OnTime;
        Follow();
    }

    /// <summary>The values from one second before now to three after it, as many as asked for; null when there are none.</summary>
    public FormulaSamples? Around(int count) => _disposed || _sampler is null ? null : _sampler.Over(Math.Max(0, FormulaClock.Seconds - 1), Math.Max(0, FormulaClock.Seconds - 1) + 4, count);

    /// <summary>The formula, or something that it reads, is another one now.</summary>
    public void Follow()
    {
        if (_disposed) return;
        var asked = ++_asked;
        if (!_graph.IsOpen(_node) || _graph.FormulaSource(_node, _definition) is not { } source)
        {
            if (!IsReady || Now is not null) Take(asked, null);
            return;
        }
        var level = _graph.CreateCurrentSnapshot();
        _work = _work.ContinueWith(_ =>
        {
            if (_disposed || asked != _asked) return;
            var sampler = FormulaSampler.Create(level, source.Node, source.Output);
            Dispatcher.UIThread.Post(() => Take(asked, sampler));
        }, CancellationToken.None, TaskContinuationOptions.None, TaskScheduler.Default);
    }

    /// <summary>The value at once, for who cannot wait.</summary>
    public static double[]? Read(GraphWorkspaceViewModel graph, GraphNodeViewModel node, NodeParameterDefinition definition)
    {
        if (graph.FormulaSource(node, definition) is not { } source) return null;
        using var sampler = FormulaSampler.Create(graph.CreateCurrentSnapshot(), source.Node, source.Output);
        return sampler?.At(FormulaClock.Seconds);
    }

    private void Take(int asked, FormulaSampler? sampler)
    {
        if (_disposed || asked != _asked)
        {
            sampler?.Dispose();
            return;
        }
        _sampler?.Dispose();
        _sampler = sampler;
        IsReady = true;
        Now = sampler?.At(FormulaClock.Seconds);
        _changed();
    }

    private void OnTime()
    {
        if (_disposed || _sampler is null) return;
        Now = _sampler.At(FormulaClock.Seconds);
        _changed();
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        FormulaClock.TimeChanged -= OnTime;
        _sampler?.Dispose();
    }
}
