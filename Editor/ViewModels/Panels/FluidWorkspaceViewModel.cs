using System.Text.Json;
using CommunityToolkit.Mvvm.ComponentModel;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Panels;

/// <summary>A Fluid 2D or Fluid 3D node that is open in its own screen.</summary>
public sealed class FluidWorkspaceViewModel : ObservableObject, IDisposable
{
    public GraphWorkspaceViewModel Graph { get; }
    public Guid ContainerId { get; }
    public GpuEditorState State { get; private set; }
    public string Status { get; private set; } = "";
    public IReadOnlyList<GpuDiagnostic> Diagnostics => _diagnostics ??= GpuParticleEditorService.Diagnostics(State);
    public event EventHandler? Refreshed;
    public event EventHandler? StatusChanged;
    private IReadOnlyList<GpuDiagnostic>? _diagnostics;
    private JsonElement? _stateValue;

    public FluidWorkspaceViewModel(GraphWorkspaceViewModel graph, Guid container)
    {
        Graph = graph;
        ContainerId = container;
        var node = graph.GetNode(container);
        if (!GpuParticleEditorService.IsFluid(node.Definition.Kind)) throw new ArgumentException($"'{node.Name}' is not a fluid.");
        State = GpuParticleEditorService.ReadState(node);
        _stateValue = StateValue(node);
        graph.History.StateChanged += OnHistoryChanged;
    }

    /// <summary>Where this fluid sits in the document.</summary>
    public string Breadcrumb
    {
        get
        {
            var parts = Graph.Breadcrumbs.Select(crumb => crumb.Name).ToList();
            if (Graph.Nodes.FirstOrDefault(node => node.Id == ContainerId)?.Name is { Length: > 0 } name && (parts.Count == 0 || parts[^1] != name)) parts.Add(name);
            return string.Join(" › ", parts);
        }
    }

    private void OnHistoryChanged(object? sender, EventArgs e)
    {
        if (Graph.Nodes.FirstOrDefault(node => node.Id == ContainerId) is { } node)
        {
            var value = StateValue(node);
            if (value is null && _stateValue is null || value is { } now && _stateValue is { } before && JsonElement.DeepEquals(now, before)) return;
            State = GpuParticleEditorService.ReadState(node);
            _stateValue = value;
            _diagnostics = null;
        }
        Refreshed?.Invoke(this, EventArgs.Empty);
    }

    private static JsonElement? StateValue(GraphNodeViewModel node) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == GpuParticleEditorService.ParameterId)?.Value;

    public void Edit(GpuEdit first, params GpuEdit[] remaining) => GpuParticleEditorService.Apply(Graph, ContainerId, [first, .. remaining]);

    public bool ValidateSources()
    {
        Status = Diagnostics.Count == 0 ? LocalizationService.Shared.Get("Fluid.Validated") : string.Join("\n", Diagnostics.Select(error => error.Message));
        StatusChanged?.Invoke(this, EventArgs.Empty);
        return Diagnostics.Count == 0;
    }

    public void Dispose() => Graph.History.StateChanged -= OnHistoryChanged;
}
