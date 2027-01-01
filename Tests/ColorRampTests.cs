using System.Runtime.InteropServices;
using System.Text.Json;
using Avalonia.Controls;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Procedural;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Procedural;
using static ValueLogicTests;

/// <summary>
/// #347 Color Ramp: the colours of Core and of the GPU's operations against the formula, for the three ways between keys, a hard edge and wires;
/// Color over Life without keys is the module it was; and the control shows Start and End as keys and makes one undo step of an edit.
/// </summary>
internal static class ColorRampTests
{
    private static readonly double[] Start = [1, .5, 0, 1], End = [0, 0, 2, .25];
    private static readonly PictureColorKey[][] Rows =
    [
        [],
        [new(.25f, 4, 1, 0, 1)],
        [new(.75f, 0, 1, 0, .5f), new(.25f, 4, 1, 0, 1)], // out of order
        [new(.5f, 1, 1, 1, 1), new(.5f, 0, 0, 0, 1)], // a hard edge
        [new(0, 0, 1, 0, 1), new(1, 1, 1, 0, 1)],
        [.. Enumerable.Range(1, ColorRampLowering.MaximumKeys).Select(index => new PictureColorKey(index / 15f, index % 3, index % 2, index, 1))]
    ];

    public static void Run()
    {
        Numbers();
        Program();
        Module();
        Control();
        Console.WriteLine("PASS Color Ramp: linear, smooth and step on the CPU and the GPU, hard edges, wires, Color over Life and its control");
    }

    private static double Expected(PictureColorKey[] middle, string between, double place, int channel)
    {
        List<(double At, double Value)> keys = [(0, Start[channel]),
            .. middle.OrderBy(key => key.Position).Select(key => ((double)key.Position, (double)(channel switch { 0 => key.Red, 1 => key.Green, 2 => key.Blue, _ => key.Alpha }))), (1, End[channel])];
        place = Math.Clamp(place, 0, 1);
        var last = keys.FindLastIndex(key => key.At <= place);
        if (last == keys.Count - 1) return keys[last].Value;
        var part = (place - keys[last].At) / (keys[last + 1].At - keys[last].At);
        part = between switch { "step" => 0, "smooth" => part * part * (3 - 2 * part), _ => part };
        return keys[last].Value + (keys[last + 1].Value - keys[last].Value) * part;
    }

    private static Guid Ramp(List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges, PictureColorKey[] keys, string between, double place, bool wired, int channel)
    {
        var ramp = Node("ColorRamp", ("between", "string", between), ("position", "float", wired ? 99d : place), ("start", "color", wired ? [9d, 9, 9, 9] : Start), ("end", "color", wired ? [9d, 9, 9, 9] : End));
        ramp = ramp with { Parameters = [.. ramp.Parameters!.Where(parameter => parameter.Id != "keys"), new("keys", ColorKeysParameter.Type, ColorKeysParameter.ToJson(keys))] };
        var (vector, split) = (Node("ColorToVector4"), Node("BreakVector4"));
        nodes.AddRange([ramp, vector, split]);
        edges.AddRange([new(ramp.Id, vector.Id, "a", "value"), new(vector.Id, split.Id, "a")]);
        if (wired)
        {
            var (at, start, end) = (Node("Float", ("value", "float", place)), Node("Color", ("value", "color", Start)), Node("Color", ("value", "color", End)));
            nodes.AddRange([at, start, end]);
            edges.AddRange([new(at.Id, ramp.Id, "position"), new(start.Id, ramp.Id, "start"), new(end.Id, ramp.Id, "end")]);
        }
        return split.Id;
    }

