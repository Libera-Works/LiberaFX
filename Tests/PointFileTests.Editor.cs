using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.PointSets.Files;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.PointSets;
using ModelContextProtocol;

namespace LiberaFx.Tests;

internal static partial class PointFileTests
{
    // An effect whose emitter reads the Point Set of a Point File card, open at its Attribute Graph.
    private static (GraphWorkspaceViewModel Graph, GraphNodeViewModel Card, UndoRedoManager Undo) Open(string folder)
    {
        var undo = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(undo) { ProjectFileKey = Path.Combine(folder, "effect.lfxproj") };
        graph.InitializeFromSnapshot(WithCard(Definition()));
        Require(graph.EnterLayer(GraphLayer.Attribute), "The Attribute Graph opens.");
        return (graph, graph.Nodes.Single(node => node.Definition.Kind.Value == PointFileCard.NodeKind), undo);
    }

    private static GraphNodeSnapshot Definition(params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.Find(new(PointFileCard.NodeKind)) ?? throw new InvalidOperationException("There is no Point File node.");
        return new(Guid.NewGuid(), definition.Kind, "My file", 0, 0, definition.PortType, definition.PortCategory, Parameters: parameters);
    }

    // CpuMeshSurface with the card in the place of its sphere.
    private static GraphSnapshot WithCard(GraphNodeSnapshot card)
    {
        var root = ParticleSamples.Create("CpuMeshSurface");
        return root with
        {
            Nodes = [.. root.Nodes.Select(node =>
            {
                if (node.Kind != GraphLayers.AttributeKind) return node;
                var output = node.ChildGraph!.Nodes.Single(item => item.Kind.Value == PointSetTable.OutputKind);
                return node with { ChildGraph = new([card, output], [new(card.Id, output.Id, "model", "points")]) };
            })]
        };
    }

    private static GraphNodeSnapshot Shot(GraphWorkspaceViewModel graph, GraphNodeViewModel card) => graph.CreateCurrentSnapshot().Nodes.Single(node => node.Id == card.Id);
    private static BakeFile.Data Points(GraphNodeSnapshot card) => BakeFile.Read(new PointFileCard().Points(card, "Set").Bytes);
    private static JsonElement Json(object value) => JsonSerializer.SerializeToElement(value);

    private static async Task Card()
    {
        var folder = Folder();
        try
        {
            var (graph, card, undo) = Open(folder);
            // Undo may make the nodes of the open graph again.
            bool Back()
            {
                var done = undo.Undo();
                card = graph.Nodes.Single(node => node.Id == card.Id);
                return done;
            }
            Expect(() => PointSetTable.Extract(graph.CreateSnapshot()), "choose the file of 'My file'");
            Require(graph.PointFileStatus(card).Contains("OBJ", StringComparison.Ordinal), "An empty card asks for a file.");
            await Refuse(() => graph.ReadPointFileAsync(card), "OBJ");

            // A file of the project's folder is kept by its place from there.
            Directory.CreateDirectory(Path.Combine(folder, "scans"));
            var path = Path.Combine(folder, "scans", "f.obj");
            File.WriteAllText(path, FigureObj([-1, 2, 3], 1, false));
            await graph.ReadPointFileAsync(card, new(path));
            var shot = Shot(graph, card);
            Require(PointFileCard.File(shot) == "scans/f.obj" && Near(Points(shot).Values.Chunk(12).Max(row => row[1]), 2) && PointFileCard.Info(shot) is { Triangles: 48, Points: 96, Ability: "Surface" }, "The card has the points of the file.");
            Require(graph.PointFileStatus(card).Contains("× 2 ×", StringComparison.Ordinal), "The status tells the size: " + graph.PointFileStatus(card));
            var compiled = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph.CreateSnapshot()));

