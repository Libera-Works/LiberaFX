using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Native;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Tests;

/// <summary>#510 (docs/design/preview-lines.md): the lines that the live preview draws over an effect.</summary>
internal static class PreviewLineTests
{
    private const PreviewLines Both = PreviewLines.Speed | PreviewLines.Shapes;

    /// <param name="packages">A folder for the packages of Tests/Engines/preview_lines.py; then nothing else is done.</param>
    public static void Run(string? packages = null)
    {
        if (packages is not null)
        {
            Directory.CreateDirectory(packages);
            foreach (var (name, graph) in new[] { ("cpu", Standing()), ("gpu", OnGpu(Standing())) })
            {
                File.WriteAllBytes(Path.Combine(packages, name + ".lfxp"), Bytes(Compile(graph, Both)));
                File.WriteAllBytes(Path.Combine(packages, name + "-off.lfxp"), Bytes(Compile(graph, PreviewLines.None)));
            }
            return;
        }
        Cards();
        Values();
        Switches();
        Sends();
        Console.WriteLine("Preview lines PASS: speed on the CPU and the GPU, planes, balls and boxes, off without a byte, and the particles play as before.");
    }

    /// <summary>What the compiler makes of them; needs no native library.</summary>
    internal static void Cards()
    {
        foreach (var (name, graph) in new[] { ("CPU", CollideFixtures.Sparks()), ("GPU", OnGpu(CollideFixtures.Sparks())) })
        {
            var (off, speed, shapes) = (Compile(graph, PreviewLines.None), Compile(graph, PreviewLines.Speed), Compile(graph, PreviewLines.Shapes));
            Require(Bytes(off).SequenceEqual(Bytes(SpawnableGroupPackage.Compile(graph))), name + ": switched off, the package has the same bytes as one that knows no lines.");
            Require(Bytes(speed).SequenceEqual(Bytes(Compile(graph, PreviewLines.Speed))) && Bytes(shapes).SequenceEqual(Bytes(Compile(graph, PreviewLines.Shapes))), name + ": two compiles give the same lines.");
            foreach (var lines in new[] { speed, shapes })
                Require(Plays(lines) == Plays(off), name + ": the particles play as without lines.");
            Require(Sprites(speed) == Sprites(off) + 1 && Ribbons(speed).Count == 0, $"{name}: one more draw shows the speed: {Sprites(off)} -> {Sprites(speed)}.");
            Require(Sprites(shapes) == Sprites(off) && Ribbons(shapes).Count == 2, $"{name}: the crate and the ground have an outline each: {Ribbons(shapes).Count}.");
            var card = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
            Require(Bytes(Compile(graph, Both, [card.Id])).SequenceEqual(Bytes(Compile(graph, PreviewLines.None, [card.Id]))), name + ": a system that is hidden has no lines.");
        }
        Outlines();
    }

