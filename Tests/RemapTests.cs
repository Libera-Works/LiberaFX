using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;
using static ValueLogicTests;

/// <summary>
/// #464 Remap as a node of every graph: the numbers it gives in Core, for a number and for vectors, with the ranges on the card and
/// with wires; a first range without width; nothing of it is left in a program; the GPU takes it; and the picture's Remap
/// is the same card.
/// </summary>
internal static class RemapTests
{
    private static readonly string[] Ranges = ["inLower", "inUpper", "outLower", "outUpper"];

    public static void Run()
    {
        VerifyCard();
        VerifyAuthoring();
        VerifyNumbers();
        VerifyProgram();
        Console.WriteLine("Remap: card, authoring, numbers and vectors on the CPU, wired ranges, a range without width, and the same numbers on the GPU passed.");
    }

    private static void VerifyCard()
    {
        var node = GraphNodeDefinition.Find(new(RemapLowering.Kind))!;
        var picture = GraphNodeDefinition.Find(new("ImageRemap"))!;
        Require(picture.Name == node.Name && picture.DisplayNameKey == node.DisplayNameKey, "The Remap of a picture has the name of the node of the other graphs.");
        foreach (var range in Ranges)
        {
            var (own, other) = (node.Parameters.Single(item => item.Id == range), picture.Parameters.Single(item => item.Id == range));
            Require(own.Name == other.Name && own.DisplayNameKey == other.DisplayNameKey && own.DefaultValue.GetDouble() == other.DefaultValue.GetDouble(), $"{range} is the same value in both.");
        }
        foreach (var place in NodePlaces.DefaultPlaces.Append(NodePlace.GpuRender).Append(NodePlace.GpuSpawn).Append(NodePlace.GpuUpdate))
            Require(node.Places.IsUsable(place), $"Remap is usable in {place}.");
        foreach (var width in (int[])[2, 3, 4])
            Require(GraphPolymorphism.IsHiddenVariant(new($"RemapVector{width}")), "The list of nodes shows one Remap.");
    }

    private static void VerifyAuthoring()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var vector = workspace.CreateNode(Kind("FloatX3"));
        var number = workspace.CreateNode(Kind("Float"));
        var remap = workspace.CreateNode(Kind("Remap"), isPolymorphic: true);
        var add = workspace.CreateNode(Kind("AddVector3"));
        Require(workspace.TryConnectNodes(number, remap, out _, "inUpper") && workspace.TryConnectNodes(vector, remap, out _, "a") &&
            remap.Definition.GetOutputPortType("value") == "FloatX3" && workspace.TryConnectNodes(remap, add, out _, "a", "value"),
            "Remap takes the type of its value and gives the same.");