            // A setting takes the points along, in one undo step.
            graph.SetParameter(card, PointFileCard.UnitParameter, Json(.5));
            Require(Near(Points(Shot(graph, card)).Values.Chunk(12).Max(row => row[1]), 1), "Half a metre a unit makes the figure half as high.");
            Require(Back() && Near(Points(Shot(graph, card)).Values.Chunk(12).Max(row => row[1]), 2), "Undo brings setting and points back together.");
            // Up onto the axis of the front turns the front along, and back again: no pair is out of reach.
            graph.SetParameter(card, PointFileCard.UpParameter, Json("+z"));
            Require(PointFileCard.ReadSettings(Shot(graph, card)) is { Up: 3, Front: -2 }, "Up +Z turns the front to -Y.");
            graph.SetParameter(card, PointFileCard.FrontParameter, Json("+z"));
            Require(PointFileCard.ReadSettings(Shot(graph, card)) is { Up: 2, Front: 3 } && Near(Points(Shot(graph, card)).Values.Chunk(12).Max(row => row[1]), 2), "Front +Z turns up back to +Y.");
            graph.SetParameter(card, PointFileCard.UpParameter, Json("-z"));
            Require(PointFileCard.ReadSettings(Shot(graph, card)) is { Up: -3, Front: 2 }, "Up -Z turns the front to +Y.");
            for (var step = 0; step < 3; step++) Back();
            var old = Shot(graph, card);
            Expect(() => graph.SetParameter(card, PointFileCard.UpParameter, Json("up")), "is no axis");
            Expect(() => graph.SetParameter(card, PointFileCard.UnitParameter, Json(-1)), "above 0");
            Require(JsonSerializer.Serialize(old) == JsonSerializer.Serialize(Shot(graph, card)), "A setting that cannot be is refused and changes nothing.");

            // The faces give any number of points: a set of points only.
            graph.SetParameter(card, PointFileCard.PointsFromParameter, Json("surface"));
            Require(PointFileCard.Info(Shot(graph, card)) is { Points: 10_000, Ability: "Points", Triangles: 0 }, "10,000 points at first.");
            graph.SetParameter(card, PointFileCard.CountParameter, Json(250));
            var spread = Points(Shot(graph, card)).Values;
            graph.SetParameter(card, PointFileCard.SeedParameter, Json(7));
            Require(spread.Length == 250 * 12 && Points(Shot(graph, card)).Values.Length == spread.Length && !Points(Shot(graph, card)).Values.SequenceEqual(spread) && !graph.PointFileStatus(card).Contains("points were taken", StringComparison.Ordinal), "Count and seed read the points again.");
            Back(); Back(); Back();
            Require(PointFileCard.Info(Shot(graph, card)) is { Points: 96, Ability: "Surface" }, "Undo brings the vertices and the faces back.");

            // The file changes: the card says so and keeps its points until it is told to read again.
            File.WriteAllText(path, FigureObj([-1, 2, 3], 3, false));
            Require(graph.PointFileStatus(card).Contains("Read Again", StringComparison.Ordinal) && Near(Points(Shot(graph, card)).Values.Chunk(12).Max(row => row[1]), 2), "A changed file changes no effect by itself.");
            var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
            graph.SelectNode(card);
            Require(pane.IsPointFileCard && pane.PointFileStatus.Contains("Read Again", StringComparison.Ordinal), "Node Properties shows the card's actions and the state of the file.");
            await pane.ReadPointFileAsync();
            Require(Near(Points(Shot(graph, card)).Values.Chunk(12).Max(row => row[1]), 6) && !pane.PointFileStatus.Contains("Read Again", StringComparison.Ordinal), "Read Again takes the new points.");
            Back();

            // A file with another ending starts with the usual axes of its format; the name alone reads it, too.
            File.WriteAllBytes(Path.Combine(folder, "cloud.ply"), Cloud(3, i => (0, 0, i)));
            graph.SetParameter(card, PointFileCard.FileParameter, Json("cloud.ply"));
            shot = Shot(graph, card);
            Require(PointFileCard.ReadSettings(shot) is { Up: 3, Front: -2 } && Points(shot).Values[12 * 2 + 1] == 2 && PointFileCard.Info(shot)!.Ability == "Points", "A PLY stands on its Z.");
            Expect(() => graph.SetParameter(card, PointFileCard.FileParameter, Json("missing.ply")), "is not there");
            Back();

