using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Dependencies;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Dependencies;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Sprite;
using LiberaFx.ViewModels.Main;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #227/#215 (docs/design/shared-libraries.md §6): library assets shared by many effects.
[McpServerToolType]
public sealed class LibraryMcpTools
{
    [McpServerTool(Name = "libera_library_assets", OpenWorld = false)]
    [Description("Library assets that many effects use by reference. kind: sprite (Sprite Animation) or points (Point Sets of an Attribute graph). action: list (default), save (nodeId, name), link (nodeId, id; for points also output and load hard|soft), unlink (nodeId: a local copy), lock / unlock (id). In the help: which node each action takes, which Point Sets can be saved, hard and soft loading.")]
    [McpToolHelp("Library assets that many effects use by reference (#227 Sprite Animation; one form with Graph Group libraries: <id>.lfxsprite files in the Group library directory). A Sprite renderer (CPU Particle, GPU Particle or Direct Draw) holds either a local animation or a link {id, revision} plus an embedded copy: builds use the latest revision of the asset (the copy is the fallback when the library is not available), so changing the asset changes every effect that links it; packages store each timeline once. kind: sprite. action: list (default; every asset with its revision, lock and referencers from the dependency graph), save (nodeId: save the selected node's sprite animation as a new asset named name and link it), link (nodeId + id: use an existing asset), unlink (nodeId: make the animation local, keeping the copy), lock / unlock (id). nodeId is a CPU Particle, GPU Particle, Direct Draw or Sprite renderer in the active graph. kind: points (#215 Point Set library, <id>.lfxpoints): an Attribute-graph fragment whose Point Set Outputs are the asset's Point Sets, named <Asset>/<Output>; an External Points card with From = Library reads one, Hard (in the effect's package, stored once) or Soft (#244: the package has a slot per library output; export writes <Asset>.<Output>.<engine>.lfxpts beside the package, or one <Effect>.<engine>.lfxbundle holding the effect and its .lfxpts files, which the engine imports into the project's library folder and binds; the effect starts once its slots' libraries are loaded; any library with the slot's output name and point kind that stores every built-in column the effect reads can be bound in the engine instead; a swap changes only the points and their built-in columns). Only sets every effect builds the same way (Procedural Model, Procedural Spline, Point File, Engine Mesh, Text with points = curves, with Point Set Weight / Sort Points cards; no Text as points and no Point File with values of its own, whose points carry their own attributes; no Point Attributes: user columns come from the effect's own Point Attributes). action: list (assets, their Point Sets and referencers), save (nodeId: a Point Set Output of the active Attribute graph; its upstream nodes become the asset and the output reads it back), link (nodeId: an External Points card + id + output + load hard|soft), unlink (nodeId: make local: the library's nodes replace the card), lock / unlock (id).")]
    public static async Task<string> Assets(MainViewModel documents,
        [Description("sprite (Sprite Animation) or points (Point Set library).")] string kind = "sprite",
        [Description("list (default), save, link, unlink, lock or unlock.")] string action = "list",
        [Description("save / link / unlink: the node holding the Sprite renderer; points: the Point Set Output (save) or External Points card.")] string? nodeId = null,
        [Description("link / lock / unlock: the asset id (D format).")] string? id = null,
        [Description("save: the new asset's name (default: the node's name).")] string? name = null,
        [Description("points link: the asset's Point Set (default: its first).")] string? output = null,
        [Description("points link: hard (default, in the package) or soft (the engine binds a .lfxpts library to the slot).")] string load = "hard")
    {
        if (kind is not ("sprite" or "points")) throw new McpException("kind must be sprite or points.");
        if (kind == "points") return await Points(documents, action, nodeId, id, name, output, load);
        if (action is not ("list" or "save" or "link" or "unlink" or "lock" or "unlock"))
            throw new McpException("action must be list, save, link, unlink, lock or unlock.");
        if (action == "list") await await ChatMcpExecution.InvokeAsync(() => documents.RefreshDependenciesAsync());
        var graph = ProjectDependencyService.Shared.Graph;
        return await ChatMcpExecution.InvokeAsync(() =>
        {
            var directory = documents.TeamProfiles.Active.GroupDirectory;
            if (string.IsNullOrWhiteSpace(directory))
                throw new McpException("Set the Group library directory (Settings / Project / Projects and Folders) first; library assets are kept there.");
            var store = SpriteAnimationLibrary.Store(Path.GetFullPath(directory));
            try
            {
                switch (action)
                {
                    case "save":
                    {
                        var (workspace, node) = Node(documents, nodeId);
                        var asset = ParticleSpriteAuthoring.SaveAsLibrary(workspace, node, store, string.IsNullOrWhiteSpace(name) ? node.Name : name);
                        return JsonSerializer.Serialize(new { saved = Row(asset, graph) });
                    }
                    case "link":
                    {
                        var (workspace, node) = Node(documents, nodeId);
                        var asset = store.Load(Id(id));
                        ParticleSpriteAuthoring.UseLibrary(workspace, node, asset);
                        return JsonSerializer.Serialize(new { linked = Row(asset, graph) });
                    }
                    case "unlink":
                    {
                        var (workspace, node) = Node(documents, nodeId);
                        ParticleSpriteAuthoring.MakeLocal(workspace, node);
                        return JsonSerializer.Serialize(new { local = true });
                    }
                    case "lock" or "unlock":
                        return JsonSerializer.Serialize(new { asset = Row(store.SetLocked(Id(id), action == "lock"), graph) });
                    default:
                        var assets = store.LoadAll(out var warnings);
                        return JsonSerializer.Serialize(new { assets = assets.Select(asset => Row(asset, graph)), warnings, incomplete = graph.Incomplete });
                }
            }
            catch (Exception ex) when (ex is InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException)
            {
                throw new McpException(ex.Message);
            }
        });
    }

