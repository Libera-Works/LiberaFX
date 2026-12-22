using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #127 step 6 (docs/design/camera-views.md): every package scope names the Render View it draws into (default Game);
// the effect root and each Spawnable Group store it, the render configuration carries it as "renderView".
public static partial class DrawOrderTests
{
    /// <summary>
    /// #128 per-view drawing fixtures (written by --draw-order-fixtures next to draw-order.lfxp):
    /// render-view-game.lfxp is draw-order.lfxp (red and green quads) drawing into Game; render-view-minimap.lfxp is
    /// draw-order-front.lfxp (blue and yellow quads) drawing into "Minimap". Engine tests place both at one owner and
    /// look at them through an untagged camera (red / green only) and a camera tagged Minimap (blue / yellow only).
    /// #125 place-size.lfxp is the pair of Game with an Input Property PlaceSize (Vector2), which an effect of a View Place
    /// gets, and an Output Property Seen that repeats it.
    /// </summary>
    private static void WriteRenderViewFixtures(string directory)
    {
        void Write(string file, GraphSnapshot graph, string view)
        {
            var package = SpawnableGroupPackage.Compile(graph);
            using var render = JsonDocument.Parse(package.RootRenderConfiguration);
            Require(render.RootElement.GetProperty(RenderViews.Property).GetString() == view, $"{file} draws into {view}.");
            File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(package));
        }
        Write("render-view-game.lfxp", Pair(0), RenderViews.Game);
        Write("render-view-minimap.lfxp", Pair(1) with { RenderView = "Minimap" }, "Minimap");
        var pair = Pair(0);
        GraphNodeSnapshot Vector2Port(string kind, string name) => MakeFadeNode(kind, FadeValue("name", "string", name),
            FadeValue("valueType", GraphNodeDefinition.All.Single(item => item.TypeName == kind).Parameters.Single(item => item.Id == "valueType").Type, 1));
        var size = Vector2Port("InputProperty", "PlaceSize");
        var seen = Vector2Port("OutputProperty", "Seen");
        Write("place-size.lfxp", pair with { Nodes = [.. pair.Nodes, size, seen],
            Connections = [.. pair.Connections, new(size.Id, seen.Id, "value", "value")] }, RenderViews.Game);
    }

    // #125: the editor offers the names that the project's effects use; Game is first, and a broken file is left out.
    private static void ProjectRenderViewNames()
    {
        Require(ProjectRenderViews.Names(new GraphSnapshot([], []), []).SequenceEqual([RenderViews.Game]), "A new effect has only Game.");
        var folder = Directory.CreateTempSubdirectory("liberafx-render-views-").FullName;
        try
        {
            string Save(string file, GraphSnapshot graph)
            {
                var path = Path.Combine(folder, file);
                using var stream = new MemoryStream();
                new ProjectFileService().SaveAsync(stream, Workspace(graph)).GetAwaiter().GetResult();
                File.WriteAllBytes(path, stream.ToArray());
                return path;
            }
            var open = Document(out var debris, out _);
            open = open with
            {
                RenderView = "Result",
                Nodes = [.. open.Nodes.Select(node => node.Id != debris.Id ? node
                    : node with { ChildGraph = node.ChildGraph! with { RenderView = "Hud" } })]
            };
            var camera = GraphNodeDefinition.Find(new GraphNodeKind("CurrentCamera"))!;
            var other = Save("other.lfxproj", Document(out _, out _) with { RenderView = "button" });
            var reader = Save("reader.lfxproj", new GraphSnapshot([new(Guid.NewGuid(), camera.Kind, "Camera", 0, 0, camera.PortType,
                camera.PortCategory, null, null, [new("view", "string", JsonSerializer.SerializeToElement("Minimap"))])], []));
            var broken = Path.Combine(folder, "broken.lfxproj");
            File.WriteAllText(broken, "{ not a project");
            string[] files = [other, reader, broken, Path.Combine(folder, "gone.lfxproj")];
            var names = ProjectRenderViews.Names(open, files);
            Require(names.SequenceEqual(["Game", "button", "Hud", "Minimap", "Result"]), "The project's view names: " + string.Join(", ", names));
            Save("other.lfxproj", Document(out _, out _) with { RenderView = "Battle_Field" });
            names = ProjectRenderViews.Names(open, files);
            Require(names.SequenceEqual(["Game", "Battle_Field", "Hud", "Minimap", "Result"]), "A changed file is read again: " + string.Join(", ", names));
        }
        finally { Directory.Delete(folder, true); }
    }

    private static void RenderViewScopes()
    {
        string View(byte[] render) => JsonDocument.Parse(render).RootElement.GetProperty(RenderViews.Property).GetString()!;
        var document = Document(out var debris, out _);
        var package = SpawnableGroupPackage.Compile(document);
        Require(View(package.RootRenderConfiguration) == RenderViews.Game &&
                package.Templates.All(template => View(template.RenderConfiguration) == RenderViews.Game),
            "Every scope draws into Game by default.");

        Require(RenderViews.Normalize("Game") is null && RenderViews.Normalize(" Close_Up ") == "Close_Up", "Game is stored as null.");
        foreach (var bad in new[] { "two words", "dash-name", new string('a', RenderViews.MaximumLength + 1) })
        {
            var rejected = false;
            try { RenderViews.Normalize(bad); }
            catch (InvalidDataException) { rejected = true; }
            Require(rejected, $"Render View '{bad}' is rejected.");
        }

        var graph = Workspace(document);
        graph.SetRootRenderView("Minimap");
        graph.SetScopeRenderView(debris.Id, "Close_Up");
        Require(graph.RenderViewScopes().Select(scope => scope.RenderView).SequenceEqual(["Minimap", "Close_Up"]),
            "The root and a Spawnable Group keep their own Render View.");
        var edited = graph.CreateSnapshot();
        Require(!GraphSnapshot.ContentEquals(document, edited), "A Render View edit changes the document.");
        package = SpawnableGroupPackage.Compile(edited);
        Require(View(package.RootRenderConfiguration) == "Minimap" &&
                View(package.Templates.Single(template => template.ContainerId == debris.Id).RenderConfiguration) == "Close_Up",
            "The package carries each scope's Render View.");

        using var saved = new MemoryStream();
        new ProjectFileService().SaveAsync(saved, graph).GetAwaiter().GetResult();
        saved.Position = 0;
        var loaded = ProjectDocumentReader.LoadAsync(saved).GetAwaiter().GetResult().Graph;
        Require(loaded.RenderView == "Minimap" &&
                loaded.Nodes.Single(node => node.Id == debris.Id).ChildGraph!.RenderView == "Close_Up",
            "Render Views are saved with the document.");
        Require(graph.History.Undo() && graph.RenderViewScopes()[1].RenderView == RenderViews.Game &&
                graph.History.Undo() && graph.RenderView == RenderViews.Game, "Render View edits undo one by one.");

        var provider = new ActiveGraphProvider(graph);
        T Wait<T>(Task<T> task) { Dispatcher.UIThread.RunJobs(); return task.GetAwaiter().GetResult(); }
        using (var read = JsonDocument.Parse(Wait(Services.Mcp.RenderViewMcpTools.Set(provider, "Overview", debris.Id.ToString()))))
            Require(read.RootElement[1].GetProperty("renderView").GetString() == "Overview" &&
                    read.RootElement[0].GetProperty("renderView").GetString() == RenderViews.Game,
                "libera_render_view_set edits one scope: " + read.RootElement.GetRawText());
        var failed = false;
        try { Wait(Services.Mcp.RenderViewMcpTools.Set(provider, "not valid")); }
        catch (ModelContextProtocol.McpException) { failed = true; }
        Require(failed && graph.RenderView == RenderViews.Game, "An invalid Render View is an MCP error and changes nothing.");
    }
}
