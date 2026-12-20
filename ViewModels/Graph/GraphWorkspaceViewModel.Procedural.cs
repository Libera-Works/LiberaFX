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
        ShowCardGraph(node, CardGraph.OpensAsNodes(node.Parameters), null);
    }

    public void ApplyProceduralRecipe(GraphNodeViewModel node, ProceduralRecipe recipe)
    {
        if (!Nodes.Contains(node) || !ProceduralResourceSchema.IsMetadata(node.Definition.Kind))
            throw new InvalidOperationException("The procedural producer is not in this graph.");
        ProceduralResourceSchema.Validate(recipe, ProceduralResourceSchema.Name(node.Definition.Kind)!);
        // The recipe is the graph inside the node (#114, #192); the stages keep their node ids.
        ApplyProcedural(node, ProceduralGraph.WithRecipe(Producer(node), recipe));
    }

    /// <summary>An edit of the graph inside a producer (<see cref="GeometryGraphEdits"/>). A graph that cannot compile is refused.</summary>
    public void ApplyProceduralGraph(GraphNodeViewModel node, GraphSnapshot graph)
    {
        if (!Nodes.Contains(node) || !ProceduralResourceSchema.IsMetadata(node.Definition.Kind))
            throw new InvalidOperationException("The procedural producer is not in this graph.");
        var edited = Producer(node) with { ChildGraph = graph };
        ProceduralResourceSchema.ReadEffective(edited);
        ApplyProcedural(node, edited);
    }

    private static GraphNodeSnapshot Producer(GraphNodeViewModel node) => new(node.Id, node.BaseDefinition.Kind, node.Name, node.X, node.Y,
        node.PortType, node.BaseDefinition.PortCategory, ChildGraph: node.ChildGraph, Parameters: node.Parameters);

    private void ApplyProcedural(GraphNodeViewModel node, GraphNodeSnapshot edited) =>
        ExecuteProceduralEdit(node, GraphNodeViewModel.EffectiveDefinition(node.BaseDefinition, edited.Parameters, edited.ChildGraph),
            new SetProceduralGraphCommand(node, node.ChildGraph, edited.ChildGraph!, node.Parameters, edited.Parameters ?? []));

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

    private sealed class SetProceduralGraphCommand(GraphNodeViewModel node, GraphSnapshot? before, GraphSnapshot after,
        IReadOnlyList<NodeParameterSnapshot>? oldValues, IReadOnlyList<NodeParameterSnapshot> newValues) : IUndoableCommand
    {
        public string Description => LocalizationService.Shared.Get("Procedural.Edit");
        public void Execute() { node.SetChildGraphValue(after); node.SetParametersValue(newValues); }
        public void Undo() { node.SetChildGraphValue(before); node.SetParametersValue(oldValues); }
    }
}