    private static async Task<string> Points(MainViewModel documents, string action, string? nodeId, string? id, string? name, string? output, string load)
    {
        if (action is not ("list" or "save" or "link" or "unlink" or "lock" or "unlock"))
            throw new McpException("action must be list, save, link, unlink, lock or unlock.");
        if (load is not ("hard" or "soft")) throw new McpException("load must be hard or soft.");
        if (action == "list") await await ChatMcpExecution.InvokeAsync(() => documents.RefreshDependenciesAsync());
        var graph = ProjectDependencyService.Shared.Graph;
        return await ChatMcpExecution.InvokeAsync(() =>
        {
            var directory = documents.TeamProfiles.Active.GroupDirectory;
            if (string.IsNullOrWhiteSpace(directory))
                throw new McpException("Set the Group library directory (Settings / Project / Projects and Folders) first; library assets are kept there.");
            var store = PointSetLibrary.Store(Path.GetFullPath(directory));
            try
            {
                var workspace = documents.ActiveGraphProvider.Graph;
                ViewModels.Graph.GraphNodeViewModel FindNode() =>
                    Guid.TryParse(nodeId, out var key) && workspace.Nodes.FirstOrDefault(node => node.Id == key) is { } found
                        ? found : throw new McpException($"No node '{nodeId}' in the active graph.");
                switch (action)
                {
                    case "save":
                    {
                        var node = FindNode();
                        var asset = workspace.SavePointSetLibrary(node, string.IsNullOrWhiteSpace(name) ? node.Name : name, store);
                        return JsonSerializer.Serialize(new { saved = PointsRow(asset, graph) });
                    }
                    case "link":
                    {
                        var asset = store.Load(Id(id));
                        workspace.UsePointSetLibrary(FindNode(), asset, output ?? asset.Outputs[0], load == "soft");
                        return JsonSerializer.Serialize(new { linked = PointsRow(asset, graph) });
                    }
                    case "unlink":
                        workspace.MakePointSetLibraryLocal(FindNode());
                        return JsonSerializer.Serialize(new { local = true });
                    case "lock" or "unlock":
                        return JsonSerializer.Serialize(new { asset = PointsRow(store.SetLocked(Id(id), action == "lock"), graph) });
                    default:
                        var assets = store.LoadAll(out var warnings);
                        return JsonSerializer.Serialize(new { assets = assets.Select(asset => PointsRow(asset, graph)), warnings, incomplete = graph.Incomplete });
                }
            }
            catch (Exception ex) when (ex is InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException)
            {
                throw new McpException(ex.Message);
            }
        });
    }

    private static object PointsRow(PointSetLibraryAsset asset, DependencyGraph graph) => new
    {
        id = asset.Id, name = asset.Name, revision = asset.Revision, locked = asset.Locked,
        pointSets = asset.Outputs.Select(output => $"{asset.Name}/{output}").ToArray(),
        referencers = Referencers(asset.Id, graph, DependencyKeys.PointsLibrary)
    };

    private static Guid Id(string? id) =>
        Guid.TryParse(id, out var key) && key != Guid.Empty ? key : throw new McpException($"'{id}' is not an asset id. Use action=list.");

    private static (ViewModels.Graph.GraphWorkspaceViewModel Graph, ViewModels.Graph.GraphNodeViewModel Node) Node(MainViewModel documents, string? nodeId)
    {
        var graph = documents.ActiveGraphProvider.Graph;
        if (!Guid.TryParse(nodeId, out var key) || graph.Nodes.FirstOrDefault(node => node.Id == key) is not { } node)
            throw new McpException($"No node '{nodeId}' in the active graph.");
        if (!ParticleSpriteAuthoring.Supports(node)) throw new McpException("The node holds no Sprite renderer.");
        return (graph, node);
    }

    // The nodes that link the asset (from the dependency graph).
    public static object[] Referencers(Guid id, DependencyGraph graph, string tag = DependencyKeys.SpriteLibrary) =>
        graph.DependedBy(DependencyKeys.Library(tag, id))
            .Where(edge => edge.Kind == DependencyEdgeKind.Reference)
            .Select(edge => (object)new { effect = edge.From, name = graph.Find(edge.From)?.Name, nodeId = edge.NodeId, node = edge.NodeName })
            .ToArray();

    private static object Row(SpriteAnimationAsset asset, DependencyGraph graph) => new
    {
        id = asset.Id, name = asset.Name, revision = asset.Revision, locked = asset.Locked,
        kind = asset.Composition is null ? "sequence" : "composition",
        frames = asset.Animation?.Frames.Count ?? asset.Composition!.Tracks.Sum(track => track.Frames.Count),
        referencers = Referencers(asset.Id, graph)
    };
}
