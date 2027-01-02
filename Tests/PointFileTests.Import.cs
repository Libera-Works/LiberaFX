using System.Text;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.PointSets.Files;
using LiberaFx.Services.Procedural;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;
using LiberaFx.Views.PointSets;
using LiberaFx.Views.Procedural;

namespace LiberaFx.Tests;

// #115 stage 3: the import dialog, files that come in together, and reading in the background.
internal static partial class PointFileTests
{
    private static async Task Background()
    {
        var folder = Folder();
        try
        {
            var (graph, card, undo) = Open(folder);
            var path = Path.Combine(folder, "f.obj");
            File.WriteAllText(path, FigureObj([-1, 2, 3], 1, false));
            await graph.ReadPointFileAsync(card, new(path));

            // A setting from Node Properties: the card says that it reads, and two quick changes are both kept.
            var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
            graph.SelectNode(card);
            var told = 0;
            graph.PointFileReadingChanged += () => told++;
            var (one, two) = (graph.SetPointFileSettingAsync(card, PointFileCard.UnitParameter, Json(.5)), graph.SetPointFileSettingAsync(card, PointFileCard.UpParameter, Json("+z")));
            Require(graph.IsReadingPointFile(card) && pane.PointFileStatus.Contains("being read", StringComparison.Ordinal), "The card says that its file is read.");
            await Task.WhenAll(one, two);
            Require(!graph.IsReadingPointFile(card) && told == 4 && PointFileCard.ReadSettings(Shot(graph, card)) is { MetresPerUnit: .5, Up: 3, Front: -2 }, "Both changes are there, and the front turned along.");
            Require(undo.Undo() && PointFileCard.ReadSettings(Shot(graph, graph.Nodes.Single(node => node.Id == card.Id))) is { MetresPerUnit: .5, Up: 2 }, "Each is one step.");
            card = graph.Nodes.Single(node => node.Id == card.Id);
            await Refuse(() => graph.SetPointFileSettingAsync(card, PointFileCard.UnitParameter, Json(-1)), "above 0");
            Require(graph.IsPointFileSetting(card, PointFileCard.UpParameter) && !graph.IsPointFileSetting(card, PointFileCard.ReadOnSaveParameter), "Only settings of the points read the file.");
            graph.SelectNode(card);
            var editor = pane.Parameters.Single(parameter => parameter.Id == PointFileCard.MirrorParameter);
            Require(editor.GetType() == typeof(NodeParameterEditorViewModel), "Mirror has an editor.");

            // Read when it is saved: not by itself before the switch, then once for each save, and only when the file has come to rest.
            File.WriteAllText(path, FigureObj([-1, 2, 3], 3, false));
            float Height() => Points(Shot(graph, graph.Nodes.Single(node => node.Id == card.Id))).Values.Chunk(12).Max(row => row[1]);
            for (var look = 0; look < 3; look++) await graph.ReadSavedPointFilesAsync();
            Require(Near(Height(), 1), "Nothing is read without the switch.");
            graph.SetParameter(card, PointFileCard.ReadOnSaveParameter, Json(true));
            await graph.ReadSavedPointFilesAsync();
            Require(Near(Height(), 1), "The first look only sees the file.");
            await graph.ReadSavedPointFilesAsync();
            Require(Near(Height(), 3), "The second one reads it.");
            Require(undo.Undo(), "It is a step like others.");
            await graph.ReadSavedPointFilesAsync();
            Require(Near(Height(), 1), "What was undone is not read again until the next save.");
            File.WriteAllText(path, "v 1 2\n");
            for (var look = 0; look < 3; look++) await graph.ReadSavedPointFilesAsync();
            Require(Near(Height(), 1), "A file that cannot be read changes nothing.");
            File.Delete(path);
            for (var look = 0; look < 3; look++) await graph.ReadSavedPointFilesAsync();
            Require(Near(Height(), 1), "Nor does one that is gone.");
        }
        finally { Directory.Delete(folder, true); }
    }

