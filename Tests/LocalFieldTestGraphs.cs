using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #183: fluids and Flow Map Fields are stored in their scope's Local Field graph. Tests build documents with these helpers.
internal static class LocalFieldTestGraphs
{
    /// <summary>A Local Field graph container holding <paramref name="providers"/> (and the wires between them).</summary>
    public static GraphNodeSnapshot Container(IReadOnlyList<GraphNodeSnapshot> providers, IReadOnlyList<GraphConnectionSnapshot>? connections = null)
    {
        var definition = GraphNodeDefinition.Find(GraphLayers.LocalFieldKind)!;
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            ChildGraph: new GraphSnapshot(providers.ToArray(), (connections ?? []).ToArray()));
    }

    public static GraphNodeSnapshot Container(params GraphNodeSnapshot[] providers) => Container((IReadOnlyList<GraphNodeSnapshot>)providers);

    /// <summary>A node anywhere in the document (Local Field graphs included).</summary>
    public static GraphNodeSnapshot Find(GraphSnapshot graph, Guid id) =>
        FindOrNull(graph, id) ?? throw new InvalidOperationException($"Node {id} is not in the document.");

    public static GraphNodeSnapshot Find(GraphWorkspaceViewModel graph, Guid id) => Find(graph.Document.CreateSnapshot(), id);

    private static GraphNodeSnapshot? FindOrNull(GraphSnapshot graph, Guid id)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.Id == id) return node;
            if (node.ChildGraph is { } child && FindOrNull(child, id) is { } found) return found;
        }
        return null;
    }

    /// <summary>Adds a fluid to the Local Field graph of the scope <paramref name="scope"/> shows, then puts the document back
    /// where it was. Returns the Local Field graph's workspace (edit the fluid there) and the fluid.</summary>
    public static (GraphWorkspaceViewModel Local, GraphNodeViewModel Fluid) AddFluid(GraphWorkspaceViewModel scope, bool volume = false,
        double x = 80, double y = 80)
    {
        var document = scope.Document;
        var back = document.CurrentGraphPath;
        var created = volume ? GpuParticleEditorService.CreateFluid3D(scope, x, y) : GpuParticleEditorService.CreateFluid(scope, x, y);
        var path = document.CurrentGraphPath;
        document.EnterScopeGraph(back);
        var local = document.WorkspaceAtPath(path);
        return (local, local.GetNode(created.Id));
    }

    /// <summary>The scope's Local Field graph (root when <paramref name="scope"/> is the document).</summary>
    public static GraphSnapshot? LocalGraph(GraphSnapshot scope) => GraphLayers.LocalField(scope)?.ChildGraph;
}