    private static void Outlines()
    {
        var sparks = CollideFixtures.Sparks();
        var drawn = Ribbons(Compile(sparks, PreviewLines.Shapes)).Select(Points).ToArray();
        double[] centre = [1.2, .3, 0];
        var box = drawn.Single(points => points.Any(point => point[1] > .55));
        Require(box.Length == 30 && box.All(point => Near(Enumerable.Range(0, 3).Max(axis => Math.Abs(point[axis] - centre[axis])), .3)), "Every point of the crate's outline is on the crate.");
        Require(Enumerable.Range(0, 3).All(axis => Near(box.Max(point => point[axis]), centre[axis] + .3) && Near(box.Min(point => point[axis]), centre[axis] - .3)), "The outline reaches all six faces.");
        var ground = drawn.Single(points => points != box);
        Require(ground[..^2].All(point => Near(point[1], 0)) && ground[^1][1] > .4, "The ground lies at its Point, and its Normal stands on it.");

        // A ball, the normal of a slope, and a card that nothing reads.
        var ball = Changed(sparks, (_, node) => Name(node) == "CollideBox" ? Of("CollideSphere", node, ("center", "vector3", new[] { 1d, 2, 3 }), ("sphereRadius", "float", .5)) : node);
        var round = Ribbons(Compile(ball, PreviewLines.Shapes)).Select(Points).Single(points => points.Length > 50);
        Require(round.All(point => Near(Math.Sqrt(Square(point[0] - 1) + Square(point[1] - 2) + Square(point[2] - 3)), .5)), "Every point of the ball's outline is on the ball.");
        var slope = Changed(sparks, (_, node) => Name(node) == "CollidePlane" ? Set(Set(node, "normal", "vector3", new[] { 3d, 4, 0 }), "point", "vector3", new[] { 0d, 1, 0 }) : node);
        var tilted = Ribbons(Compile(slope, PreviewLines.Shapes)).Select(Points).Single(points => points.Length == 12);
        Require(tilted[..^2].All(point => Near(point[0] * .6 + (point[1] - 1) * .8, 0)), "A slope's outline lies in the slope.");
        var loose = Changed(sparks, (stage, node) => node, stage => stage with { Nodes = [.. stage.Nodes, Of("CollideSphere", stage.Nodes[0]) with { Id = Guid.NewGuid() }] });
        Require(Ribbons(Compile(loose, PreviewLines.Shapes)).Count == 2, "A Collide card that nothing reads has no outline.");

        // The place over a pin of the card: a Transform takes the wire. Worked out in the stage: each particle has a shape of its own.
        var input = Of("CpuParticleInputVector3", sparks.Nodes[0]) with { Id = Guid.NewGuid() };
        var wired = Changed(sparks, (_, node) => node, stage => To(stage, input, "center"));
        var place = Of("FloatX3", sparks.Nodes[0], ("value", "vector3", new[] { 4d, 5, 6 })) with { Id = Guid.NewGuid() };
        var card = wired.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        wired = wired with { Nodes = [.. wired.Nodes, place], Connections = [.. wired.Connections, new(place.Id, card.Id, CpuParticleSchema.PortId(input.Id), null)] };
        var moved = Ribbons(Compile(wired, PreviewLines.Shapes));
        var around = moved.Select(Points).Single(points => points.Length == 30);
        Require(around.All(point => Near(point.Max(Math.Abs), .3)), "With its Center on a wire the outline is made around 0 and placed by a matrix.");
        Require(PreviewLineCards.Undrawn(wired).Count == 0 && PreviewLineCards.Undrawn(sparks).Count == 0, "All of them are drawn.");
        // The Draw Matrix of the card moves its particles, so it moves the outlines: through the Transform when there is one.
        var home = Of("Transform", sparks.Nodes[0]) with { Id = Guid.NewGuid() };
        foreach (var (graph, through) in new[] { (sparks, 0), (wired, 1) })
        {
            var owner = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
            var before = graph with { Nodes = [.. graph.Nodes, home], Connections = [.. graph.Connections, new(home.Id, owner.Id, "drawMatrix", "value")] };
            var placed = PreviewLineCards.Add(before, PreviewLines.Shapes, null).Connections.Where(edge => edge.SourceNodeId == home.Id && edge.TargetNodeId != owner.Id).ToArray();
            Require(placed.Length == 2 && placed.All(edge => edge.SourcePortId == "value") && placed.Count(edge => edge.TargetPortId == "parent") == through && placed.Count(edge => edge.TargetPortId == "drawMatrix") == 2 - through,
                "Both outlines lie where the Draw Matrix of the Particle card puts its particles.");
        }
        var worked = Of("AddVector3", sparks.Nodes[0]) with { Id = Guid.NewGuid() };
        var calculated = Changed(sparks, (_, node) => node, stage => To(stage, worked, "center"));
        Require(PreviewLineCards.Undrawn(calculated) is ["Crate"] && Ribbons(Compile(calculated, PreviewLines.Shapes)).Count == 1, "A Center that the stage works out has no outline, and the card is named.");

        static GraphSnapshot To(GraphSnapshot stage, GraphNodeSnapshot source, string port) => stage.Nodes.FirstOrDefault(node => Name(node) == "CollideBox") is { } crate
            ? stage with { Nodes = [.. stage.Nodes, source], Connections = [.. stage.Connections, new(source.Id, crate.Id, port, null)] } : stage;
    }