    private static async Task Import()
    {
        var folder = Folder();
        try
        {
            var (graph, card, undo) = Open(folder);
            var outside = Folder();
            var obj = Path.Combine(outside, "Tree.obj");
            File.WriteAllText(obj, FigureObj([-1, 2, 3], 1, false));
            File.Copy(obj, Path.Combine(folder, "Tree.obj"));
            File.WriteAllBytes(Path.Combine(folder, "cloud.ply"), Cloud(2000, i => (0, 0, i * .001)));
            File.WriteAllBytes(Path.Combine(folder, "scene.glb"), Scene().Glb());
            File.WriteAllText(Path.Combine(folder, "broken.obj"), "v 1 2\n");
            string[] paths = [obj, Path.Combine(folder, "Tree.obj"), Path.Combine(folder, "cloud.ply"), Path.Combine(folder, "scene.glb"), Path.Combine(folder, "broken.obj"), Path.Combine(folder, "notes.txt")];

            // The questions: one answer for each format, and the picture's points follow it.
            var model = new PointFileImportViewModel(paths, folder);
            Require(model.Files.Count == 5 && model.SameFormat == 3 && !model.SaysAxes && model.Outside.SequenceEqual([obj]) && model.Settings == new PointFileSettings(2, 3), "The files, by their formats.");
            await model.RefreshAsync();
            Require(model.Result is { Points: 96, Triangles: 48 } && Near(model.Result.Size[1], 2) && model.Summary.Contains("96", StringComparison.Ordinal), "The first file is read: " + model.Summary);
            model.Settings = model.Settings.WithUp(3) with { MetresPerUnit = .01 };
            await model.RefreshAsync();
            Require(model.Settings is { Up: 3, Front: -2 } && Near(model.Result!.Size[1], .006), "An answer turns and scales it.");
            model.Settings = model.Settings.WithFront(3) with { MetresPerUnit = 1 };
            Require(model.Settings is { Up: 2, Front: 3 }, "And back.");
            model.Settings = model.Settings with { MetresPerUnit = 2 };
            model.Index = 1;
            Require(model.Settings.MetresPerUnit == 2, "The second OBJ has the answer of the first.");
            model.Index = 2;
            await model.RefreshAsync();
            Require(model.Settings is { Up: 3, Front: -2, MetresPerUnit: 1 } && model.Result is { Points: 2000 }, "The cloud has its own.");
            model.Index = 3;
            await model.RefreshAsync();
            Require(model.SaysAxes && model.Summary.Contains("_HEAT", StringComparison.Ordinal), "glTF says its axes, and its values are named.");
            model.Index = 4;
            await model.RefreshAsync();
            Require(model.Result is null && model.Summary.Contains("line 1", StringComparison.Ordinal), "A broken file says why.");
            Expect(() => new PointFileImportViewModel([paths[^1]], folder), "OBJ, PLY, glTF or FBX");

            // All of them at once, as one step; a broken one is named and stops nobody.
            model.CopyIntoProject = true;
            var before = graph.Nodes.Count;
            var faults = await graph.AddPointFilesAsync(model.Answers(), 500, 300);
            Require(faults is [var fault] && fault.StartsWith("broken.obj: OBJ line 1", StringComparison.Ordinal) && graph.Nodes.Count == before + 8, "Four files, four cards with an output each: " + string.Join(" | ", faults));
            var names = PointSetTable.Names(graph.CreateSnapshot());
            Require(new[] { "Tree", "Tree 2", "cloud", "scene" }.All(names.Contains), "Each Point Set has a name of its own: " + string.Join(", ", names));
            var files = graph.CreateCurrentSnapshot().Nodes.Where(node => PointFileCard.Is(node.Kind)).Select(PointFileCard.File).ToArray();
            Require(files.Contains("Point Files/Tree.obj") && files.Contains("Tree.obj") && files.All(file => !Path.IsPathRooted(file)), "No card keeps a path outside the project: " + string.Join(", ", files));
            var sets = PointSetTable.Extract(WithoutEmpty(graph.CreateSnapshot(), card.Id)).Sets;
            Require(sets.Count(set => set.Baked is not null) == 4, "All four can be exported.");
            Require(undo.Undo() && graph.Nodes.Count == before, "One undo takes them all away.");
            Directory.Delete(outside, true);

            // MCP: a glTF needs no questions, and a setting goes through the background as well.
            card = graph.Nodes.Single(node => node.Id == card.Id);
            var active = new ActiveGraphProvider(graph);
            Require((await LiberaFxMcpTools.PointFile(active, card.Id.ToString(), "scene.glb")).Contains("_HEAT", StringComparison.Ordinal), "The tool reads a glTF without being told its axes.");
            await LiberaFxMcpTools.SetParameter(active, card.Id.ToString(), PointFileCard.UnitParameter, Json(3));
            Require(PointFileCard.ReadSettings(Shot(graph, graph.Nodes.Single(node => node.Id == card.Id))).MetresPerUnit == 3, "And changes its settings.");
        }
        finally { Directory.Delete(folder, true); }

        // The card of the opened effect has no file yet: its set is left out.
        static GraphSnapshot WithoutEmpty(GraphSnapshot root, Guid empty) => root with
        {
            Nodes = [.. root.Nodes.Select(node =>
            {
                if (node.Kind != GraphLayers.AttributeKind) return node;
                var outputs = node.ChildGraph!.Connections.Where(wire => wire.SourceNodeId == empty).Select(wire => wire.TargetNodeId).Append(empty).ToHashSet();
                return node with { ChildGraph = new([.. node.ChildGraph.Nodes.Where(item => !outputs.Contains(item.Id))], [.. node.ChildGraph.Connections.Where(wire => !outputs.Contains(wire.SourceNodeId))]) };
            })]
        };
    }

