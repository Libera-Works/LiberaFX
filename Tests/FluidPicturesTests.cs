using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Assets;

/// <summary>
/// #400 a fluid as pictures with an engine that this test plays: what is asked of it, the effect with only the fluid drawn,
/// light and cover from two backgrounds, cancel and broken replies. The engines' side: fluid_pictures_smoke and godot_editor_preview,
/// LiberaFxPreviewPicturesVerification, Libera.Editor.Preview.PictureSequence.
/// </summary>
internal static class FluidPicturesTests
{
    public static void Run() => GodotPackagePreviewTests.RunWithDispatcher(VerifyAsync(), TimeSpan.FromMinutes(2));

    private static async Task VerifyAsync()
    {
        VerifyIsolation();
        VerifyBoxes();
        var folder = Directory.CreateTempSubdirectory("liberafx-fluid-pictures-").FullName;
        try { await VerifyEngineAsync(folder); }
        finally { Directory.Delete(folder, true); }
        Console.WriteLine("Fluid pictures PASS: only the fluid is drawn, views, request, light and cover, cancel, broken replies.");
    }

    // A fluid stands in the Local Field graph of its scope.
    private static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) =>
        graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? All(child).Prepend(node) : [node]);

    internal static GraphNodeSnapshot Fluid(GraphSnapshot graph) => All(graph).Single(node => GpuParticleEditorService.IsFluid(node.Kind));

    private static GraphSnapshot WithSceneLight(GraphSnapshot graph) =>
        WithVolume(graph, volume => volume with { Light = new() { Source = Fluid3DLightSource.Scene } });

    internal static GraphSnapshot WithVolume(GraphSnapshot graph, Func<Fluid3DSettings, Fluid3DSettings> change) => graph with
    {
        Nodes = graph.Nodes.Select(node => node.ChildGraph is { } child ? node with { ChildGraph = WithVolume(child, change) }
            : GpuParticleEditorService.IsFluid(node.Kind) && GpuParticleEditorService.ReadState(node) is { Fluid3D: { } volume } state
                ? CardEmission.WithState(node, state with { Fluid3D = change(volume) }) : node).ToArray()
    };

    private static void VerifyIsolation()
    {
        var smoke = BundledSamples.Open("Fluid3DSmoke");
        var litSmoke = WithSceneLight(smoke);
        Require(FluidPictures.LitBy(Fluid(smoke)) == Fluid3DLightSource.None && FluidPictures.LitBy(Fluid(litSmoke)) == Fluid3DLightSource.Scene &&
            FluidPictures.LitBy(Fluid(WithSceneLight(BundledSamples.Open("Fluid3DWater")))) == Fluid3DLightSource.None, "The dialog knows whose light is fixed.");
        Require(FluidPictures.LitBy(Fluid(FluidPictures.Isolate(litSmoke, Fluid(litSmoke).Id))) == Fluid3DLightSource.Scene, "The fluid keeps its light.");

        // GPU particles that read the smoke: they still run, and draw nothing.
        var graph = BundledSamples.Open("Fluid3DParticles");
        var fluid = Fluid(graph);
        var alone = FluidPictures.Isolate(graph, fluid.Id);
        var particles = All(alone).Single(node => node.Kind.Value == "CpuParticle");
        Require(Drawers(graph, []) == 1 && Drawers(alone, FluidPictures.HiddenDraws(alone, fluid.Id)) == 0, "The particles run without a renderer.");
        Require(JsonSerializer.Serialize(GpuParticleEditorService.ReadState(Fluid(alone)).Fluid3D) ==
            JsonSerializer.Serialize(GpuParticleEditorService.ReadState(fluid).Fluid3D), "The fluid is as it was.");
        SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(alone));
        // The other way round: another fluid of the effect is not seen.
        var second = fluid with { Id = Guid.NewGuid(), Name = "Another smoke" };
        alone = FluidPictures.Isolate(Beside(graph), second.Id);
        using (var gpu = JsonDocument.Parse(Programs(alone, FluidPictures.HiddenDraws(alone, second.Id))))
            foreach (var item in gpu.RootElement.GetProperty("fluid3DPrograms").EnumerateArray())
                Require(new[] { "absorption", "emission", "colorA", "foam" }.All(name => item.GetProperty("settings").GetProperty(name).GetDouble() == 0) ==
                    (item.GetProperty("nodeId").GetGuid() == fluid.Id), "The other fluid takes no light and gives none, and this one is seen.");

        VerifyGroups();
        GraphSnapshot Beside(GraphSnapshot scope) => scope with
        {
            Nodes = [.. scope.Nodes.Select(node => node.ChildGraph is { } child ? node with { ChildGraph = Beside(child) } : node), .. scope.Nodes.Any(node => node.Id == fluid.Id) ? [second] : Array.Empty<GraphNodeSnapshot>()]
        };
        static byte[] Programs(GraphSnapshot graph, HashSet<Guid> hidden) =>
            SpawnableGroupPackage.Compile(graph, options: new VfxCompileOptions { HiddenPreviewNodeIds = hidden }).RootGpuPrograms;
        static int Drawers(GraphSnapshot graph, HashSet<Guid> hidden)
        {
            using var gpu = JsonDocument.Parse(Programs(graph, hidden));
            return gpu.RootElement.GetProperty("programs").EnumerateArray().Single().GetProperty("delivery").GetProperty("rendererBindings").GetArrayLength();
        }
        Refused(() => FluidPictures.Find(graph, particles.Id), "Fluid 2D or a Fluid 3D");
        Refused(() => FluidPictures.Find(graph, Guid.NewGuid()), "no such fluid");
    }

    // A Spawnable Group around the fluid plays once from the start: it loses what spawns it and where.
    private static void VerifyGroups()
    {
        var graph = BundledSamples.Open("Fluid3DExplosion");
        var fluid = Fluid(graph).Id;
        var group = graph.Nodes.Single(node => node.Kind == GraphNodeKind.SpawnableGroup);
        void Once(GraphSnapshot effect, string what)
        {
            var alone = FluidPictures.Isolate(effect, fluid);
            for (var scope = alone; scope.Nodes.FirstOrDefault(node => node.Kind == GraphNodeKind.SpawnableGroup) is { } outer; scope = outer.ChildGraph!)
            {
                var into = scope.Connections.Where(edge => edge.TargetNodeId == outer.Id).ToArray();
                Require(into.Length == 1 && into[0].TargetPortId == "spawn" && scope.Nodes.Single(node => node.Id == into[0].SourceNodeId).Kind.Value == "OnStart",
                    what + ": the group is spawned by On Start alone.");
            }
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(alone));
        }
        Require(FluidPictures.Find(graph, fluid).Id == fluid, "A fluid in a group is found.");
        Once(graph, "The sample");
        // Nothing spawns it, and a place of its own.
        Once(graph with { Connections = [] , Nodes = [group] }, "A group that nothing spawns");
        var matrix = GraphNodeDefinition.Core.Single(definition => definition.Kind.Value == "OwnerMatrix");
        var owner = new GraphNodeSnapshot(Guid.NewGuid(), matrix.Kind, matrix.Name, 0, 0, matrix.PortType, matrix.PortCategory);
        Once(graph with { Nodes = [.. graph.Nodes, owner], Connections = [.. graph.Connections, new(owner.Id, group.Id, "instanceMatrix")] }, "A group with a place");
        // A group in a group.
        var outer = group with { Id = Guid.NewGuid(), Name = "Outer", ChildGraph = graph };
        Once(graph with { Nodes = [outer], Connections = [] }, "Nested groups");
    }

    private static void VerifyBoxes()
    {
        static GraphNodeSnapshot Node(GraphNodeKind kind, GpuEditorState state) => CardEmission.WithState(
            new GraphNodeSnapshot(Guid.NewGuid(), kind, "Fluid", 0, 0, "", default), state);
        var volume = Node(GpuParticleEditorService.Fluid3DKind, new() { Fluid3D = Fluid3DPresets.Create(Fluid3DModel.Smoke) with { DomainWidth = 2, DomainHeight = 4, DomainDepth = 6 } });
        var front = FluidPictures.Box(volume, FluidPictureView.Front, 64, 128);
        Require(front is { Width: 2, Height: 4, Depth: 6 } && front.Center.SequenceEqual([1.0, 2, 3]) && front.Forward.SequenceEqual([0.0, 0, 1]), "Front is the front of the box: " + front);
        var side = FluidPictures.Box(volume, FluidPictureView.Side, 128, 128);
        Require(side is { Width: 6, Height: 6, Depth: 2 } && side.Forward.SequenceEqual([-1.0, 0, 0]), "The side is widened to the picture: " + side);
        var top = FluidPictures.Box(volume, FluidPictureView.Top, 100, 50);
        Require(top is { Width: 12, Height: 6, Depth: 4 } && top.Up.SequenceEqual([0.0, 0, 1]), "The top: " + top);
        var lake = Node(GpuParticleEditorService.FluidKind, new() { Fluid2D = Fluid2DPresets.Create(Fluid2DModel.ShallowWater, 64, 64) });
        Require(FluidPictures.Views(lake).SequenceEqual([FluidPictureView.Top]), "Shallow water lies flat.");
        Refused(() => FluidPictures.Box(lake, FluidPictureView.Front, 64, 64), "only be drawn from: Top");
        Require(FluidPictures.Steps(new() { Frames = 4, Seconds = 0.1, Start = 1 }).SequenceEqual([60, 62, 63, 65]), "Times are steps of 1/60 s.");
        Refused(() => FluidPictures.Steps(new() { Frames = 64, Seconds = 1 }), "more than the 60");
    }

    private static async Task VerifyEngineAsync(string folder)
    {
        var telemetry = new PreviewTelemetryStore();
        var engine = new PreviewAssetStore(telemetry);
        var peer = Guid.NewGuid();
        var requests = new List<JsonElement>();
        var cancels = new List<string>();
        Func<JsonElement, IEnumerable<object>> play = Pictures;
        Func<byte[], Task> answers(Guid sender) => bytes =>
        {
            using var document = JsonDocument.Parse(bytes.AsMemory(CompiledPreviewProtocol.HeaderSize));
            var request = document.RootElement.Clone();
            if (request.GetProperty("type").GetString() == "preview_pictures_cancel")
            {
                cancels.Add(request.GetProperty("requestId").GetString()!);
                return Task.CompletedTask;
            }
            requests.Add(request);
            foreach (var message in play(request))
                Require(engine.Receive(sender, JsonSerializer.SerializeToUtf8Bytes(message)), "The message is taken: " + JsonSerializer.Serialize(message)[..90]);
            return Task.CompletedTask;
        };
        telemetry.Connect(peer, 3, answers(peer), "127.0.0.1");
        Require(telemetry.Receive(peer, Encoding.UTF8.GetBytes(
            """{"type":"hello","version":1,"engine":"Godot","role":"editor","capabilities":["previewPictures","previewPictureSequence"]}""")), "Hello is taken.");
        var graph = BundledSamples.Open("Fluid3DFire");
        var fluid = Fluid(graph).Id;
        var settings = new PictureSequenceSettings { Name = "Fire", Width = 32, Height = 16, Frames = 3, Seconds = 0.1 };
        var steps = new List<double>();
        var result = await FluidPictures.WriteAsync(graph, new(fluid, settings, folder), engine, progress: new Progress(steps));
        var asked = requests.Single();
        Require(asked.GetProperty("steps").EnumerateArray().Select(step => step.GetInt32()).SequenceEqual([0, 2, 4]) &&
            asked.GetProperty("format").GetString() == "rgb16f" && asked.GetProperty("width").GetInt32() == 32 &&
            asked.GetProperty("view").GetProperty("height").GetDouble() > 0, "The engine is asked for steps, size and view.");
        var description = result.Pictures.Description;
        Require(description.Brightness == 4 && description is { Width: 32, Height: 16, Frames: 3 } && description.WidthMetres == 2 * description.HeightMetres &&
            !result.Pictures.CutAtEdge && !result.MovedToOrigin && File.Exists(result.Pictures.Files.Single()), "The light above 1 becomes the brightness: " + description);
        Require(steps.SequenceEqual(steps.Order()) && steps[^1] == 1 && cancels.Count == 0, "The progress rises to 1, and nothing is cancelled.");

        // Light and cover: 4 before black and 4.5 before white is light 4 with half cover.
        float[]? seen = null;
        await engine.PictureSequenceAsync(Sequence(1), (_, light) => seen = light.ToArray());
        var middle = (8 * 32 + 16) * 4;
        Require(seen!.AsSpan(middle, 4).SequenceEqual([4f, 4f, 4f, 0.5f]) && seen.AsSpan(0, 4).SequenceEqual([0f, 0f, 0f, 0f]), "Light and cover come from the two backgrounds.");

        var before = requests.Count;
        await RefusedAsync(() => FluidPictures.WriteAsync(graph, new(fluid, settings, folder), engine), "there already");
        Require(requests.Count == before, "A folder that cannot be written is refused before the drawing.");
        await FluidPictures.WriteAsync(graph, new(fluid, settings with { Output = PictureOutput.Files }, folder, Replace: true), engine);
        Require(Directory.GetFiles(folder, "*.png").Length == 3, "Three files take the place of the sheet.");

        play = request => Pictures(request).Skip(1);
        await RefusedAsync(() => engine.PictureSequenceAsync(Sequence(2), (_, _) => { }), "invalid picture");
        play = request => Pictures(request).SkipLast(3).Append(Done(request, 2));
        await RefusedAsync(() => engine.PictureSequenceAsync(Sequence(2), (_, _) => { }), "did not send all");
        play = request => [Done(request, 0, "Godot has no renderer.")];
        cancels.Clear();
        await RefusedAsync(() => engine.PictureSequenceAsync(Sequence(1), (_, _) => { }), "no renderer");
        Require(cancels.Count == 0, "An engine that ended by itself is not cancelled.");

        play = request => Pictures(request).Take(2);
        using var cancel = new CancellationTokenSource();
        var empty = Path.Combine(folder, "cancelled");
        var drawing = FluidPictures.WriteAsync(graph, new(fluid, settings, empty), engine, progress: new Progress([], cancel), cancellation: cancel.Token);
        try { await drawing; throw new InvalidOperationException("A cancel must end the drawing."); }
        catch (OperationCanceledException) { }
        Require(cancels.SequenceEqual([requests[^1].GetProperty("requestId").GetString()!]) && !Directory.Exists(empty), "The engine is told to stop, and no file is left.");
        // Unity takes the package as in its preview: behind its bindings (#400).
        play = Pictures;
        Require(!Sent(asked).AsSpan().StartsWith("LFXU"u8), "Godot takes the package alone.");
        telemetry.Disconnect(peer);
        engine.Disconnect(peer);
        peer = Guid.NewGuid();
        telemetry.Connect(peer, 3, answers(peer), "127.0.0.1");
        Require(telemetry.Receive(peer, Encoding.UTF8.GetBytes(
            """{"type":"hello","version":1,"engine":"Unity","role":"editor","capabilities":["previewPictureSequence"]}""")), "Hello is taken.");
        await FluidPictures.WriteAsync(graph, new(fluid, settings, folder, Replace: true), engine);
        var payload = Sent(requests[^1]);
        Require(payload.AsSpan().StartsWith("LFXU"u8) && Encoding.UTF8.GetString(payload, 8, BinaryPrimitives.ReadInt32LittleEndian(payload.AsSpan(4))) == "null",
            "Unity takes the package behind its bindings.");
        telemetry.Disconnect(peer);
        engine.Disconnect(peer);
    }

    private static byte[] Sent(JsonElement request)
    {
        using var zlib = new ZLibStream(new MemoryStream(request.GetProperty("package").GetBytesFromBase64()), CompressionMode.Decompress);
        var package = new MemoryStream();
        zlib.CopyTo(package);
        Require(package.Length == request.GetProperty("packageBytes").GetInt32() && package.Length > 0, "The package comes with the request.");
        return package.ToArray();
    }

    private static PreviewPictureSequence Sequence(int count) => new([1, 2, 3], Enumerable.Range(0, count).ToArray(), 32, 16, 1,
        new([0, 0, 0], [0, 0, 1], [0, 1, 0], 2, 1, 1));

    // Every picture in two parts: a bright square with half cover in the middle, nothing around it.
    private static IEnumerable<object> Pictures(JsonElement request)
    {
        int width = request.GetProperty("width").GetInt32(), height = request.GetProperty("height").GetInt32(), count = request.GetProperty("steps").GetArrayLength();
        for (var index = 0; index < count; index++)
            foreach (var (row, rows) in new[] { (0, 10), (10, height - 10) })
                yield return new
                {
                    type = "preview_pictures_part", requestId = request.GetProperty("requestId").GetString(), operation = "pictureSequence", index, row, rows,
                    black = Rows(row, rows, 4, 0), white = Rows(row, rows, 4.5f, 1)
                };
        yield return Done(request, count);

        string Rows(int first, int rows, float inside, float outside)
        {
            var bytes = new byte[rows * width * 6];
            for (var value = 0; value < rows * width * 3; value++)
            {
                int x = value / 3 % width, y = first + value / 3 / width;
                BinaryPrimitives.WriteHalfLittleEndian(bytes.AsSpan(value * 2),
                    (Half)(Math.Abs(x - width / 2) < 4 && Math.Abs(y - height / 2) < 4 ? inside : outside));
            }
            using var output = new MemoryStream();
            using (var zlib = new ZLibStream(output, CompressionLevel.Fastest, true)) zlib.Write(bytes);
            return Convert.ToBase64String(output.ToArray());
        }
    }

    private static object Done(JsonElement request, int pictures, string? error = null) => new
        { type = "preview_pictures_result", requestId = request.GetProperty("requestId").GetString(), operation = "pictureSequence", pictures, error };

    private sealed class Progress(List<double> steps, CancellationTokenSource? cancel = null) : IProgress<double>
    {
        public void Report(double value) { steps.Add(value); cancel?.Cancel(); }
    }

    private static void Refused(Action action, string reason)
    {
        try { action(); }
        catch (ArgumentException ex) when (ex.Message.Contains(reason, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"Expected a refusal that says '{reason}'.");
    }

    private static async Task RefusedAsync(Func<Task> action, string reason)
    {
        try { await action(); }
        catch (Exception ex) when (ex.Message.Contains(reason, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"Expected a refusal that says '{reason}'.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
