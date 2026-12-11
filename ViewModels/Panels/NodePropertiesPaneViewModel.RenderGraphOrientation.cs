using CommunityToolkit.Mvvm.Input;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Panels;

/// <summary>A preset button of the Inspector's Orientation card.</summary>
public sealed record RenderGraphPresetOption(string Id, string Label);

// #128: the Inspector's Orientation card for a renderer with a Render Graph: preset buttons and a read-only summary of
// what drives the orientation (the connected nodes and the attributes they read).
public sealed partial class NodePropertiesPaneViewModel
{
    private IRelayCommand<string>? _applyRenderGraphPresetCommand;

    public bool ShowRenderGraphOrientation =>
        _node is not null && RenderGraphPresets.ShapeOf(_node.Definition.Kind) is not null;

    public bool CanApplyRenderGraphPreset =>
        ShowRenderGraphOrientation && _graph.Nodes.Contains(_node!) && !_graph.IsReadOnly && !_node!.IsLocked;

    public IReadOnlyList<RenderGraphPresetOption> RenderGraphPresetOptions => _node is { } node
        ? RenderGraphPresets.For(node.Definition.Kind)
            .Select(preset => new RenderGraphPresetOption(preset.Id, LocalizationService.Shared.GetOrDefault(preset.DisplayNameKey, preset.Name)))
            .ToArray()
        : [];

    public IRelayCommand<string> ApplyRenderGraphPresetCommand => _applyRenderGraphPresetCommand ??= new RelayCommand<string>(id =>
    {
        if (id is null || _node is not { } node || !CanApplyRenderGraphPreset) return;
        try { _graph.ApplyRenderGraphPreset(node, id); }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException)
        {
            _graph.ReportStatus(ex.Message);
        }
        RaiseRenderGraphOrientationChanged();
    });

    /// <summary>One line per orientation pin, then what it reads and, for a ribbon, the fallback facing.</summary>
    public string RenderGraphOrientationSummaryText
    {
        get
        {
            if (_node is not { } node || !ShowRenderGraphOrientation) return string.Empty;
            RenderGraphOrientationSummary? summary;
            try { summary = RenderGraphOrientationSummary.Describe(new LiberaFx.Models.Graph.GraphNodeSnapshot(node.Id,
                node.BaseDefinition.Kind, node.Name, node.X, node.Y, node.BaseDefinition.PortType, node.BaseDefinition.PortCategory,
                node.Curve, node.ChildGraph, node.Parameters)); }
            catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException) { return ex.Message; }
            if (summary is null) return string.Empty;
            var text = LocalizationService.Shared;
            var lines = summary.Slots.Select(slot => slot.Sources.Count == 0
                ? text.Get("RenderGraph.Summary.Unwired", slot.Name)
                : text.Get("RenderGraph.Summary.Wired", slot.Name, string.Join(" ← ", slot.Sources))).ToList();
            if (summary.Reads.Count != 0) lines.Add(text.Get("RenderGraph.Summary.Reads", string.Join(", ", summary.Reads)));
            if (summary.RibbonFallback is { } fallback)
                lines.Add(text.Get("RenderGraph.Summary.RibbonFallback." + fallback));
            return string.Join(Environment.NewLine, lines);
        }
    }

    private void RaiseRenderGraphOrientationChanged()
    {
        OnPropertyChanged(nameof(ShowRenderGraphOrientation));
        OnPropertyChanged(nameof(CanApplyRenderGraphPreset));
        OnPropertyChanged(nameof(RenderGraphPresetOptions));
        OnPropertyChanged(nameof(RenderGraphOrientationSummaryText));
    }
}