    // The window: its controls and its model say the same, and the picture shows an effect as it is, not mirrored.
    private static void Picture()
    {
        var folder = Folder();
        var file = Path.Combine(folder, "f.obj");
        File.WriteAllText(file, FigureObj([-1, 2, 3], 1, false));
        var window = new PointFileImportWindow(new([file], null));
        window.Show();
        try
        {
            Wait(window.Model.RefreshAsync());
            T Find<T>(string name) where T : Control => window.GetVisualDescendants().OfType<T>().Single(control => control.Name == name);
            Find<ComboBox>("PointFileUp").SelectedIndex = 4;
            Require(window.Model.Settings is { Up: 3, Front: -2 } && Find<ComboBox>("PointFileFront").SelectedIndex == 3, "Up +Z turns the front to -Y on the screen too.");
            Find<NumericUpDown>("PointFileUnit").Value = .01m;
            Find<CheckBox>("PointFileMirror").IsChecked = true;
            Wait(window.Model.RefreshAsync());
            Require(!Find<NumericUpDown>("PointFileCount").IsEnabled && Find<NumericUpDown>("PointFileMost").IsEnabled, "The count is for spread points only.");
            Find<ComboBox>("PointFilePointsFrom").SelectedIndex = 1;
            Find<NumericUpDown>("PointFileCount").Value = 321;
            Find<NumericUpDown>("PointFileSeed").Value = -4;
            Wait(window.Model.RefreshAsync());
            Require(window.Model is { Settings: { From: PointFilePlaces.Surface, Count: 321, Seed: -4 }, Result.Points: 321 } && Find<NumericUpDown>("PointFileCount").IsEnabled, "The dialog spreads the points too.");
            Find<ComboBox>("PointFilePointsFrom").SelectedIndex = 0;
            Wait(window.Model.RefreshAsync());
            Require(window.Model.Settings is { MetresPerUnit: .01, Mirror: true } && Find<TextBlock>("PointFileSummary").Text!.Contains('×') && Find<Button>("PointFileImport").IsEnabled, "The answers reach the model.");
        }
        finally { window.Close(); Directory.Delete(folder, true); }

        // A big triangle to the right of a small one.
        var vertices = new float[6 * 18];
        foreach (var (point, x, y) in new[] { (0, 1f, 0f), (1, 3f, 0f), (2, 1f, 2f), (3, -3f, 0f), (4, -2f, 0f), (5, -3f, 1f) }) (vertices[point * 18], vertices[point * 18 + 1]) = (x, y);
        foreach (var front in new[] { true, false })
        {
            var view = new ProceduralMeshPreviewView { FromFront = front, Width = 300, Height = 300 };
            var host = new Window { Width = 300, Height = 300, Content = view };
            host.Show();
            try
            {
                view.Show(ProceduralMeshPreview.FromVertices(vertices, [0, 1, 2, 3, 4, 5]));
                Dispatcher.UIThread.RunJobs();
                using var bitmap = new RenderTargetBitmap(new PixelSize(300, 300));
                bitmap.Render(host);
                double Middle(int triangle) => Enumerable.Range(0, 300 * 300).Where(at => view.Pick(new(at % 300, at / 300)).Triangle == triangle).Average(at => (double)(at % 300));
                Require(Middle(0) < Middle(1) == front, $"The big triangle, on the right of the effect, is on the {(front ? "left of who looks at its front" : "right of who looks along +Z")}.");
            }
            finally { host.Close(); }
        }

        // A round shape fills the view: it is measured by its vertices, not by the corners of its box.
        var diamond = new float[4 * 18];
        foreach (var (point, x, y) in new[] { (0, 1f, 0f), (1, 0f, 1f), (2, -1f, 0f), (3, 0f, -1f) }) (diamond[point * 18], diamond[point * 18 + 1]) = (x, y);
        var round = new ProceduralMeshPreviewView { FromFront = true, Width = 300, Height = 300 };
        var frame = new Window { Width = 300, Height = 300, Content = round };
        frame.Show();
        try
        {
            round.Show(ProceduralMeshPreview.FromVertices(diamond, [0, 1, 2, 0, 2, 3]));
            Dispatcher.UIThread.RunJobs();
            using var bitmap = new RenderTargetBitmap(new PixelSize(300, 300));
            bitmap.Render(frame);
            var wide = Enumerable.Range(0, 300).Count(x => round.Pick(new(x, 150)).Triangle >= 0);
            // The view starts at an angle, so the 276 pixels it may use are 180 here; by its box it would have 116.
            Require(wide is > 160 and < 200, $"A round shape fills {wide} of 300 pixels.");
        }
        finally { frame.Close(); }

        // From every side: in a left-handed space, up x towards the viewer is the right of the screen; and what is near follows a drag.
        var orbit = new EffectOrbit();
        foreach (var drag in new Vector[] { new(0, 0), new(70, 0), new(0, -60), new(-190, 25) })
        {
            orbit.Drag(drag);
            var (x, y, z) = (orbit.Project(1, 0, 0), orbit.Project(0, 1, 0), orbit.Project(0, 0, 1));
            var turn = x.Right * (y.Up * z.Near - y.Near * z.Up) - x.Up * (y.Right * z.Near - y.Near * z.Right) + x.Near * (y.Right * z.Up - y.Up * z.Right);
            var back = orbit.Unproject(2, 3);
            var there = orbit.Project(back.X, back.Y, back.Z);
            Require(Math.Abs(turn + 1) < 1e-9 && Math.Abs(there.Right - 2) < 1e-9 && Math.Abs(there.Up - 3) < 1e-9 && Math.Abs(there.Near) < 1e-9,
                $"The picture is not mirrored and a drag comes back where it was ({turn}, {there}).");
        }
        orbit = new EffectOrbit(front: true);
        var before = orbit.Project(0, 0, 1);
        orbit.Drag(new(20, 20));
        Require(orbit.Project(0, 0, 1) is var after && after.Right > before.Right && after.Up < before.Up, "What is near follows the pointer.");
    }
}