    private static void Numbers()
    {
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path ? path : PreviewNativeLibrary.ResolveLibraryPath());
        var tested = 0;
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var (create, destroy, evaluate) = (Export<GraphCreate>("libera_render_graph_create"), Export<GraphDestroy>("libera_render_graph_destroy"), Export<GraphEvaluate>("libera_render_graph_evaluate"));
            foreach (var keys in Rows)
                foreach (var between in new[] { "linear", "smooth", "step" })
                    foreach (var place in new[] { -1, 0, .1, .25, .41, .499, .5, .7, .9, 1, 3 })
                        foreach (var wired in new[] { false, true })
                            for (var channel = 0; channel < 4; channel++)
                            {
                                var port = "xyzw"[channel].ToString();
                                var wanted = Expected(keys, between, place, channel);
                                var label = $"{keys.Length} keys, {between}, at {place}, {port}{(wired ? ", wires" : "")}";
                                bool Near(double got) => double.IsFinite(got) && Math.Abs(got - wanted) <= 2e-5 * Math.Max(1, Math.Abs(wanted));

                                List<GraphNodeSnapshot> nodes = [];
                                List<GraphConnectionSnapshot> edges = [];
                                var split = Ramp(nodes, edges, keys, between, place, wired, channel);
                                var output = Node("GroupOutputFloat");
                                var group = Node("GraphGroup") with { ChildGraph = new([.. nodes, output], [.. edges, new(split, output.Id, null, port)]) };
                                var program = GpuKernelGroupTests.Expanded(GpuKernelGroupTests.Particle((group, output, output), false, type: GpuType.Float)).Program;
                                var gpu = GpuKernelGroupTests.Evaluate(GpuCompiler.Lower(program).Kernels.Single(kernel => kernel.Id == "update"), [], []);
                                Require(Near(gpu), $"{label}: the GPU gives {gpu}, not {wanted}.");

                                var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == "CpuParticleModelDraw");
                                var graph = RenderGraphSchema.CreateDefault(definition.Kind);
                                var result = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
                                var widen = Node("ScalarToVector3");
                                var compiled = RenderGraphCompilation.Compile(new(Guid.NewGuid(), definition.Kind, "Ramp", 0, 0, definition.PortType, definition.PortCategory, ChildGraph: new([.. graph.Nodes, .. nodes, widen],
                                    [.. graph.Connections.Where(edge => edge.TargetNodeId != result.Id || edge.TargetPortId != "scale"), .. edges, new(split, widen.Id, "a", port), new(widen.Id, result.Id, "scale")])));
                                Require(create(compiled.Binary, (ulong)compiled.Binary.Length, out var handle) == 0, label + " must load.");
                                try
                                {
                                    var made = new double[compiled.Stride];
                                    var particle = new byte[160];
                                    BitConverter.TryWriteBytes(particle.AsSpan(104), 1.0); // life
                                    Require(evaluate(handle, particle, 1, IntPtr.Zero, 0, made) == 0, label + " must run.");
                                    var cpu = made[compiled.Outputs.Single(item => item.Id == "scale").Offset];
                                    Require(Near(cpu), $"{label}: the CPU gives {cpu}, not {wanted}.");
                                }
                                finally { destroy(handle); }
                                tested++;
                            }
        }
        finally { NativeLibrary.Free(library); }
        Console.WriteLine($"{tested} colour channels, CPU and GPU");
    }

    private static void Program()
    {
        GraphSnapshot One(PictureColorKey[] keys, string between = "linear")
        {
            List<GraphNodeSnapshot> nodes = [];
            List<GraphConnectionSnapshot> edges = [];
            Ramp(nodes, edges, keys, between, .5, true, 0);
            return new(nodes, edges);
        }
        var lowered = GraphPolymorphism.Lower(One([]));
        Require(lowered.Nodes.Count(node => node.Kind.Value == "LerpVector4") == 1 && !lowered.Nodes.Any(node => node.Kind.Value is "Divide" or "Subtract" or "ColorRamp"), "Without a key between it is one Lerp.");
        Require(GraphSnapshot.ContentEquals(lowered, GraphPolymorphism.Lower(lowered)), "Nothing is left to lower.");
        void Refused(PictureColorKey[] keys, string between, string words)
        {
            try { GraphPolymorphism.Lower(One(keys, between)); }
            catch (InvalidDataException error) when (error.Message.Contains(words, StringComparison.Ordinal)) { return; }
            throw new InvalidOperationException($"Refused with '{words}': {keys.Length} keys, {between}.");
        }
        Refused([.. Enumerable.Repeat(new PictureColorKey(.5f, 1, 1, 1, 1), 15)], "linear", "14 is the limit");
        Refused([new(1.5f, 1, 1, 1, 1)], "linear", "from 0 to 1");
        Refused([], "round", "no way to go");
    }

    private static void Module()
    {
        var standard = new StandardGroupAssetLibrary();
        var module = standard.Load(CpuParticleModuleLibrary.ColorOverLifeId);
        var ramp = module.Graph.Nodes.Single(node => node.Kind.Value == "ColorRamp");
        var others = module.Graph with { Nodes = [.. module.Graph.Nodes.Where(node => node.Id != ramp.Id)], Connections = [.. module.Graph.Connections.Where(edge => edge.SourceNodeId != ramp.Id && edge.TargetNodeId != ramp.Id)] };
        int Count(GraphSnapshot graph, string kind) => GraphPolymorphism.Lower(graph).Nodes.Count(node => node.Kind.Value == kind);
        Require(Count(module.Graph, "LerpVector4") == Count(others, "LerpVector4") + 1, "Without keys the colours of the module are one Lerp.");
        foreach (var kind in new[] { "Divide", "Subtract", "Step", "Smoothstep" })
            Require(Count(module.Graph, kind) == Count(others, kind), $"Without keys the ramp of the module adds no {kind}.");
    }

    private static void Control()
    {
        foreach (var inModule in new[] { false, true })
        {
            var undo = new UndoRedoManager();
            var workspace = new GraphWorkspaceViewModel(undo);
            GraphNodeViewModel node;
            if (inModule)
            {
                var module = StandardModuleInstance.Create(CpuParticleModuleLibrary.ColorOverLifeId, Guid.NewGuid(), null, 0, 0).Node;
                workspace.InitializeFromSnapshot(new([module], []));
                node = workspace.GetNode(module.Id);
            }
            else node = workspace.CreateNode(Kind("ColorRamp"));
            var label = inModule ? "Color over Life: " : "Color Ramp: ";
            workspace.SelectNode(node);
            var pane = new LiberaFx.ViewModels.Panels.NodePropertiesPaneViewModel(new LiberaFx.ViewModels.Graph.ActiveGraphProvider(workspace));
            NodeParameterEditorViewModel Shown() => pane.Parameters.Single(item => item.IsColorRamp); // Undo makes the node anew, and the pane its settings
            var parameter = Shown();
            var host = new ParameterEditorHost { DataContext = parameter };
            var window = new Window { Content = host, Width = 420, Height = 300 };
            window.Show();
            try
            {
                Avalonia.Threading.Dispatcher.UIThread.RunJobs();
                var view = host.GetVisualDescendants().OfType<ColorRampView>().Single();
                Require(parameter.ColorRamp.Keys.Count == 2 && parameter.ColorRamp.Keys[0].Position == 0 && parameter.ColorRamp.Keys[1].Position == 1, label + "Start and End are keys.");
                var before = parameter.ColorRamp;
                var edited = new ColorRampData([new(0, new(1, 0, 0, 1)), new(.5, new(0, 1, 0, 1)), new(1, new(0, 0, 1, .5))], ColorRampInterpolation.Step);
                parameter.EditColorRamp(edited);
                Require(parameter.ColorRamp.Equals(edited), $"{label}the edit is stored. {parameter.Status}");
                undo.Undo();
                parameter = Shown();
                Require(parameter.ColorRamp.Equals(before), $"{label}one Undo takes all of it back: {string.Join(", ", parameter.ColorRamp.Keys)}, {parameter.ColorRamp.Interpolation}.");
                undo.Redo();
                parameter = Shown();
                Require(parameter.ColorRamp.Equals(edited), label + "Redo.");
                parameter.EditColorRamp(new([.. Enumerable.Range(0, 17).Select(index => new ColorRampKey(index / 16d, new(1, 1, 1, 1)))], ColorRampInterpolation.Linear));
                Require(parameter.ColorRamp.Equals(edited) && parameter.Status.Length > 0, label + "more keys than the limit are refused, with a message.");
            }
            finally { window.Close(); }
        }
    }
}
