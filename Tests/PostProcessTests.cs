using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #526 (docs/design/post-process.md §2, §3): the Output Properties that the engine's post process reads: their names and types, what the editor
// offers, their values for one camera with the falloffs, and the merge of several effects.
internal static class PostProcessTests
{
    public static void Run()
    {
        Offers();
        Modules();
        Console.WriteLine("Post Process: the names of Modules.json, what the editor offers, their values for a camera and their merge passed.");
    }

    // Add Node has an entry for each name; the Name field offers them, and a name sets the Type.
    private static void Offers()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        GraphNodeSnapshot Saved(GraphNodeViewModel node) => workspace.CreateSnapshot().Nodes.Single(item => item.Id == node.Id);
        var entries = NodeCatalogViewModel.BuildEntries(workspace, null, null);
        var text = LocalizationService.Shared;
        foreach (var property in PostProcessModules.Properties)
        {
            var key = PostProcessModules.LabelKey(property);
            Require(text.Get(key) != key, $"{property.Name} has a name for people.");
            var preset = entries.Single(entry => entry.Preset is { Kind: NamedNodePreset.PostProcess } found && found.Name == property.Name).Preset!;
            Require(NamedNodePreset.Parse(preset.Identifier) == preset, "The entry can be dragged.");
            var made = Saved(workspace.CreatePresetNode(preset));
            Require(made.Kind == GraphNodeKind.OutputProperty && GameIoSchema.Effective(GraphNodeDefinition.Find(made.Kind)!, made.Parameters).InputPorts!.Single() is { } port &&
                (property.ValueType != 7 || port.PortType == "FloatX3"), $"{property.Name} is an Output Property with its Type.");
        }
        Require(NodeCatalogViewModel.GroupEntries(entries, "Radial Blur").SelectMany(group => group.Nodes).Any(entry => entry.Preset?.Name == "PostProcess.RadialBlur.Strength"), "Add Node finds the blur by name.");
        var node = workspace.CreateNode(GraphNodeKind.OutputProperty);
        var field = new NodeParameterEditorViewModel(workspace, node, node.Definition.Parameters.First(parameter => parameter.Id == "name"));
        Require(field.NameOffers.Count == PostProcessModules.Properties.Count, "The Name field offers the names.");
        field.ValueText = "PostProcess.Flash.Color";
        Require(Saved(node).Parameters!.Single(parameter => parameter.Id == "valueType").Value.GetInt32() == 4, "The name sets the Type.");
        field.ValueText = "Flash";
        Require(Saved(node).Parameters!.Single(parameter => parameter.Id == "valueType").Value.GetInt32() == 4, "Another name leaves the Type alone.");
        // A project names the engines it is for: a node that asks for something on the screen needs a renderer that shows it.
        var asks = Saved(workspace.CreatePresetNode(new(NamedNodePreset.PostProcess, "PostProcess.Vignette.Strength")));
        var level = new GraphSnapshot([asks], []);
        Require(RendererNeeds.Of(asks, level, RendererNeedsScope.Of(level)).Contains("postProcess") &&
            !RendererNeeds.Of(Saved(node), level, RendererNeedsScope.Of(level)).Contains("postProcess"), "Only a node that changes the screen needs the post process.");
    }

    // Output Properties with the names of Modules.json, through the package and the C interface.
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
        Expect(() => SpawnableGroupPackage.Compile(Alone(Give("PostProcess.RadialBlur.DepthTest", 0))), "has the Type Bool");
        Expect(() => SpawnableGroupPackage.Compile(Alone(Give("PostProcess.Weight", 0, "InputProperty"))), "name of an Output Property");
        Require(IdleEndHints.Of(new GraphSnapshot([Give("PostProcess.Negative.Strength", 0)], []) { AutoDestroyWhenIdle = true }).All(hint => hint.TextKey != "Root.OnlyValues") &&
            IdleEndHints.Of(new GraphSnapshot([Give("PostProcess.Weight", 0)], []) { AutoDestroyWhenIdle = true }).Any(hint => hint.TextKey == "Root.OnlyValues"),
            "An effect that gives a module a value shows something; one with only a weight does not.");
        Require(PostProcessModules.Find("PostProcess.RadialBlur.Reach") is { Point: true } && !PostProcessModules.Draws(Give("PostProcess.RadialBlur.Reach", 0)) &&
            PostProcessModules.Draws(Give("PostProcess.RadialBlur.Strength", 0)), "How far a blur reaches asks for nothing without its strength.");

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
                // #556: the same blur as a place, with the values that an effect of #526 does not give.
                var points = Export<BlurPoints>("libera_spawnable_host_radial_blur_points");
                var join = Export<MergePoints>("libera_radial_blur_merge_points");
                var places = new BlurPoint[2];
                Check(points(host, Back(10), projection, places, 2, out count));
                var one = places[0];
                Require(count == 1 && Close(one.strength, .25) && Close(one.u, first[0]) && Close(one.v, first[1]) && one.priority == 3 && one.mode == 0, "The place has the strength after the falloff and the centre of the module.");
                Require(one is { reach: 0, falloff: 1, length: .25f, spin: 0, inner: 0, softness: .5f, opacity: 1, depth: 0 }, "Without the new values it is the blur of before.");
                Check(points(host, [-1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, -10, 0, 0, 0, 1], projection, places, 2, out count));
                Require(count == 0, "Behind the camera there is none.");
                Require(points(host, Back(10), projection, places, 0, out count) != 0 && count == 1, "Too small a buffer reports the count.");
                var summary = new float[4];
                var joined = new BlurPoint[3];
                Check(join([one, one with { strength = .75f, opacity = .5f, u = 1 }, one with { mode = 1, priority = 2, strength = 0 }], 3, .5f, joined, 3, out count, summary));
                Require(count == 2 && Close(joined[1].strength, .375) && Close(summary[0], .625) && Close(summary[1], .375) && Close(summary[2], (first[0] + 3) / 4), "The merge applies the weight, and an Override without strength leaves what is above it.");
                Check(join([one with { priority = 1 }, one with { mode = 1, priority = 2, strength = 0 }], 2, 1, joined, 3, out count, summary));
                Require(count == 0 && summary[1] == 0, "What is below it is gone.");
                var row = new float[12];
                Check(Export<BlurRows>("libera_radial_blur_rows")([one with { spin = 1, depth = 7 }], 1, row));
                Require(Close(row[0], one.u) && Close(row[3], .25) && Close(row[8], 7) && Close(row[9], Math.Sin(.25)) && Close(row[10], 1 - Math.Cos(.25)), "A row of the shader has the place and its turn.");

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

    // Engine acceptance: every module at once, one that only its falloff ends, and an effect that asks for nothing.
    public static void WriteFixtures(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute NEW isolated fixture directory.");
        Directory.CreateDirectory(directory);
        void Write(string name, GraphSnapshot graph) => File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        Write("modules", AllModules());
        // How the projects of Tools/FinishedGame were made: graphs of the tests that no sample has.
        Project("ScreenValues", AllModules());
        Project("GpuModels", GpuModelRendererTests.ProceduralSample(out _));
        void Project(string name, GraphSnapshot graph)
        {
            var workspace = new LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel(new LiberaFx.Models.Commands.UndoRedoManager()) { AutoDestroyWhenIdle = false };
            workspace.PasteSnapshot(LiberaFx.Services.Project.EarlierForm.Steps(graph)?.Graph ?? graph, 0, 0);
            using var project = new MemoryStream();
            new LiberaFx.Services.Project.ProjectFileService().SaveAsync(project, workspace).GetAwaiter().GetResult();
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxproj"), project.ToArray());
        }
        // A red flash of .6: all of it at 5 m, half at 10 m, none at 15 m, none when the effect is out of view.
        Write("post-process", Asks([("Flash.Color", (.6, 0d, 0d)), ("FalloffStart", 5d), ("FalloffEnd", 15d), ("FadeOffScreen", true)]));
        Write("post-process-blur", Asks([("RadialBlur.Strength", 1d)]));
        Write("vignette", Asks([("Vignette.Strength", .5)]));
        // #556: every value of a place of the radial blur is an Input Property of the same name, so a test or a picture sets what it needs.
        Write("radial-blur", BlurFromOutside());
        RadialBlurCardFixture.Write(directory);
        Write("nothing", new([Node("Time")], []) { AutoDestroyWhenIdle = false });
    }

    private static GraphSnapshot BlurFromOutside()
    {
        var nodes = new List<GraphNodeSnapshot>();
        var wires = new List<GraphConnectionSnapshot>();
        foreach (var property in PostProcessModules.Properties.Where(item => item.Module == "RadialBlur" && item.Parameter != "Center"))
        {
            object without = property.Parameter switch { "Falloff" or "Opacity" => 1d, "Length" => .25, "Softness" => .5, "DepthTest" => true, "AtScreenCenter" => false, _ => 0d };
            var input = Node("InputProperty", Text("name", property.Parameter),
                new("valueType", GraphNodeDefinition.Find(GraphNodeKind.InputProperty)!.Parameters.First(item => item.Id == "valueType").Type, JsonSerializer.SerializeToElement(property.ValueType)),
                new("initialValue", without is bool ? "bool" : "float", JsonSerializer.SerializeToElement(without)));
            var output = Node("OutputProperty", [.. PostProcessModules.Parameters(property)]);
            nodes.AddRange([input, output]);
            wires.Add(new(input.Id, output.Id, "value", "value"));
        }
        return new GraphSnapshot(nodes.ToArray(), wires.ToArray()) { AutoDestroyWhenIdle = false };
    }

    // #526: radial blur .8 at the effect, chromatic aberration .03, negative .4, vignette .7, flash (.5, .2, .1).
    private static GraphSnapshot AllModules() => Asks([("RadialBlur.Strength", .8), ("ChromaticAberration.Strength", .03), ("Negative.Strength", .4),
        ("Vignette.Strength", .7), ("Flash.Color", (.5, .2, .1))]);

    // One Output Property with a constant for each: a number, a truth value or a colour.
    private static GraphSnapshot Asks(IEnumerable<(string Name, object Value)> values)
    {
        var nodes = new List<GraphNodeSnapshot>();
        var wires = new List<GraphConnectionSnapshot>();
        foreach (var (name, value) in values)
        {
            var output = Node("OutputProperty", [.. PostProcessModules.Parameters(PostProcessModules.Find("PostProcess." + name)!)]);
            GraphNodeSnapshot[] source;
            if (value is ValueTuple<double, double, double> colour)
            {
                source = [Node("ComposeVector4", Number("r", colour.Item1), Number("g", colour.Item2), Number("b", colour.Item3), Number("a", 1)), Node("Vector4ToColor")];
                wires.Add(new(source[0].Id, source[1].Id, "a", "value"));
            }
            else source = [value is bool flag ? Node("Bool", new NodeParameterSnapshot("value", "bool", JsonSerializer.SerializeToElement(flag))) : Node("Float", Number("value", (double)value))];
            nodes.AddRange([.. source, output]);
            wires.Add(new(source[^1].Id, output.Id, "value"));
        }
        return new GraphSnapshot(nodes.ToArray(), wires.ToArray()) { AutoDestroyWhenIdle = false };
    }

    private static bool Close(double value, double expected) => Math.Abs(value - expected) < 1e-4;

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
    [StructLayout(LayoutKind.Sequential)]
    private struct BlurPoint
    {
        public float u, v, reach, strength, length, falloff, inner, softness, spin, opacity, depth;
        public int priority;
        public uint mode;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public uint[] reserved;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int BlurPoints(ulong host, double[] camera, double[] projection,
        [In, Out] BlurPoint[] points, uint capacity, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int MergePoints([In] BlurPoint[] points, uint count, float weight,
        [In, Out] BlurPoint[] merged, uint capacity, out uint mergedCount, [Out] float[] summary);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int BlurRows([In] BlurPoint[] points, uint count, [Out] float[] rows);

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
