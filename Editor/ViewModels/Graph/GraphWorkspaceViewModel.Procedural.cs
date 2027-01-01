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
        ShowCardGraph(node, CardGraph.OpensAsNodes(node.Parameters, node.ChildGraph), null);
    }

    /// <summary>A new shape card of the Attribute Graph (#192), named after its shape. One undo step.</summary>
    public GraphNodeViewModel CreateShape(string shape, double x, double y)
    {
        if (!IsAttributeLayer) throw new InvalidOperationException("A shape belongs in the Attribute Graph.");
        var made = ShapeCards.Create(shape, ShapeCards.FreeName(shape == "Disk" ? "Circle" : shape, PointSetNames()));
        var node = CreateNodeCore(made.Kind, x, y, false, made.Parameters, made.ChildGraph);
        SelectNode(node);
        return node;
    }

    public void ApplyProceduralRecipe(GraphNodeViewModel node, ProceduralRecipe recipe)
    {
        if (!Nodes.Contains(node) || !ProceduralResourceSchema.IsMetadata(node.Definition.Kind))
            throw new InvalidOperationException("The procedural producer is not in this graph.");
        // The groups would be gone for good.
        if (PictureGroups.Has(node.ChildGraph)) throw new InvalidOperationException(LocalizationService.Shared.Get("PictureNodes.Groups.NodesOnly"));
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

    /// <summary>
    /// "Make this a texture": a new Procedural Texture beside <paramref name="material"/> has its picture, and the material
    /// samples it. The wires to values of the picture go to the texture. One undo step.
    /// </summary>
    public GraphNodeViewModel MakePictureTexture(GraphNodeViewModel material)
    {
        if (!Nodes.Contains(material)) throw new InvalidOperationException("The procedural producer is not in this graph.");
        if (PictureTexture.Of(Producer(material), Guid.NewGuid()) is not { } split)
            throw new InvalidOperationException(LocalizationService.Shared.Get("PictureNodes.Cost.CannotMakeTexture"));
        ValidateSpawnPlacement([split.Texture.Kind]);
        var y = split.Texture.Y;
        while (Nodes.Any(node => Math.Abs(node.X - split.Texture.X) < 300 && Math.Abs(node.Y - y) < 160)) y += 160;
        var texture = new GraphNodeViewModel(this, GraphNodeDefinition.Find(split.Texture.Kind)!, split.Texture.Name, split.Texture.X, y,
            id: split.Texture.Id, parameters: split.Texture.Parameters, childGraph: split.Texture.ChildGraph);
        HashSet<string> Pins(GraphNodeSnapshot node) => GraphNodeViewModel.EffectiveDefinition(GraphNodeDefinition.Find(node.Kind)!, node.Parameters, node.ChildGraph)
            .InputPorts!.Select(port => port.Id).ToHashSet(StringComparer.Ordinal);
        var (stay, move) = (Pins(split.Material), Pins(split.Texture));
        var slot = "texture" + split.Slot;
        var leaving = Connections.Where(edge => edge.Target == material && edge.TargetPortId is { } port && (port == slot || !stay.Contains(port))).ToArray();
        var commands = new List<IUndoableCommand>();
        commands.AddRange(leaving.Select(edge => new RemoveGraphConnectionCommand(this, edge)));
        commands.Add(new AddGraphNodeCommand(this, texture, Nodes.Count));
        commands.Add(new SetProceduralGraphCommand(material, material.ChildGraph, split.Material.ChildGraph!, material.Parameters, split.Material.Parameters ?? []));
        commands.AddRange(leaving.Where(edge => move.Contains(edge.TargetPortId!)).Select(edge =>
            new AddGraphConnectionCommand(this, edge.Source, texture, targetPortId: edge.TargetPortId, sourcePortId: edge.SourcePortId)));
        commands.Add(new AddGraphConnectionCommand(this, texture, material, targetPortId: slot, sourcePortId: texture.Definition.OutputPorts![0].Id));
        ExecuteEdit(new CompositeUndoableCommand(LocalizationService.Shared.Get("PictureNodes.Cost.MakeTexture"), commands));
        return texture;
    }

    /// <summary>An image node in the graph of a Texture or Material as it is now.</summary>
    internal GraphNodeSnapshot PictureNode(GraphNodeViewModel node) => Producer(node);

    /// <summary>Sets all values of an image node, in one undo step.</summary>
    public void SetPictureOperation(GraphNodeViewModel node, ProceduralPixelOperation op)
    {
        if (!Nodes.Contains(node) || IsReadOnly || node.IsLocked) throw new InvalidOperationException("The image node is not in this graph, or it is locked.");
        ExecuteEdit(new SetNodeParametersCommand(node, node.Parameters, ProceduralPixelGraph.WithOperation(Producer(node), op), LocalizationService.Shared.Get("Procedural.Edit")));
    }

    /// <summary>Sets several values of a Color Ramp card, in one undo step.</summary>
    internal void SetColorRamp(GraphNodeViewModel node, IReadOnlyList<(string Id, System.Text.Json.JsonElement Value)> values)
    {
        if (!Nodes.Contains(node) || IsReadOnly || node.IsLocked) throw new InvalidOperationException("The node is not in this graph, or it is locked.");
        NodeParameterSnapshot[] parameters = [.. (node.Parameters ?? []).Where(parameter => values.All(value => value.Id != parameter.Id)),
            .. values.Select(value => new NodeParameterSnapshot(value.Id, node.BaseDefinition.Parameters.Single(parameter => parameter.Id == value.Id).Type, value.Value))];
        ExecuteEdit(new SetNodeParametersCommand(node, node.Parameters, parameters, LocalizationService.Shared.Get("Vectors.ColorRamp.Edit")));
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
