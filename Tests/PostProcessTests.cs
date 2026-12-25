using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #112 Post Process Screen (docs/design/post-process.md): the node lowers to two PostProcess Game I/O ports, the
// runtime evaluates its inputs every frame, applies the distance and screen falloffs for one camera and the C ABI
// merges several Screens by priority and mode.
internal static class PostProcessTests
{
    public static void Run()
    {
        var graph = Screens();
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        var ports = package.GameIoPorts.Where(port => port.Kind == GameIoPortKind.PostProcess).ToArray();
        Require(ports.Length == 4 && ports.All(port => port.Width == 16 && port.RuntimeNodeIds?.Count == 4) &&
            ports[0].Name == PostProcessLowering.PortPrefix + "0.values" && ports[1].Name == PostProcessLowering.PortPrefix + "0.control",
            $"Two Screens lower to values and control ports: {string.Join(", ", ports.Select(port => port.Name))}.");
        Expect(() => SpawnableGroupPackage.Compile(new GraphSnapshot([Node("OutputProperty", Text("name", PostProcessLowering.PortPrefix + "x"))], [])),
            "reserved for Post Process");
        var particle = Node("CpuParticle");
        Expect(() => PostProcessLowering.Validate(new GraphSnapshot([particle with { ChildGraph = new GraphSnapshot([Node(PostProcessLowering.KindName)], []) }], [])),
            "top of the Effect Graph");

        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<CreateHost>("libera_spawnable_host_create");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var release = Export<Release>("libera_spawnable_host_release");
            var owner = Export<SetOwner>("libera_spawnable_host_set_owner_matrix");
            var entries = Export<Entries>("libera_spawnable_host_post_process_entries");
            var merge = Export<Merge>("libera_post_process_merge");
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            try
            {
                double[] camera = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
                // #124: (mode, vertical FOV or orthographic height, aspect, near); 90 degrees perspective by default.
                double[] projection = [0, Math.PI / 2, 16 / 9.0, .1];
                Entry[] Read(double[] position)
                {
                    // No node reads the Owner Matrix (NODE_NOT_FOUND), but the host keeps it for the falloffs.
                    var placed = owner(host, [1, 0, 0, position[0], 0, 1, 0, position[1], 0, 0, 1, position[2], 0, 0, 0, 1]);
                    Require(placed is 0 or 8, "The host takes the Owner Matrix: " + placed);
                    Check(advance(host, .5, .5));
                    var items = new Entry[4];
                    Check(entries(host, camera, projection, items, 4, out var count));
                    Require(count == 2, $"Both Screens are read ({count}).");
                    return items[..2];
                }
                // Exactly one axis direction is in front of the camera; there the effect is on screen, at the centre.
                var directions = new[] { new[] { 10d, 0, 0 }, [-10d, 0, 0], [0, 10d, 0], [0, -10d, 0], [0, 0, 10d], [0, 0, -10d] };
                var seen = directions.Select(Read).ToArray();
                var front = Enumerable.Range(0, 6).Where(index => seen[index][0].weight > 0).ToArray();
                Require(front.Length == 1, $"One direction is on screen: {string.Join(", ", seen.Select(item => item[0].weight))}.");
                var screen = seen[front[0]];
                Require(Close(screen[0].values[0], 1) && Close(screen[0].values[8], .5) && Close(screen[0].weight, .5) &&
                    Close(screen[0].values[12], .5) && Close(screen[0].values[13], .5) && screen[0].priority == 2 && screen[0].mode == 0,
                    $"The Screen reads exposure 1, flash = time, weight .5 at 10 of 5…15 and the blur centre on the effect: {Describe(screen[0])}.");
                Require(Close(screen[1].values[6], .5) && Close(screen[1].weight, 1) && screen[1].priority == 1 && screen[1].mode == 1,
                    $"The second Screen is an Override at priority 1: {Describe(screen[1])}.");
                var far = Read(directions[front[0]].Select(value => value * 2).ToArray());
                Require(far[0].weight == 0 && Close(far[1].weight, 1), "Past Falloff End the Screen fades out; without falloff it stays.");

                var block = new float[16];
                Check(merge(screen, 2, block, out var active));
                Require(active == 2 && Close(block[0], .5) && Close(block[6], .5) && Close(block[8], .25),
                    $"Override at priority 1 and the Blend above it add: {string.Join(", ", block)} ({active}).");
                Check(merge([], 0, block, out active));
                Require(active == 0 && block[0] == 0 && Close(block[12], .5), "No Screen gives the neutral block.");
                Require(entries(host, camera, projection, new Entry[1], 1, out var needed) != 0 && needed == 2,
                    "Too small a buffer reports the count.");

                // #124: an orthographic camera (4 units high) keeps an effect 5 units to the side of the view axis off
                // screen at any depth, where the 90 degree perspective still sees it; 1 unit to the side stays on screen.
                var ahead = directions[front[0]];
                var sides = directions.Where(direction => direction.Zip(ahead, (a, b) => a * b).Sum() == 0).ToArray();
                foreach (var side in sides)
                {
                    double[] At(double scale) => ahead.Zip(side, (a, b) => a + b * scale / 10).ToArray();
                    Require(Read(At(5))[0].weight > 0, "The perspective camera sees the effect 5 units to the side.");
                    projection = [1, 4, 16 / 9.0, .1];
                    var outside = Read(At(5))[0].weight;
                    var inside = Read(At(1))[0];
                    projection = [0, Math.PI / 2, 16 / 9.0, .1];
                    Require(outside == 0 && inside.weight > 0, $"Orthographic screen falloff: {outside} at 5, {inside.weight} at 1.");
                    var centre = Math.Abs(inside.values[12] - .5) + Math.Abs(inside.values[13] - .5);
                    Require(centre > .1, "The orthographic blur centre moves with the side offset, not the depth: " + Describe(inside));
                }
                projection = [2, 1, 1, .1];
                Require(entries(host, camera, projection, new Entry[4], 4, out _) != 0, "An invalid projection is rejected.");
            }
            finally { Check(release(host)); }
        }
        finally { NativeLibrary.Free(library); }
        Modules();
        ScreensSwitchedOff();
        Console.WriteLine("Post Process: the names of Modules.json, their values for a camera and their merge; Screen lowering, reserved names, placement, native entries (values, falloffs, blur centre) and merge passed.");
    }

    // #526: Output Properties with the names of Modules.json, through the package and the C interface.
    private static void Modules()
    {
        GraphNodeSnapshot Give(string name, int type, string kind = "OutputProperty") => Node(kind, Text("name", name),
            new NodeParameterSnapshot("valueType", "enum:1e309707-1fa0-4d38-aed9-42d000000001", JsonSerializer.SerializeToElement(type)));
        GraphSnapshot Alone(params GraphNodeSnapshot[] nodes) => new(nodes, []) { AutoDestroyWhenIdle = false };
        foreach (var property in PostProcessModules.Properties)
            Require(SpawnableGroupPackage.Compile(Alone(Give(property.Name, property.ValueType))).GameIoPorts.Single() is
                { Kind: GameIoPortKind.OutputProperty } port && port.Name == property.Name, $"{property.Name} is an ordinary Output Property.");
        Expect(() => SpawnableGroupPackage.Compile(Alone(Give("PostProcess.Blur", 0))), "there is no 'PostProcess.Blur'");
        Expect(() => SpawnableGroupPackage.Compile(Alone(Give("PostProcess.Flash.Color", 0))), "has the Type Color");
        Expect(() => SpawnableGroupPackage.Compile(Alone(Give("PostProcess.RadialBlur.Center", 2))), "has the Type World Position");
        Expect(() => SpawnableGroupPackage.Compile(Alone(Give("PostProcess.Weight", 0, "InputProperty"))), "name of an Output Property");
        Require(IdleEndHints.Of(new GraphSnapshot([Give("PostProcess.Negative.Strength", 0)], []) { AutoDestroyWhenIdle = true }).All(hint => hint.TextKey != "Root.OnlyValues") &&
            IdleEndHints.Of(new GraphSnapshot([Give("PostProcess.Weight", 0)], []) { AutoDestroyWhenIdle = true }).Any(hint => hint.TextKey == "Root.OnlyValues"),
            "An effect that gives a module a value shows something; one with only a weight does not.");

        // Time drives the blur; a fixed place 1 m up; the flash is a color with half its alpha; 5 to 15 m; nothing off screen.
        GraphNodeSnapshot Vector(string kind, string names, params double[] lanes) => Node(kind, lanes.Select((value, lane) => Number(names[lane].ToString(), value)).ToArray());
        var time = Node("Time");
        var (strength, centre, flash) = (Give("PostProcess.RadialBlur.Strength", 0), Give("PostProcess.RadialBlur.Center", 7), Give("PostProcess.Flash.Color", 4));
        var place = Vector("ComposeVector3", "xyz", 3, 0, 0);
        var color = Vector("ComposeVector4", "rgba", 2, 1, 4, .5);
        var tint = Node("Vector4ToColor");
        GraphNodeSnapshot One(string name, double value, List<GraphConnectionSnapshot> wires, List<GraphNodeSnapshot> nodes, int type = 0)
        {
            var (number, output) = (Node("Add", Number("a", value), Number("b", 0)), Give(name, type));
            nodes.AddRange([number, output]);
            wires.Add(new(number.Id, output.Id, "value"));
            return output;
        }
        var nodes = new List<GraphNodeSnapshot> { time, strength, centre, flash, place, color, tint };
        var wires = new List<GraphConnectionSnapshot> { new(time.Id, strength.Id, "value"), new(place.Id, centre.Id, "value", "value"), new(color.Id, tint.Id, "a", "value"), new(tint.Id, flash.Id, "value") };
        One("PostProcess.FalloffStart", 5, wires, nodes);
        One("PostProcess.FalloffEnd", 15, wires, nodes);
        One("PostProcess.Priority", 3, wires, nodes);
        var package = SpawnableGroupPackage.Compile(new GraphSnapshot(nodes.ToArray(), wires.ToArray()) { AutoDestroyWhenIdle = false });

        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var modules = Export<ModuleEntries>("libera_spawnable_host_post_process_modules");
            var merge = Export<MergeModules>("libera_post_process_merge_modules");
            var release = Export<Release>("libera_spawnable_host_release");
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            Check(Export<CreateHost>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            try
            {
                double[] projection = [0, Math.PI / 2, 2, .1];
                var items = new ModuleEntry[6];
                // The camera, its columns Right, Up, Forward and Position: it stands back along its own Forward.
                double[] Back(double distance, double side = 0) => [1, 0, 0, side, 0, 1, 0, 0, 0, 0, 1, -distance, 0, 0, 0, 1];
                Check(modules(host, Back(0), projection, items, 6, out var count));
                Require(count == 0, "Before its first step an effect asks for nothing.");
                Check(Export<Advance>("libera_spawnable_host_advance")(host, .5, .5));
                Check(modules(host, Back(10), projection, items, 6, out count));
                Require(count == 2 && items[0].module == 2 && items[1].module == 6, $"The blur and the flash, by number ({count}).");
                Require(Close(items[0].weight, .5) && items[0].priority == 3 && items[0].mode == 0, $"10 m is half of 5 to 15: {Describe(items[0])}.");
                Require(Close(items[0].values[0], .5), "The strength is the time.");
                Require(Close(items[1].values[0], 1) && Close(items[1].values[1], .5) && Close(items[1].values[2], 2), "A color gives RGB times A: " + Describe(items[1]));
                // The place is in the world: two cameras see it in different places, and an orthographic one by its height.
                var first = items[0].values[1..3];
                Check(modules(host, Back(10, 3), projection, items, 6, out count));
                var second = items[0].values[1..3];
                Check(modules(host, Back(10), [1, 4, 2, .1], items, 6, out count));
                var flat = items[0].values[1..3];
                Require(first.Concat(second).Concat(flat).All(float.IsFinite) && !first.SequenceEqual(second) && !first.SequenceEqual(flat),
                    $"The centre is seen by each camera: {string.Join(",", first)} / {string.Join(",", second)} / {string.Join(",", flat)}.");
                Check(modules(host, Back(40), projection, items, 6, out count));
                Require(count == 2 && items[0].weight == 0, "Behind Falloff End nothing is left.");
                Require(modules(host, Back(10), projection, items, 1, out count) != 0 && count == 2, "Too small a buffer reports the count.");
                Require(modules(host, Back(10), [2, 1, 1, .1], items, 6, out _) != 0, "An invalid projection is refused.");

                Check(modules(host, Back(10), projection, items, 6, out count));
                var merged = new ModuleEntry[6];
                Check(merge(items, count, null, 0, merged, 6, out var on));
                Require(on == 2 && Close(merged[0].values[0], .25) && Close(merged[1].values[2], 1), "The merge applies the weight.");
                Check(merge(items, count, [1, 0, 1, 1, 1, .5f], 6, merged, 6, out on));
                Require(on == 1 && merged[0].module == 6 && Close(merged[0].values[2], .5), "A module that the game turns off is gone; one that it weakens is weaker.");
                Require(merge(items, count, null, 0, merged, 1, out on) != 0 && on == 2, "The merge reports its count too.");
            }
            finally { Check(release(host)); }
        }
        finally { NativeLibrary.Free(library); }
    }

    private static string Describe(ModuleEntry entry) => $"{entry.module}: [{string.Join(", ", entry.values)}] w {entry.weight} p {entry.priority} m {entry.mode}";

    // #391: a Screen has a row in the Quality and LOD table, on or off per quality tier and per Feature Level.
    private static void ScreensSwitchedOff()
    {
        var (low, small, always) = (Node(PostProcessLowering.KindName, Number("bloom", 1)), Node(PostProcessLowering.KindName, Number("bloom", 2)), Node(PostProcessLowering.KindName, Number("bloom", 4)));
        var graph = new GraphSnapshot([low, small, always], []) { AutoDestroyWhenIdle = false };
        var rows = DrawLevelsTree.Build(graph);
        Require(rows.Count == 3 && rows.All(row => row is { Kind: DrawLevelsRowKind.Screen, TiersOnly: true, Children.Count: 0 }) && !DrawLevels.CanStop(low), "Each Screen has a row, without Hide or Stop.");
        Expect(() => DrawLevelsEdits.SetMembership(graph, low.Id, 0, new TierMembership(false, [0])), "has no LOD");
        graph = DrawLevelsEdits.SetTierOn(graph, low.Id, 0, false);
        graph = DrawLevelsEdits.SetFeatureLevelOn(graph, small.Id, 1, false);
        var package = SpawnableGroupPackage.Compile(graph);
        using (var render = JsonDocument.Parse(package.For("Godot").RootRenderConfiguration))
            Require(render.RootElement.GetProperty(DrawLevelsLowering.StopsProperty).GetRawText() ==
                $"[{{\"kind\":\"screen\",\"system\":\"{PostProcessLowering.RowId(low.Id):D}\",\"tiers\":1}},{{\"kind\":\"screen\",\"system\":\"{PostProcessLowering.RowId(small.Id):D}\",\"tiers\":0,\"offAt\":1}}]",
                "The package names the Screens that are off somewhere: " + render.RootElement.GetRawText());

        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Call<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var bytes = SpawnableGroupPackageBinary.Serialize(package.For("Godot"));
            Check(Call<CreateHost>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            try
            {
                // The bloom of each Screen that is left.
                string Bloom(string renderer, byte tier, double time)
                {
                    Check(Call<SetRenderer>("libera_spawnable_host_set_renderer")(host, renderer));
                    Check(Call<SetQuality>("libera_spawnable_host_set_quality")(host, 1, tier, 1, (ulong)(time * 4) + 1));
                    Check(Call<Advance>("libera_spawnable_host_advance")(host, time, .25));
                    var items = new Entry[4];
                    double[] camera = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1], projection = [0, Math.PI / 2, 1, .1];
                    Check(Call<Entries>("libera_spawnable_host_post_process_entries")(host, camera, projection, items, 4, out var count));
                    Require(items.Take((int)count).All(item => item.weight == 1), "What is on has its whole weight.");
                    return string.Join(' ', items.Take((int)count).Select(item => item.values[14]));
                }
                var seen = new[] { Bloom("forwardPlus", 2, 0), Bloom("forwardPlus", 0, .25), Bloom("compatibility", 2, .5), Bloom("compatibility", 0, .75), Bloom("forwardPlus", 4, 1) };
                Require(seen.SequenceEqual(["1 2 4", "2 4", "1 4", "4", "1 2 4"]), "A Screen is there where its tier and its Feature Level are on: " + string.Join(" | ", seen));
            }
            finally { Check(Call<Release>("libera_spawnable_host_release")(host)); }
        }
        finally { NativeLibrary.Free(library); }
    }

    // Engine acceptance (Unreal Libera.Runtime.PostProcess): the same two Screens as post-process.lfxp.
    public static void WriteFixtures(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute NEW isolated fixture directory.");
        Directory.CreateDirectory(directory);
        File.WriteAllBytes(Path.Combine(directory, "post-process.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Screens())));
        // #404: only the bloom of the engine itself, for an engine that has one that LIBERA FX can reach (Unity's URP).
        File.WriteAllBytes(Path.Combine(directory, "post-process-bloom.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
            new GraphSnapshot([Node(PostProcessLowering.KindName, Number("bloom", 2))], []) { AutoDestroyWhenIdle = false })));
        // #387: the same bloom, gone at 15 m from the camera; and an effect without a Screen, which must not touch a camera.
        File.WriteAllBytes(Path.Combine(directory, "post-process-bloom-near.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
            new GraphSnapshot([Node(PostProcessLowering.KindName, Number("bloom", 2), Number("falloffStart", 5), Number("falloffEnd", 15))], []) { AutoDestroyWhenIdle = false })));
        File.WriteAllBytes(Path.Combine(directory, "no-screen.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
            new GraphSnapshot([Node("Time")], []) { AutoDestroyWhenIdle = false })));
        // #404: the whole radial blur and nothing else, its centre where the effect is.
        File.WriteAllBytes(Path.Combine(directory, "post-process-blur.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
            new GraphSnapshot([Node(PostProcessLowering.KindName, Number("radialBlur", 1))], []) { AutoDestroyWhenIdle = false })));
        // #526: every module at once, and for each that a Screen has too, that Screen: an engine must show the same with either.
        void Write(string name, GraphSnapshot graph) => File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        Write("modules", AllModules());
        // How the projects of Tools/FinishedGame were made: graphs of the tests that no sample has.
        Project("ScreenValues", AllModules());
        Project("GpuModels", GpuModelRendererTests.ProceduralSample(out _));
        void Project(string name, GraphSnapshot graph)
        {
            var workspace = new LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel(new LiberaFx.Models.Commands.UndoRedoManager()) { AutoDestroyWhenIdle = false };
            workspace.PasteSnapshot(graph, 0, 0);
            using var project = new MemoryStream();
            new LiberaFx.Services.Project.ProjectFileService().SaveAsync(project, workspace).GetAwaiter().GetResult();
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxproj"), project.ToArray());
        }
        Write("screen-RadialBlur", new([Node(PostProcessLowering.KindName, Number("radialBlur", .8))], []) { AutoDestroyWhenIdle = false });
        Write("screen-ChromaticAberration", new([Node(PostProcessLowering.KindName, Number("aberration", .03))], []) { AutoDestroyWhenIdle = false });
        Write("screen-Vignette", new([Node(PostProcessLowering.KindName, Number("vignette", .7))], []) { AutoDestroyWhenIdle = false });
        Write("screen-Flash", new([Node(PostProcessLowering.KindName, Number("flashR", .5), Number("flashG", .2), Number("flashB", .1))], []) { AutoDestroyWhenIdle = false });
    }

    // #526: radial blur .8 at the effect, chromatic aberration .03, negative .4, vignette .7, flash (.5, .2, .1).
    private static GraphSnapshot AllModules()
    {
        var nodes = new List<GraphNodeSnapshot>();
        var wires = new List<GraphConnectionSnapshot>();
        GraphNodeSnapshot Give(string name)
        {
            var property = PostProcessModules.Find(name)!;
            var output = Node("OutputProperty", Text("name", name),
                new NodeParameterSnapshot("valueType", "enum:1e309707-1fa0-4d38-aed9-42d000000001", JsonSerializer.SerializeToElement(property.ValueType)));
            nodes.Add(output);
            return output;
        }
        foreach (var (name, value) in new[] { ("RadialBlur", .8), ("ChromaticAberration", .03), ("Negative", .4), ("Vignette", .7) })
        {
            var number = Node("Add", Number("a", value), Number("b", 0));
            nodes.Add(number);
            wires.Add(new(number.Id, Give($"PostProcess.{name}.Strength").Id, "value"));
        }
        var (four, tint) = (Node("ComposeVector4", Number("r", .5), Number("g", .2), Number("b", .1), Number("a", 1)), Node("Vector4ToColor"));
        nodes.AddRange([four, tint]);
        wires.AddRange([new(four.Id, tint.Id, "a", "value"), new(tint.Id, Give("PostProcess.Flash.Color").Id, "value")]);
        return new GraphSnapshot(nodes.ToArray(), wires.ToArray()) { AutoDestroyWhenIdle = false };
    }

    // A flash Screen (exposure 1, flash red = time, falloff 5…15 m, fades off screen, priority 2) and an Override
    // vignette .5 at priority 1.
    private static GraphSnapshot Screens()
    {
        var time = Node("Time");
        var flash = Node(PostProcessLowering.KindName, Number("exposure", 1), Number("falloffStart", 5), Number("falloffEnd", 15),
            Flag("screenFalloff", true), Number("priority", 2));
        var cover = Node(PostProcessLowering.KindName, Number("vignette", .5), Number("priority", 1), Number("mode", 1));
        return new GraphSnapshot([time, flash, cover], [new(time.Id, flash.Id, "flashR")]);
    }

    private static bool Close(double value, double expected) => Math.Abs(value - expected) < 1e-4;
    private static string Describe(Entry entry) => $"[{string.Join(", ", entry.values)}] w {entry.weight} p {entry.priority} m {entry.mode}";

    private static void Expect(Action action, string fragment)
    {
        try { action(); }
        catch (Exception error) when (error.Message.Contains(fragment, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"Expected an error containing '{fragment}'.");
    }

    private static GraphNodeSnapshot Node(string kind, params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters);
    }
    private static NodeParameterSnapshot Number(string id, double value) => new(id, "float", JsonSerializer.SerializeToElement(value));
    private static NodeParameterSnapshot Flag(string id, bool value) => new(id, "bool", JsonSerializer.SerializeToElement(value));
    private static NodeParameterSnapshot Text(string id, string value) => new(id, "string", JsonSerializer.SerializeToElement(value));
    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native Post Process operation failed: " + result);

    [StructLayout(LayoutKind.Sequential)]
    private struct ModuleEntry
    {
        public uint module;
        public int priority;
        public uint mode;
        public float weight;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 8)] public float[] values;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ModuleEntries(ulong host, double[] camera, double[] projection,
        [In, Out] ModuleEntry[] entries, uint capacity, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int MergeModules([In] ModuleEntry[] entries, uint count, float[]? weights, uint weightCount,
        [In, Out] ModuleEntry[] merged, uint capacity, out uint mergedCount);

    [StructLayout(LayoutKind.Sequential)]
    private struct Entry
    {
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public float[] values;
        public float weight;
        public int priority;
        public uint mode, reserved;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetOwner(ulong host, double[] values);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetRenderer(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string renderer);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetQuality(ulong host, byte availability, byte tier, byte source, ulong frame);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Entries(ulong host, double[] camera, double[] projection,
        [In, Out] Entry[] entries, uint capacity, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Merge([In] Entry[] entries, uint count, [Out] float[] block, out uint active);
}