    /// <summary>The Render Graph of a line of speed, run by Core.</summary>
    private static void Values()
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var graph = CollideFixtures.Sparks();
            var capacity = CpuParticleCompilation.Parameter(graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)), "capacity").GetDouble();
            var line = PreviewLineCards.Add(graph, PreviewLines.Speed, null).Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).ChildGraph!.Nodes.Single(node => node.Name == "Speed");
            var compiled = RenderGraphCompilation.Compile(line);
            Require(Export<Create>("libera_render_graph_create")(compiled.Binary, (ulong)compiled.Binary.Length, out var native) == 0, "The Render Graph loads.");
            try
            {
                double[] Draw(double[] velocity, double seed, string output, int width)
                {
                    var (one, values) = (new byte[192], new double[compiled.Stride]);
                    double[] position = [1, 2, 3];
                    for (var axis = 0; axis < 3; axis++)
                    {
                        BitConverter.TryWriteBytes(one.AsSpan(axis * 8), position[axis]);
                        BitConverter.TryWriteBytes(one.AsSpan(24 + axis * 8), velocity[axis]);
                    }
                    BitConverter.TryWriteBytes(one.AsSpan(104), 1d); // life
                    BitConverter.TryWriteBytes(one.AsSpan(184), seed); // random
                    Require(Export<Evaluate>("libera_render_graph_evaluate")(native, one, 1, 0, 0, values) == 0, "The Render Graph runs.");
                    return values.AsSpan(compiled.Outputs.Single(item => item.Id == output).Offset, width).ToArray();
                }
                static bool Same(double[] a, double[] b) => a.Zip(b).All(pair => Near(pair.First, pair.Second));
                double[] way = [0, 30, 40]; // 50 m/s: 5 m in 0.1 s
                Require(Same(Draw(way, 0, "position", 3), [1, 3.5, 5]) && Same(Draw(way, 0, "up", 3), [0, .6, .8]) && Near(Draw(way, 0, "size", 2)[1], PreviewLineCards.Seconds * 50),
                    "The line starts at the particle, lies along its Velocity and is as long as its way in 0.1 s.");
                Require(Same(Draw([0, 0, 0], 0, "size", 2), [0, 0]), "A particle at rest has no line.");
                var share = PreviewLineCards.Most / capacity;
                Require(share < 1 && Draw(way, share * .9, "size", 2)[1] > 1 && Same(Draw(way, share * 1.1, "size", 2), [0, 0]), $"The Seed picks the same {PreviewLineCards.Most} of {capacity} particles in every frame.");
            }
            finally { Export<Destroy>("libera_render_graph_destroy")(native); }
        }
        finally { NativeLibrary.Free(library); }
    }

    private static void Switches()
    {
        var main = new MainViewModel();
        Require(main.PreviewLines == PreviewLines.None, "No line is drawn until somebody switches it on.");
        (main.ShowParticleSpeed, main.ShowCollisionShapes) = (true, true);
        Require(main.PreviewLines == Both, "Each switch has its own lines.");
    }

    private static void Sends()
    {
        var graph = CollideFixtures.Sparks();
        var sender = new PackagePreviewSender();
        CompiledPreviewMessage Send(long sequence, PreviewLines lines, GraphSnapshot shown)
        {
            var message = sender.Prepare(new PreviewPublication(sequence, "lines", shown, new(true, 1, 60, 0, 120, true)) { Lines = lines }, false)!;
            sender.Sent(message);
            return message;
        }
        Require(Send(1, PreviewLines.None, graph).Kind == CompiledPreviewKind.Program && Send(2, PreviewLines.None, graph).Kind == CompiledPreviewKind.Playback, "The same effect goes on.");
        Require(Send(3, Both, graph).Kind == CompiledPreviewKind.Program, "A switch sends the effect again.");
        Require(Send(4, Both, graph).Kind == CompiledPreviewKind.Playback, "With lines the effect goes on too.");
        var lower = Changed(graph, (_, node) => Name(node) == "CollidePlane" ? Set(node, "point", "vector3", new[] { 0d, -1, 0 }) : node);
        Require(Send(5, Both, lower).Kind == CompiledPreviewKind.Program, "A shape that is moved takes its outline with it.");
        // A place on a wire is a number outside of the card: it goes to the engine alone, and the matrix of the outline reads the same one.
        var input = Of("CpuParticleInputVector3", graph.Nodes[0]) with { Id = Guid.NewGuid() };
        var wired = Changed(graph, (_, node) => node, stage => stage.Nodes.FirstOrDefault(node => Name(node) == "CollideBox") is { } crate
            ? stage with { Nodes = [.. stage.Nodes, input], Connections = [.. stage.Connections, new(input.Id, crate.Id, "center", null)] } : stage);
        var place = Of("FloatX3", graph.Nodes[0]) with { Id = Guid.NewGuid() };
        var card = wired.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        GraphSnapshot At(double x) => wired with
        {
            Nodes = [.. wired.Nodes, Set(place, "value", "vector3", new[] { x, 1, 0 })], Connections = [.. wired.Connections, new(place.Id, card.Id, CpuParticleSchema.PortId(input.Id), null)]
        };
        Require(Send(6, Both, At(1)).Kind == CompiledPreviewKind.Program && Send(7, Both, At(2)).Kind == CompiledPreviewKind.Scene, "A place on a wire moves particles and outline without a compile.");
    }

    /// <summary>A particle that stands at the origin with a Velocity of 20 m/s up, in a box of 3 m around (0, 1, 0). Its own sprite has no size.</summary>
    private static GraphSnapshot Standing()
    {
        var spawn = new GraphBuilder();
        var born = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(spawn.Add("CpuParticleStageEvent", "Spawn"), born, "signal", "then");
        spawn.Wire(spawn.Add("FloatX3", "Up", ("value", "vector3", new[] { 0d, 20, 0 })), born, "velocity");
        spawn.Wire(spawn.Add("Float", "Life", ("value", "float", 1000d)), born, "life");
        spawn.Wire(spawn.Add("FloatX2", "Size", ("value", "vector2", new[] { 0d, 0 })), born, "size");
        var update = new GraphBuilder();
        var (self, room, output) = (update.Add("CpuParticleAttributesInput", "Particle"), update.Add("CollideBox", "Room", ("center", "vector3", new[] { 0d, 1, 0 }),
            ("halfSize", "vector3", new[] { 1.5, 1.5, 1.5 }), ("inside", "float", 1d)), update.Add("CpuParticleAttributesOutput", "Update output"));
        update.Wire(update.Add("CpuParticleStageEvent", "Update"), output, "signal", "then");
        foreach (var port in new[] { "position", "velocity" }) update.Wire(self, room, port, port);
        update.Wire(room, output, "position", "value");
        update.Wire(room, output, "velocity", "velocity");
        var particle = new GraphBuilder();
        particle.AddChild("ParticleEmission", "Emission", ParticleEmission.Create(Guid.NewGuid(), 0, 1).ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        particle.Add("CpuParticleSpriteDraw", "Sprite");
        var root = new GraphBuilder();
        root.AddChild("CpuParticle", "Standing", particle.Graph, ("capacity", "int", 16));
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    private static SpawnableGroupPackage Compile(GraphSnapshot graph, PreviewLines lines, HashSet<Guid>? hidden = null) =>
        SpawnableGroupPackage.Compile(graph, options: new VfxCompileOptions { Lines = lines, HiddenPreviewNodeIds = hidden });
    private static byte[] Bytes(SpawnableGroupPackage package) => SpawnableGroupPackageBinary.Serialize(package);

    // The programs of the particles, without what draws them.
    private static string Plays(SpawnableGroupPackage package) => Convert.ToBase64String(package.CpuPrograms) + string.Join("\n", Gpu(package).Select(program => program!["delivery"]!["registerKernels"]!.ToJsonString())) +
        package.AutoDestroyWhenIdle + package.DynamicEmissionKeepAlive + package.RootGpuLifetime;

    private static JsonArray Gpu(SpawnableGroupPackage package) => package.RootGpuPrograms.Length == 0 ? [] : JsonNode.Parse(package.RootGpuPrograms)!["programs"]!.AsArray();
    private static JsonArray Cpu(SpawnableGroupPackage package) => package.RootRenderConfiguration.Length == 0 ? [] : JsonNode.Parse(package.RootRenderConfiguration)!["cpuParticles"] as JsonArray ?? [];
    private static int Sprites(SpawnableGroupPackage package) => Cpu(package).Count(draw => draw!["kind"]?.GetValue<string>() != "ribbon") + Gpu(package).Sum(program => program!["delivery"]!["rendererBindings"]!.AsArray().Count);
    private static List<JsonNode> Ribbons(SpawnableGroupPackage package) => [.. Cpu(package).Where(draw => draw!["kind"]?.GetValue<string>() == "ribbon").Select(draw => draw!)];
    private static double[][] Points(JsonNode ribbon) => [.. ribbon["inputs"]!.AsArray().Where(input => input!["id"]!.GetValue<string>().StartsWith("position", StringComparison.Ordinal))
        .Select(input => input!["defaults"]!.AsArray().Select(value => value!.GetValue<double>()).ToArray())];

    private static GraphSnapshot OnGpu(GraphSnapshot graph) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => CpuParticleSchema.IsContainer(node.Kind) ? Set(node, RunsOnSetting.ParameterId, RunsOnSetting.ParameterType, RunsOnSetting.Gpu) : node)]
    };

    // The cards of the Update of the one system.
    private static GraphSnapshot Changed(GraphSnapshot graph, Func<GraphSnapshot, GraphNodeSnapshot, GraphNodeSnapshot> node, Func<GraphSnapshot, GraphSnapshot>? stage = null) => graph with
    {
        Nodes = [.. graph.Nodes.Select(card => !CpuParticleSchema.IsContainer(card.Kind) ? card : card with
        {
            ChildGraph = card.ChildGraph! with
            {
                Nodes = [.. card.ChildGraph.Nodes.Select(item => Name(item) != "CpuParticleUpdate" ? item : item with
                {
                    ChildGraph = (stage ?? (same => same))(item.ChildGraph! with { Nodes = [.. item.ChildGraph.Nodes.Select(inner => node(item.ChildGraph, inner))] })
                })]
            }
        })]
    };

    private static string Name(GraphNodeSnapshot node) => CpuParticleSchema.Name(node.Kind);
    private static GraphNodeSnapshot Set(GraphNodeSnapshot node, string id, string type, object value) =>
        node with { Parameters = [.. (node.Parameters ?? []).Where(item => item.Id != id), new(id, type, JsonSerializer.SerializeToElement(value))] };
    private static GraphNodeSnapshot Of(string type, GraphNodeSnapshot at, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == type);
        return values.Aggregate(new GraphNodeSnapshot(at.Id, definition.Kind, type, at.X, at.Y, definition.PortType, definition.PortCategory), (node, value) => Set(node, value.Id, value.Type, value.Value));
    }

    private static double Square(double value) => value * value;
    private static bool Near(double a, double b) => Math.Abs(a - b) < 1e-4;
    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] bytes, ulong size, out nint graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Destroy(nint graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Evaluate(nint graph, byte[] particles, ulong count, nint custom, ulong customStride, double[] output);
}
