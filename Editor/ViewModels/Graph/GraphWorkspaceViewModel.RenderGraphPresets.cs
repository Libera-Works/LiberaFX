using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #128: orientation presets of a renderer's Render Graph (docs/site/render-graph.md "Orientation presets").
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>
    /// Rewires the orientation pins of a renderer's Render Graph to a preset (one undoable edit). Throws when the
    /// renderer is not in this graph, is locked, or has no orientation pins.
    /// </summary>
    public void ApplyRenderGraphPreset(GraphNodeViewModel renderer, string presetId, double[]? target = null)
    {
        if (!Nodes.Contains(renderer) || IsReadOnly || renderer.IsLocked)
            throw new InvalidOperationException("Select an unlocked renderer in the open graph.");
        var after = RenderGraphPresets.Apply(renderer.Definition.Kind, renderer.ChildGraph, presetId, target);
        ExecuteEdit(new SetRenderGraphCommand(renderer, renderer.ChildGraph, after));
    }

    private sealed class SetRenderGraphCommand(GraphNodeViewModel node, GraphSnapshot? before, GraphSnapshot after) : IUndoableCommand
    {
        public string Description => HostTexts.Get("History.RenderGraphPreset", "Apply Render Graph preset");
        public void Execute() => node.SetChildGraphValue(after);
        public void Undo() => node.SetChildGraphValue(before);
    }
}
