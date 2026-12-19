using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    public event EventHandler<Guid>? ProceduralEditorRequested;
    public void OpenProceduralEditor(GraphNodeViewModel node)
    {
        if (!Nodes.Contains(node) || !ProceduralResourceSchema.IsMetadata(node.Definition.Kind)) return;
        if (CardGraph.IsOwner(node.BaseDefinition.Kind)) ShowCardGraph(node, CardGraph.OpensAsNodes(node.Parameters), null);
        else _document.ProceduralEditorRequested?.Invoke(this, node.Id);
    }

    public void ApplyProceduralRecipe(GraphNodeViewModel node, ProceduralRecipe recipe)
    {
        if (!Nodes.Contains(node) || !ProceduralResourceSchema.IsMetadata(node.Definition.Kind))
            throw new InvalidOperationException("The procedural producer is not in this graph.");
        ProceduralResourceSchema.Validate(recipe, ProceduralResourceSchema.Name(node.Definition.Kind)!);
        if (ProceduralPixelGraph.IsOwner(node.Definition.Kind))
        {
            ApplyPixelRecipe(node, recipe);
            return;
        }
        var values = node.Parameters?.ToList() ?? [];
        var old = ProceduralResourceSchema.Read(node.BaseDefinition, node.Parameters, null);
        void UpdateBlocks(Guid id, float[] data, float[]? previous)
        {
            for (var block = 0; block < data.Length / 4; ++block)
            {
                var next = data.Skip(block * 4).Take(4).ToArray();
                if (previous is not null && next.SequenceEqual(previous.Skip(block * 4).Take(4))) continue;
                var key = ProceduralResourceSchema.Port(id, block);
                values.RemoveAll(p => p.Id == key);
                values.Add(new(key, "vector4", JsonSerializer.SerializeToElement(next)));
            }
        }
        foreach (var stage in recipe.Modifiers) UpdateBlocks(stage.Id, stage.Values, old.Modifiers.FirstOrDefault(m => m.Id == stage.Id)?.Values);
        values.RemoveAll(p => p.Id == "proceduralState");
        values.Add(new("proceduralState", "proceduralState", JsonSerializer.SerializeToElement(ProceduralResourceSchema.Encode(recipe))));
        var definition = ProceduralResourceSchema.Effective(node.BaseDefinition, values, null);
        var valid = definition.Parameters.Select(p => p.Id).ToHashSet(StringComparer.Ordinal);
        values.RemoveAll(p => !valid.Contains(p.Id) && !p.Id.StartsWith("editor.", StringComparison.Ordinal));
        ExecuteProceduralEdit(node, definition, new SetNodeParametersCommand(node, node.Parameters, values,
            LocalizationService.Shared.Get("Procedural.Edit")));
    }

    // #114: a Texture's or Material's recipe is its graph of image nodes; the stages keep their node ids and positions.
    private void ApplyPixelRecipe(GraphNodeViewModel node, ProceduralRecipe recipe)
    {
        var edited = ProceduralPixelGraph.WithRecipe(new GraphNodeSnapshot(node.Id, node.BaseDefinition.Kind, node.Name, node.X, node.Y,
            node.PortType, node.BaseDefinition.PortCategory, ChildGraph: node.ChildGraph, Parameters: node.Parameters), recipe);
        ExecuteProceduralEdit(node, GraphNodeViewModel.EffectiveDefinition(node.BaseDefinition, edited.Parameters, edited.ChildGraph),
            new SetPixelGraphCommand(node, node.ChildGraph, edited.ChildGraph!, node.Parameters, edited.Parameters!));
    }

    // The edit, and the wires whose pins it takes away, in one undo step.
    private void ExecuteProceduralEdit(GraphNodeViewModel node, GraphNodeDefinition definition, IUndoableCommand edit)
    {
        var commands = new List<IUndoableCommand>();
        commands.AddRange(Connections.Where(c => c.Target == node &&
                !definition.InputPorts!.Any(p => p.Id == c.TargetPortId))
            .Select(c => (IUndoableCommand)new RemoveGraphConnectionCommand(this, c)));
        commands.Add(edit);
        ExecuteEdit(new CompositeUndoableCommand(LocalizationService.Shared.Get("Procedural.Edit"), commands));
    }

    private sealed class SetPixelGraphCommand(GraphNodeViewModel node, GraphSnapshot? before, GraphSnapshot after,
        IReadOnlyList<NodeParameterSnapshot>? oldValues, IReadOnlyList<NodeParameterSnapshot> newValues) : IUndoableCommand
    {
        public string Description => LocalizationService.Shared.Get("Procedural.Edit");
        public void Execute() { node.SetChildGraphValue(after); node.SetParametersValue(newValues); }
        public void Undo() { node.SetChildGraphValue(before); node.SetParametersValue(oldValues); }
    }
}
