using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Sprite;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Services.Samples;

/// <summary>Adds an asset to the graph as a drawn item: a Direct Draw fed by an Engine Model or a sprite material.</summary>
public static class RenderNodeAuthoring
{
    /// <summary>Adds an Engine Model (the asset with its material slots) and a Direct Draw drawing it. Returns the Engine Model.</summary>
    public static GraphNodeViewModel CreateModel(
        GraphWorkspaceViewModel graph,
        EngineAsset asset,
        double? x = null,
        double? y = null)
    {
        ValidateAssetClass(asset, "model");
        var (px, py) = Place(graph, x, y);
        var parts = DirectDrawAuthoring.Model(asset.Name, asset.Path, RenderNodeSchema.Encode(asset), px, py);
        return Add(graph, parts, parts.Source.Id);
    }

    /// <summary>Adds a sprite: the built-in sprite material with the texture and a Direct Draw playing the atlas. Returns the Direct Draw.</summary>
    public static GraphNodeViewModel CreateSprite(
        GraphWorkspaceViewModel graph,
        EngineAsset asset,
        int columns = 1,
        int rows = 1,
        double fps = 12,
        double? x = null,
        double? y = null)
    {
        ValidateAssetClass(asset, "texture");
        if (columns is < 1 or > 4096 || rows is < 1 or > 4096 ||
            !double.IsFinite(fps) || fps is < 0 or > 10000)
            throw new ArgumentOutOfRangeException(nameof(columns), "Sprite atlas settings are invalid.");
        EngineAssetPath.Validate(asset.Path);
        var (px, py) = Place(graph, x, y);
        var parts = DirectDrawAuthoring.Sprite(asset.Name, asset.Path, SpriteMaterial.DefaultAlpha,
            DirectDrawAuthoring.Grid(asset.Width, asset.Height, columns, rows, fps), px, py);
        return Add(graph, parts, parts.Draw.Id);
    }

    public static void AssignAsset(GraphWorkspaceViewModel graph, GraphNodeViewModel node, EngineAsset asset)
    {
        ArgumentNullException.ThrowIfNull(graph);
        graph.AssignRenderAsset(node, asset);
    }

    public static void ValidateAssetClass(EngineAsset asset, string expected)
    {
        ArgumentNullException.ThrowIfNull(asset);
        if (asset.AssetClass != expected)
            throw new ArgumentException($"This target requires a {expected} asset.", nameof(asset));
    }

    private static (double X, double Y) Place(GraphWorkspaceViewModel graph, double? x, double? y)
    {
        ArgumentNullException.ThrowIfNull(graph);
        var defaultX = graph.Nodes.Count == 0
            ? 80
            : graph.Nodes.Select(existing => GraphFlowLayout.Bounds(existing).Right + 120).Max();
        return (x ?? defaultX, y ?? 80);
    }

    private static GraphNodeViewModel Add(GraphWorkspaceViewModel graph, DirectDrawAuthoring.Parts parts, Guid selected)
    {
        var added = AddToGraph(graph, parts.Nodes, parts.Connections);
        var node = added[selected];
        graph.SelectNode(node);
        return node;
    }

    /// <summary>
    /// Adds prebuilt nodes (with their child graphs) and the wires between them to the open graph level as one
    /// undoable edit. Returns the added nodes by the ids they were built with (the graph gives them new ids).
    /// </summary>
    public static IReadOnlyDictionary<Guid, GraphNodeViewModel> AddToGraph(GraphWorkspaceViewModel graph,
        IReadOnlyList<GraphNodeSnapshot> nodes, IReadOnlyList<GraphConnectionSnapshot> connections)
    {
        ArgumentNullException.ThrowIfNull(graph);
        var first = graph.Nodes.Count;
        graph.ApplyPlan(new LiberaGraphEditPlan(
            nodes.Select(node => new LiberaGraphNodeSpec(node.Id.ToString("N"), node.Kind, node.Name, node.X, node.Y,
                node.Parameters, ChildGraph: node.ChildGraph)).ToArray(),
            connections.Select(edge => new LiberaGraphConnectionSpec(edge.SourceNodeId.ToString("N"), edge.TargetNodeId.ToString("N"),
                edge.TargetPortId, edge.SourcePortId)).ToArray()));
        return nodes.Select((node, index) => (node.Id, graph.Nodes[first + index])).ToDictionary(item => item.Id, item => item.Item2);
    }
}
