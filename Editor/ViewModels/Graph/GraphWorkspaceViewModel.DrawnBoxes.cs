using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

/// <summary>A renderer of the GPU Particle at Particle (ids from the document's root).</summary>
public sealed record RendererBoxPlace(GraphWorkspaceViewModel Document, IReadOnlyList<Guid> Particle, Guid Renderer);

// #413: the preview measures where GPU renderers draw; a card whose box they leave says so, and a button makes the box fit.
// Nothing changes a box by itself.
public sealed partial class GraphWorkspaceViewModel
{
    private IReadOnlyList<PreviewDrawnBox> _drawnBoxes = [];

    /// <summary>What the connected engines have drawn of this document since its preview began.</summary>
    public IReadOnlyList<PreviewDrawnBox> DrawnBoxes => _document._drawnBoxes;

    /// <summary>Raised on the document.</summary>
    public event EventHandler? DrawnBoxesChanged;

    internal void SetDrawnBoxes(IReadOnlyList<PreviewDrawnBox> boxes)
    {
        if (_document._drawnBoxes.SequenceEqual(boxes)) return;
        _document._drawnBoxes = boxes;
        _document.RefreshTypeDiagnostics();
        if (!ReferenceEquals(_document.ActiveEditingWorkspace, _document)) _document.ActiveEditingWorkspace.RefreshTypeDiagnostics();
        _document.DrawnBoxesChanged?.Invoke(_document, EventArgs.Empty);
    }

    /// <summary>What the preview drew with one renderer of the GPU Particle at <paramref name="particle"/> (ids from the document's
    /// root); null: nothing yet.</summary>
    public MeasuredRenderer? Measured(IReadOnlyList<Guid> particle, Guid renderer) =>
        DrawnBoxes.Count > 0 && GraphAt(_document._rootSnapshot, particle.Take(particle.Count - 1).ToArray())?.Nodes.FirstOrDefault(node => node.Id == particle[^1]) is { } node
            ? RendererBoxCheck.OfParticle(node, DrawnBoxes).FirstOrDefault(item => item.Renderer.Id == renderer) : null;

    /// <summary>Sets the renderer's centre and half size so that everything the preview drew is inside, in one undoable edit.</summary>
    public void FitBoundsToPreview(IReadOnlyList<Guid> particle, Guid renderer)
    {
        var text = LocalizationService.Shared;
        var measured = Measured(particle, renderer) ?? throw new InvalidOperationException(text.Get("Bounds.NothingMeasured"));
        var graph = _document.WorkspaceAtPath(particle);
        var node = graph.Nodes.FirstOrDefault(item => item.Id == renderer) ?? throw new InvalidOperationException(text.Get("Bounds.NothingMeasured"));
        if (graph.IsReadOnly || node.IsLocked || node.IsParameterLocked(RendererBounds.CenterParameterId) || node.IsParameterLocked(RendererBounds.ExtentParameterId))
            throw new InvalidOperationException(text.Get("Bounds.FitLocked"));
        graph.ExecuteEdit(new SetNodeParametersCommand(node, node.Parameters, RendererBoxCheck.Fitted(measured), text.Get("Bounds.FitHistory")));
    }

    private IEnumerable<GraphProblemViewModel> DrawnBoxProblems(GraphSnapshot level, IReadOnlyDictionary<Guid, GraphNodeViewModel> nodes)
    {
        if (DrawnBoxes.Count == 0) yield break;
        // The graph of a GPU Particle is open: its Ribbon Renderers are nodes here.
        if (_graphPath.Count > 0 && GraphAt(_rootSnapshot, _graphPath.Take(_graphPath.Count - 1).ToArray())?.Nodes.FirstOrDefault(node => node.Id == _graphPath[^1]) is { } open)
            foreach (var item in RendererBoxCheck.OfParticle(open with { ChildGraph = level }, DrawnBoxes))
                if (item.Outside is not null && nodes.GetValueOrDefault(item.Renderer.Id) is { } shown)
                    yield return new(shown, RendererBoxCheck.Describe(item));
        foreach (var item in RendererBoxCheck.Measured(level, DrawnBoxes))
        {
            if (item.Outside is null || nodes.GetValueOrDefault(item.Path.Count > 0 ? item.Path[0] : item.Particle.Id) is not { } owner) continue;
            var names = item.Path.Count > 0 ? $"{item.Particle.Name} / {item.Renderer.Name}" : item.Renderer.Name;
            yield return new(owner, $"{names}: {RendererBoxCheck.Describe(item)}",
                item.Path.Count > 0 ? () => _document.NavigateToNode([.. _graphPath, .. item.Path], item.Particle.Id) : null);
        }
    }
}