        // A range is one number: a vector there is refused before anything compiles, and the message names the pin.
        var (wide, other) = (Node("FloatX3"), Node("Remap") with { IsPolymorphic = true });
        try
        {
            VfxProgram.Compile(new([wide, other], [new(wide.Id, other.Id, "inUpper")]));
            throw new InvalidOperationException("A vector is no end of a range.");
        }
        catch (InvalidDataException error) { Require(error.Message.Contains("inUpper", StringComparison.Ordinal), error.Message); }
    }

    private static double Expected(double value, double[] range) =>
        range[1] == range[0] ? range[2] : range[2] + (value - range[0]) / (range[1] - range[0]) * (range[3] - range[2]);

    private static void VerifyNumbers()
    {
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<GraphCreate>("libera_render_graph_create");
            var destroy = Export<GraphDestroy>("libera_render_graph_destroy");
            var evaluate = Export<GraphEvaluate>("libera_render_graph_evaluate");
            double[][] ranges = [[0, 1, 0, 1], [0, 1, 10, 20], [-1, 1, 0, 1], [2, 6, 5, -3], [1, 0, 0, 4], [3, 3, 7, 9]];
            double[][] values = [[.25], [3, -2, .5]];
            foreach (var range in ranges)
                foreach (var value in values)
                    for (var wired = 0; wired < 16; wired++)
                    {
                        var label = $"Remap([{string.Join(", ", value)}], {string.Join(", ", range)}), wires {wired}";
                        var compiled = RenderGraphCompilation.Compile(Renderer("CpuParticleModelDraw", value, range, wired));
                        Require(create(compiled.Binary, (ulong)compiled.Binary.Length, out var graph) == 0, label + " must load.");
                        try
                        {
                            var output = new double[compiled.Stride];
                            var particle = new byte[160];
                            BitConverter.TryWriteBytes(particle.AsSpan(104), 1.0); // life
                            Require(evaluate(graph, particle, 1, IntPtr.Zero, 0, output) == 0, label + " must run.");
                            var at = compiled.Outputs.Single(item => item.Id == "scale").Offset;
                            var gpu = Gpu(value, range, wired);
                            for (var lane = 0; lane < 3; lane++)
                            {
                                var expected = Expected(value[value.Length == 1 ? 0 : lane], range);
                                if (lane == 0)
                                    Require(float.IsFinite(gpu) && Math.Abs(gpu - output[at]) <= 1e-5 * Math.Max(1, Math.Abs(expected)), $"{label}: the GPU gives {gpu}, the CPU {output[at]}.");
                                Require(Math.Abs(output[at + lane] - expected) <= 1e-5 * Math.Max(1, Math.Abs(expected)), $"{label}: number {lane} is {output[at + lane]}, not {expected}.");
                            }
                        }
                        finally { destroy(graph); }
                    }
            foreach (var value in values)
                foreach (var wired in (int[])[0, 15])
                    Require(GpuRenderGraph.Compile(Renderer("GpuParticleModelRenderer", value, ranges[1], wired), new GpuEditorState()).Base64.Length > 0, "A GPU Render Graph takes Remap.");
        }
        finally { NativeLibrary.Free(library); }
    }

    /// <summary>The first number that the same Remap gives in an Update on the GPU, by the operations of Core's shader source.</summary>
    private static float Gpu(double[] value, double[] range, int wired)
    {
        List<GraphNodeSnapshot> nodes = [];
        List<GraphConnectionSnapshot> edges = [];
        var remap = Remap(nodes, edges, value, range, wired);
        var output = Node(value.Length == 1 ? "GroupOutputFloat" : "GroupOutputVector3");
        nodes.Add(output);
        edges.Add(new(remap, output.Id, null, "value"));
        var group = Node("GraphGroup") with { ChildGraph = new(nodes, edges) };
        var program = GpuKernelGroupTests.Expanded(GpuKernelGroupTests.Particle((group, output, output), false, type: value.Length == 1 ? GpuType.Float : GpuType.Float3)).Program;
        return GpuKernelGroupTests.Evaluate(GpuCompiler.Lower(program).Kernels.Single(kernel => kernel.Id == "update"), [], []);
    }

    /// <summary>Adds a Remap of a constant; the ranges whose bit is set in <paramref name="wired"/> come over a wire.</summary>
    private static Guid Remap(List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges, double[] value, double[] range, int wired)
    {
        // A pin with a wire shows that the number on the card does not count there.
        var remap = Node("Remap", [.. Ranges.Select((id, index) => (id, "float", (object)((wired >> index & 1) != 0 ? 99d : range[index])))]) with { IsPolymorphic = true };
        var input = value.Length == 1 ? Node("Float", ("value", "float", value[0])) : Node("FloatX3", ("value", "vector3", value));
        nodes.AddRange([remap, input]);
        edges.Add(new(input.Id, remap.Id, "a"));
        for (var index = 0; index < Ranges.Length; index++)
            if ((wired >> index & 1) != 0)
            {
                var number = Node("Float", ("value", "float", range[index]));
                nodes.Add(number);
                edges.Add(new(number.Id, remap.Id, Ranges[index]));
            }
        return remap.Id;
    }

    private static GraphNodeSnapshot Renderer(string type, double[] value, double[] range, int wired)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == type);
        var graph = RenderGraphSchema.CreateDefault(definition.Kind);
        var result = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        List<GraphNodeSnapshot> nodes = [.. graph.Nodes];
        var edges = graph.Connections.Where(edge => edge.TargetNodeId != result.Id || edge.TargetPortId != "scale").ToList();
        var remap = Remap(nodes, edges, value, range, wired);
        if (value.Length == 1)
        {
            var widen = Node("ScalarToVector3");
            nodes.Add(widen);
            edges.AddRange([new(remap, widen.Id, "a", "value"), new(widen.Id, result.Id, "scale")]);
        }
        else edges.Add(new(remap, result.Id, "scale", "value"));
        return new(Guid.NewGuid(), definition.Kind, "Remap", 0, 0, definition.PortType, definition.PortCategory, ChildGraph: new(nodes, edges));
    }

    private static void VerifyProgram()
    {
        var time = Node("Time");
        var remap = Node("Remap", ("inUpper", "float", 2d)) with { IsPolymorphic = true };
        var graph = new GraphSnapshot([time, remap], [new(time.Id, remap.Id, "a")]);
        var lowered = GraphPolymorphism.Lower(graph);
        Require(lowered.Nodes.Select(node => node.Kind.Value).Order(StringComparer.Ordinal).SequenceEqual(["Add", "Divide", "Multiply", "Subtract", "Time"]),
            "Remap is four ordinary nodes: " + string.Join(", ", lowered.Nodes.Select(node => node.Kind.Value)));
        Require(GraphSnapshot.ContentEquals(lowered, GraphPolymorphism.Lower(graph)) && GraphSnapshot.ContentEquals(lowered, GraphPolymorphism.Lower(lowered)),
            "The lowering gives the same each time, and nothing more the second time.");
        Require(VfxProgram.Compile(graph).TypedInstructions.Any(item => item.NodeId == remap.Id), "The value of Remap keeps the node's id.");
        // A typed Remap without a wire takes the vector on its card.
        var typed = Node("RemapVector2", ("a", "vector2", new[] { 1.0, 2.0 }), ("outUpper", "float", 5d));
        GraphValidator.Validate(GraphPolymorphism.Lower(new GraphSnapshot([typed], [])));
    }
}
