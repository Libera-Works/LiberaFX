using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #262 UI: the Spawnable Group card shows its Instance Matrix pin and the binding setting; the Instance Matrix node is
// offered inside a Spawnable Group and not at the root. --instance-matrix-ui
internal static class InstanceMatrixUiTests
{
    public static void Run()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var reader = GraphNodeDefinition.All.Single(item => item.TypeName == InstanceMatrixLowering.KindName);
        // The node menu offers what CanCreateNode allows (NodeCatalogViewModel.BuildEntries).
        bool Offered() => workspace.CanCreateNode(reader.Kind, out _);
        Require(!Offered(), "The root's node menu must not offer Instance Matrix.");
        var group = workspace.CreateNode(GraphNodeKind.SpawnableGroup);
        var pin = group.VisibleInputPortItems.SingleOrDefault(item => item.Port.Id == InstanceMatrixLowering.PortId);
        Require(pin is not null && pin.Label == "Instance Matrix" && pin.Port.PortType == "Matrix",
            "A new Spawnable Group card must show its Instance Matrix pin, unconnected.");
        Require(group.Definition.Parameters.Any(parameter => parameter.Id == InstanceMatrixLowering.BindingParameterId),
            "The Spawnable Group must carry the Instance Matrix binding setting.");
        Require(workspace.EnterGraph(group), "The Spawnable Group must open.");
        Require(Offered(), "Inside a Spawnable Group the node menu must offer Instance Matrix.");
        var node = workspace.CreateNode(reader.Kind);
        Require(node.Definition.OutputPorts!.Single().PortType == "Matrix3x4", "Instance Matrix outputs a 3x4 matrix.");
        KeepsWireThroughGroupEdits();
        OffersMatrixOutput();
        Console.WriteLine("Instance Matrix UI tests passed.");
    }

    // Editing inside the group rebuilds its pins; the Instance Matrix wire must survive (it is not a Spawn Input).
    private static void KeepsWireThroughGroupEdits()
    {
        GraphNodeSnapshot Make(string kind)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory);
        }
        var place = Make("Transform");
        var group = Make("SpawnableGroup") with { ChildGraph = new([], []) };
        var wire = new GraphConnectionSnapshot(place.Id, group.Id, InstanceMatrixLowering.PortId, "value");
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(new GraphSnapshot([place, group], [wire]));
        Require(workspace.EnterGraph(workspace.GetNode(group.Id)), "The Spawnable Group must open.");
        workspace.CreateNode(new GraphNodeKind(InstanceMatrixLowering.KindName));
        workspace.NavigateToGraph(0);
        Require(workspace.CreateSnapshot().Connections.Contains(wire), "Editing inside the group must keep its Instance Matrix wire.");
    }

    // #273: a Group Output (Matrix) inside a group gives the group a Matrix output pin, which the editor lets the
    // sibling's Instance Matrix pin take.
    private static void OffersMatrixOutput()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var launch = workspace.CreateNode(GraphNodeKind.SpawnableGroup);
        var burst = workspace.CreateNode(GraphNodeKind.SpawnableGroup, 400, 0);
        Require(workspace.EnterGraph(launch), "The launch group must open.");
        var kind = new GraphNodeKind(SpawnInputMatrixLowering.OutputKindName);
        Require(workspace.CanCreateNode(kind, out _), "Inside a Spawnable Group the node menu must offer Group Output (Matrix).");
        var output = workspace.CreateNode(kind);
        workspace.NavigateToGraph(0);
        launch = workspace.GetNode(launch.Id);
        var pin = launch.OutputPorts.SingleOrDefault(port => port.Id == SpawnableGroupSchema.OutputPortId(output.Id));
        Require(pin is not null && pin.PortType == "Matrix", "The group must show a Matrix output for its Group Output (Matrix).");
        Require(GraphMatrixTypes.Compatible(pin!.PortType, workspace.GetNode(burst.Id).InputPorts
                .Single(port => port.Id == InstanceMatrixLowering.PortId).PortType),
            "The Matrix output must fit the sibling's Instance Matrix pin.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