            // Without the file the effect opens and exports as before; only a setting needs it.
            Directory.Delete(Path.Combine(folder, "scans"), true);
            Require(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph.CreateSnapshot())).AsSpan().SequenceEqual(compiled), "The export needs no file.");
            Require(graph.PointFileStatus(card).Contains("not there", StringComparison.Ordinal), "The card says that the file is gone.");
            Expect(() => graph.SetParameter(card, PointFileCard.MirrorParameter, Json(true)), "is not there");

            // Settings that a tool changed without the file, damaged points, and points that are missing.
            shot = Shot(graph, card);
            GraphNodeSnapshot Changed(string id, object value) => shot with { Parameters = [.. shot.Parameters!.Select(item => item.Id == id ? item with { Value = Json(value) } : item)] };
            Expect(() => Points(Changed(PointFileCard.UnitParameter, 2.0)), "were changed without its file");
            Expect(() => Points(Changed(PointFileCard.DataParameter, "AAAA")), "are damaged");
            Expect(() => Points(Changed(PointFileCard.DataParameter, "####")), "are damaged");
            Expect(() => Points(Changed(PointFileCard.InfoParameter, "{")), "has not been read");
            Require(PointSetCardStatsOf(Changed(PointFileCard.InfoParameter, "")).Error!.Contains("has not been read", StringComparison.Ordinal), "The card shows why it has no points.");
            Require(PointSetCardStatsOf(shot) is { Points: 96, Primitives: 48, Error: null, Sample.Length: > 0, Ability: ShapeAbility.Surface }, "The card shows its counts.");

            // What an emitter can do with it.
            graph.NavigateToGraph(0);
            var source = EmitShapes.Find(graph.CreateSnapshot(), ParticleSamples.MeshSurfacePointSet)!;
            Require(EmitShapes.Refusal(source, EmitPick.Surface) is null && EmitShapes.Refusal(source, EmitPick.Points) is null && EmitShapes.Refusal(source, EmitPick.Inside) == "Imported" &&
                EmitShapes.Refusal(source, EmitPick.Edge) == "Edge", "A model from a file is an imported model.");
        }
        finally { Directory.Delete(folder, true); }
    }

    private static async Task Tool()
    {
        var folder = Folder();
        try
        {
            var (graph, card, _) = Open(folder);
            var active = new ActiveGraphProvider(graph);
            var path = Path.Combine(folder, "cloud.ply");
            File.WriteAllBytes(path, Cloud(2000, i => (0, 0, i * .001)));
            await Refuse(() => LiberaFxMcpTools.PointFile(active, card.Id.ToString(), path), "Which axis of it points up");
            await Refuse(() => LiberaFxMcpTools.PointFile(active, card.Id.ToString(), path, up: "+z", front: "-y"), "up +z, front -y, metresPerUnit 1");
            await Refuse(() => LiberaFxMcpTools.PointFile(active, card.Id.ToString(), path, up: "z", front: "-y", metresPerUnit: 1), "is no axis");
            using var answer = JsonDocument.Parse(await LiberaFxMcpTools.PointFile(active, card.Id.ToString(), path, up: "+z", front: "-y", metresPerUnit: 1));
            Require(answer.RootElement.GetProperty("points").GetInt32() == 2000 && Near(answer.RootElement.GetProperty("sizeInMetres")[1].GetDouble(), 1.999), "The tool reads the file and tells its size.");
            using var fewer = JsonDocument.Parse(await LiberaFxMcpTools.PointFile(active, card.Id.ToString(), mostPoints: 10, origin: "middle"));
            Require(fewer.RootElement.GetProperty("points").GetInt32() == 10 && fewer.RootElement.GetProperty("inFile").GetInt32() == 2000, "Without a file the card's own is read again.");
            await Refuse(() => LiberaFxMcpTools.PointFile(active, card.Id.ToString(), pointsFrom: "surface", count: 20), "no faces to spread");
            File.WriteAllText(Path.Combine(folder, "f.obj"), FigureObj([-1, 2, 3], 1, false));
            using var spread = JsonDocument.Parse(await LiberaFxMcpTools.PointFile(active, card.Id.ToString(), Path.Combine(folder, "f.obj"), up: "+y", front: "+z", metresPerUnit: 1, pointsFrom: "surface", count: 20, seed: 3));
            Require(spread.RootElement.GetProperty("points").GetInt32() == 20 && spread.RootElement.GetProperty("triangles").GetInt32() == 0, "The tool spreads points over the faces.");
            await LiberaFxMcpTools.PointFile(active, card.Id.ToString(), path, up: "+z", front: "-y", metresPerUnit: 1, pointsFrom: "vertices");
            var node = await LiberaFxMcpTools.PointFile(active, card.Id.ToString(), mostPoints: 1000);
            var shown = await LiberaFxMcpTools.SetParameter(active, card.Id.ToString(), PointFileCard.MostPointsParameter, Json(900));
            Require(shown.Length < 8000 && shown.Contains("characters of baked data", StringComparison.Ordinal) && node.Length < 2000, "The points themselves are not sent to a client.");
        }
        finally { Directory.Delete(folder, true); }
    }

    private static void Viewer()
    {
        // A set with lines and one with named attributes, as the cards of BakedPointSources give them.
        float[] values = [0, 0, 0, 0, 0, 1, .1f, .2f, .3f, 1, .5f, .25f, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 0, 0];
        var lines = PointSetPreviewTable.FromBaked("Lines", BakeFile.WritePoints([0, 0, 0], [1, 0, 0], new byte[32], values, BakeFile.Primitive.Lines, [0, 1], [new("Letter", 1, [4, 7]), new("Place", 3, [1, 2, 3, 4, 5, 6])])).Table;
        Require(lines is { PointCount: 2, PrimitiveCount: 0, LineCount: 1 }, "Lines are counted as lines.");
        var columns = lines.ColumnsFor(PointSetDomain.Point);
        double[] Cell(string name) => lines.Values(PointSetDomain.Point, name == "Color" ? 0 : 1, columns.Single(column => column.Name == name));
        Require(columns.Select(column => column.Name).SequenceEqual(["Position", "Normal", "Tangent", "UV0", "UV1", "Color", "Letter", "Place"]) && Cell("Letter").SequenceEqual([7d]) &&
            Cell("Place").SequenceEqual([4d, 5, 6]) && Near(Cell("Color")[1], .2) && Cell("Tangent").SequenceEqual([0d, 0, 0, 1]), "The sheet lists the named attributes too.");

        var graph = WithCard(PointFileCard.With(PointFileCard.With(Definition(), "f.obj", PointFileSettings.Usual("f.obj")),
            PointFileImport.Import("f.obj", Encoding.ASCII.GetBytes(FigureObj([-1, 2, 3], 1, false)), PointFileSettings.Usual("f.obj"))));
        var attributes = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind).ChildGraph!;
        var model = PointSetViewerWindow.SourceModel(attributes, attributes.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind).Id);
        var window = new PointSetViewerWindow("F", model ?? throw new InvalidOperationException("The viewer opens a Point File.")) { Width = 1200, Height = 700 };
        window.Show();
        try
        {
            Wait(window.LoadAsync());
            Require(window.Table is { PointCount: 96, PrimitiveCount: 48 }, "The viewer shows the points of the card.");
            window.SourceChanged(model with { Parameters = [] });
            for (var spin = 0; spin < 400 && window.Table is not null; spin++) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
            Require(window.Table is null, "A card without points leaves no old table.");
        }
        finally { window.Close(); }
    }

    private static void Library()
    {
        // A library may hold the card; its points come through its copy in the effect.
        var root = WithCard(PointFileCard.With(PointFileCard.With(Definition(), "f.obj", PointFileSettings.Usual("f.obj")),
            PointFileImport.Import("f.obj", Encoding.ASCII.GetBytes(FigureObj([-1, 2, 3], 1, false)), PointFileSettings.Usual("f.obj"))));
        var direct = PointSetTable.Extract(root).Sets.Single();
        var linked = PointSetTable.Extract(PointSetLibraryTests.Library(root, null, soft: false, out _)).Sets.Single();
        Require(linked.Library is not null && linked.Baked!.Bytes.AsSpan().SequenceEqual(direct.Baked!.Bytes), "A Point Set library holds the points of a file.");
        SpawnableGroupPackage.Compile(PointSetLibraryTests.Library(root, null, soft: true, out _));
    }

    private static void Native()
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            // The sample: one particle a point, and after its flight each stands on its point with the colour of the file.
            var sample = ParticleSamples.Create(ParticleSamples.PointFileName);
            var card = GraphLayers.Find(sample, GraphLayer.Attribute)!.ChildGraph!.Nodes.Single(node => PointFileCard.Is(node.Kind));
            var points = Points(card).Values.Chunk(12).ToArray();
            var landed = Particles(library, sample, 170);
            Require(points.Length == 2400 && landed.Count == points.Length, $"One particle for each point: {landed.Count} of {points.Length}.");
            foreach (var (id, lanes) in landed)
            {
                var point = points[(int)(id % (ulong)points.Length)];
                Require(Enumerable.Range(0, 3).All(lane => Near(lanes[lane], point[lane])) && Enumerable.Range(0, 3).All(lane => Near(lanes[3 + lane], point[6 + lane], 1e-3)), $"Particle {id} stands on its point with its colour.");
            }
            Require(points.Min(row => row[1]) is > -.001f and < .001f && Near(points.Max(row => row[1]), 2, .01), "The shell stands on the ground, two metres high.");

            // The faces of a model: Surface puts particles on the figure, by area.
            var figure = WithCard(PointFileCard.With(PointFileCard.With(Definition(), "f.obj", PointFileSettings.Usual("f.obj")),
                PointFileImport.Import("f.obj", Encoding.ASCII.GetBytes(FigureObj([-1, 2, 3], 1, false)), PointFileSettings.Usual("f.obj"))));
            var born = Particles(library, figure, 0);
            double Area((double[] Low, double[] High) box) { var s = box.Low.Zip(box.High, (a, b) => b - a).ToArray(); return 2 * (s[0] * s[1] + s[1] * s[2] + s[2] * s[0]); }
            bool On((double[] Low, double[] High) box, double[] p) => Enumerable.Range(0, 3).All(lane => p[lane] >= box.Low[lane] - 1e-4 && p[lane] <= box.High[lane] + 1e-4) &&
                Enumerable.Range(0, 3).Any(lane => Near(p[lane], box.Low[lane]) || Near(p[lane], box.High[lane]));
            Require(born.Count == 256 && born.All(item => Figure.Any(box => On(box, item.Lanes))), "Every particle is born on a face of the figure.");
            var stem = born.Count(item => On(Figure[0], item.Lanes)) / 256.0;
            var expected = Area(Figure[0]) / Figure.Sum(Area);
            Require(Math.Abs(stem - expected) < .12, $"The faces share the particles by area: {stem:0.00} on the stem, {expected:0.00} expected.");
        }
        finally { NativeLibrary.Free(library); }
    }

    private static List<(ulong Id, double[] Lanes)> Particles(nint library, GraphSnapshot graph, int steps)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        void Native(int result) => Require(result == 0, "Native operation failed: " + result);
        var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Native(Export<HostCreate>("libera_spawnable_host_create")(package, (ulong)package.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            var advance = Export<HostAdvance>("libera_spawnable_host_advance");
            Native(advance(host, 0, 0));
            for (var step = 1; step <= steps; step++) Native(advance(host, step / 60.0, 1 / 60.0));
            var id = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToByteArray(true);
            Native(Export<ParticleCount>("libera_spawnable_host_cpu_particle_count")(host, id, out var count));
            var read = Export<ParticleAt>("libera_spawnable_host_cpu_particle_at");
            var result = new List<(ulong, double[])>();
            for (uint index = 0; index < count; index++)
            {
                Native(read(host, id, index, memory));
                result.Add(((ulong)Marshal.ReadInt64(memory), Enumerable.Range(0, 7).Select(lane => CpuParticleSnapshotLayout.Lane(memory, lane)).ToArray()));
            }
            return result;
        }
        finally { Marshal.FreeHGlobal(memory); Native(Export<HostRelease>("libera_spawnable_host_release")(host)); }
    }

    private static PointSetStats PointSetCardStatsOf(GraphNodeSnapshot node)
    {
        for (var spin = 0; spin < 2000; spin++)
        {
            if (PointSetCardStats.Get(node) is { } stats) return stats;
            Thread.Sleep(5);
        }
        throw new InvalidOperationException("The card never got its counts.");
    }

    private static void Wait(Task task)
    {
        for (var spin = 0; spin < 12000 && !task.IsCompleted; spin++) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
        Require(task.IsCompleted, "The work did not end in a minute.");
        task.GetAwaiter().GetResult();
    }

    private static async Task Refuse(Func<Task> action, string message)
    {
        try { await action(); }
        catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException or McpException)
        {
            Require(exception.Message.Contains(message, StringComparison.Ordinal), $"Expected '{message}', got '{exception.Message}'.");
            return;
        }
        throw new InvalidOperationException($"Expected an error with '{message}'.");
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostCreate(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostAdvance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostRelease(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ParticleCount(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ParticleAt(ulong host, byte[] id, uint index, nint output);
}
