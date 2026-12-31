using System.Runtime.InteropServices;
using Avalonia;
using Avalonia.Controls;
using Avalonia.LogicalTree;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.Views.Gpu;
using LiberaFx.Views.Graph;
using static ValueLogicTests;

/// <summary>
/// #359 Select (docs/design/value-logic.md): the type follows the first wire, on every number in and out of range both
/// settings choose the same input on the CPU (Core's Render Graph over the C ABI) and in a GPU kernel, and an input that is
/// not chosen is ignored, also when its number is wrong.
/// </summary>
internal static class SelectNodeTests
{
    private static readonly double[] Choosers = [-3, -1, -0.5, 0, 0.9, 1, 1.9, 2, 3, 4, 7.5];

    public static void Run()
    {
        VerifyAuthoring();
        VerifyKernelAuthoring();
        VerifyKernelInspector();
        VerifyValues();
        VerifyKernelText();
        VerifyWaitingInstructions();
        Console.WriteLine("Select: types from the first wire, numbers in and out of range on CPU and GPU, every type, and inputs that are not chosen passed.");
    }

    private static void VerifyAuthoring()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        GraphNodeViewModel Add(string kind) => workspace.CreateNode(Kind(kind));
        string Pins(GraphNodeViewModel node) => string.Join(" ", node.InputPorts.Select(port => $"{port.Name}:{node.Definition.GetInputPortType(port.Id)}"));
        var (select, vector, number, truth, color) = (Add("Select"), Add("FloatX3"), Add("Float"), Add("Bool"), Add("Color"));
        Require(Pins(select) == "Choose:Float 0:Float 1:Float" && select.InlineParameters.Select(item => item.Id).SequenceEqual(["index", "outOfRange", "in0", "in1"]),
            $"A new Select is a Float with two inputs and a number on each: {Pins(select)} / {string.Join(" ", select.InlineParameters.Select(item => item.Id))}");
        Require(!workspace.CanConnectNodes(vector, select, out _, "index"), "A Vector does not choose.");
        Require(workspace.TryConnectNodes(vector, select, out var error, "in1"), "The first wire is a Vector: " + error);
        Require(Pins(select) == "Choose:Float 0:FloatX3 1:FloatX3" && select.Definition.GetOutputPortType("value") == "FloatX3", "The Vector decides all inputs and the output: " + Pins(select));
        Require(!workspace.CanConnectNodes(color, select, out _, "in0") && !workspace.CanConnectNodes(truth, select, out _, "in0"), "Another type is refused while the wire is dragged.");
        Require(workspace.CanConnectNodes(color, select, out _, "in1", replaceExisting: true), "The only wire may be replaced by one of another type.");
        Require(workspace.TryConnectNodes(truth, select, out _, "index") && Pins(select) == "Choose:Bool False:FloatX3 True:FloatX3", "A Bool names the inputs False and True: " + Pins(select));
        workspace.DisconnectConnection(workspace.Connections.Single(edge => edge.Source == vector));
        Require(select.Definition.PortType == "Float", "Without a wire on an input the Select is a Float again.");
        var transform = Add("TransformPoint");
        var matrix = Add("Transform");
        Require(workspace.TryConnectNodes(matrix, select, out error, "in0", "value") && workspace.TryConnectNodes(select, transform, out error, "matrix", "value"), "A Matrix passes through: " + error);
        Require(!select.InlineParameters.Any(item => item.Id == "in1"), "A Matrix has no number on its pin.");
        VerifyPointSetWires();
        var after = Add("AddVector3");
        var second = Add("Select");
        Require(workspace.TryConnectNodes(second, after, out error, "a", "value") && second.Definition.PortType == "FloatX3", "Without inputs the output's wire decides: " + error);
        Require(!workspace.CanConnectNodes(color, second, out _, "in0") && workspace.CanConnectNodes(vector, second, out _, "in0"), "Then an input takes that type only.");
        for (var count = 3; count <= 16; count++) second.AddDynamicInputCommand.Execute(null);
        Require(second.InputPorts.Count == 17 && !second.CanAddDynamicInput, "\"+\" adds inputs up to 16.");
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, workspace).GetAwaiter().GetResult();
        stream.Position = 0;
        Require(SavedGraph.Same(workspace.CreateSnapshot(), ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph), "A Select survives save and load.");
        var definition = GraphNodeDefinition.Find(new("Select"))!;
        foreach (var word in new[] { "select", "if", "switch" })
            Require(definition.Keywords.Contains(word) && GpuNodeCards.SearchTerms(GpuOp.Choose).Contains(word), $"The search finds Select by '{word}'.");
        Require(GpuNodeCards.Name(GpuOp.Choose) == "Select" && GpuNodeCards.InputName(GpuOp.Choose, 0) == "Choose" && GpuNodeCards.InputName(GpuOp.Choose, 1) == "0" &&
            GpuNodeCards.InputName(GpuOp.Choose, 2, true) == "True" && GpuOperationRegistry.Operations[GpuOp.Choose].MaxInputs == 17, "A kernel has the same card.");
    }

    private static GraphWorkspaceViewModel UpdateStage()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var system = workspace.CreateNode(Kind("CpuParticle"));
        Require(workspace.EnterGraph(system) && workspace.EnterGraph(workspace.Nodes.Single(node => node.Definition.TypeName == "CpuParticleUpdate")), "The Update stage opens.");
        return workspace;
    }

    private static void VerifyPointSetWires()
    {
        var workspace = UpdateStage();
        GraphNodeViewModel Add(string kind) => workspace.CreateNode(Kind(kind));
        string Pins(GraphNodeViewModel node) => string.Join(" ", node.InputPorts.Select(port => $"{port.Name}:{node.Definition.GetInputPortType(port.Id)}"));
        var (vector, number) = (Add("FloatX3"), Add("Float"));
        var (shape, chooser, sample, info) = (Add("PointSet"), Add("Select"), Add("PointSetCurveSample"), Add("PointSetInfo"));
        Require(workspace.TryConnectNodes(shape, chooser, out var error, "in0", "value") && Pins(chooser) == "Choose:Float 0:PointSet 1:PointSet" &&
            !chooser.InlineParameters.Any(item => item.Id == "in1"), "A Point Set makes a Select of Point Sets, without numbers: " + error);
        Require(workspace.TryConnectNodes(chooser, sample, out error, "pointSet", "value") && workspace.TryConnectNodes(shape, info, out error, "pointSet", "value"),
            "A reader takes a Point Set from a Select or from a card: " + error);
        Require(!workspace.CanConnectNodes(vector, chooser, out _, "in1") && !workspace.CanConnectNodes(number, info, out _, "pointSet", replaceExisting: true),
            "A number or a Vector is not a Point Set.");
    }

    private static void VerifyKernelAuthoring()
    {
        var kernel = new KernelGraph { Id = "k", Stage = KernelStage.Update, Nodes = [] };
        var select = new GpuNode { Id = "s", Op = GpuOp.Choose, Type = GpuType.Float, Inputs = ["", "", ""], InputDefaults = [[1], [2], [3]] };
        kernel.Nodes.Add(select);
        Require(GpuSelect.TypeOf(kernel, select, 1, GpuType.Float3) == GpuType.Float3 && GpuSelect.TypeOf(kernel, select, 0, GpuType.Bool) == GpuType.Float,
            "The first wire on an input decides the type of a kernel's Select, the chooser does not.");
        var vector = GpuSelect.WithType(select with { Inputs = ["", "v", ""] }, GpuType.Float3);
        Require(vector.InputDefaults![2].SequenceEqual([3d, 3, 3]) && vector.InputDefaults[0].SequenceEqual([1d]), "The numbers on the pins go to every component.");
        kernel.Nodes[0] = vector;
        Require(GpuSelect.TypeOf(kernel, vector, 1, null) == GpuType.Float && GpuSelect.TypeOf(kernel, vector, 2, GpuType.Float) == GpuType.Float3,
            "The last wire gone, it is a Float again; a second wire does not change the type.");
    }

    // The Inspector of a kernel changes Out of range at once.
    private static void VerifyKernelInspector()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var particle = GpuParticleEditorService.Create(graph);
        GpuParticleEditorService.Apply(graph, particle.Id, [new GpuEdit { Action = "add", KernelId = "update",
            Node = new GpuNode { Id = "select", Op = GpuOp.Choose, Type = GpuType.Float, Inputs = ["", "", ""] } }]);
        var view = new GpuWorkspaceView();
        var inspector = view.FindControl<ScrollViewer>("GpuInspectorHost")!;
        var layout = new Grid { ColumnDefinitions = new ColumnDefinitions("*,420") };
        layout.Children.Add(view);
        Grid.SetColumn(inspector, 1);
        layout.Children.Add(inspector);
        var window = new Window { Width = 1200, Height = 900, Content = layout, ShowActivated = false };
        window.Show();
        try
        {
            view.Open(graph, particle.Id);
            Dispatcher.UIThread.RunJobs();
            view.Workspace!.EnterKernel("update");
            Dispatcher.UIThread.RunJobs();
            typeof(GpuWorkspaceView).GetMethod("SelectVisualNode", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!.Invoke(view, ["select", false]);
            Dispatcher.UIThread.RunJobs();
            inspector.GetLogicalDescendants().OfType<ComboBox>().Single(item => item.Name == "GpuSelectRange").SelectedIndex = 1;
            Dispatcher.UIThread.RunJobs();
            var select = GpuParticleEditorService.ReadProgram(graph.CreateSnapshot().Nodes.Single(item => item.Id == particle.Id)).Kernels
                .Single(kernel => kernel.Id == "update").Nodes.Single(item => item.Id == "select");
            Require(select.ComponentIndex == 1, "Wrap Around in the Inspector changes the node.");
        }
        finally
        {
            view.CloseWorkspace();
            window.Close();
        }
    }

    // What the author expects: the number rounded down, then stopped at the ends or wrapped.
    private static int Chosen(double number, int count, bool wrap)
    {
        var index = (int)Math.Floor(number);
        return wrap ? (index % count + count) % count : Math.Clamp(index, 0, count - 1);
    }

    private static void VerifyValues()
    {
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            foreach (var wrap in new[] { false, true })
                for (var count = 2; count <= 4; count++)
                    foreach (var number in Choosers)
                    {
                        var expected = Chosen(number, count, wrap);
                        var label = $"Select({number}) of {count}{(wrap ? ", wrapped" : "")}";
                        foreach (var type in new[] { "FloatX3", "Color", "Bool", "Matrix" })
                        {
                            // Input i is the number i + 2; a Bool is True for the odd inputs only.
                            var want = type == "Bool" ? expected % 2 : expected + 2;
                            var cpu = Evaluate(library, Renderer("CpuParticleModelDraw", type, count, number, wrap));
                            Require(cpu == want, $"CPU {label} of {type} is {cpu}, not {want}.");
                        }
                        var gpu = Kernel($"@Rotation = choose({(wrap ? "\"wrap\", " : "")}{Text(number)}, {string.Join(", ", Enumerable.Range(2, count).Select(value => value + ".0"))});");
                        Require(gpu == expected + 2, $"GPU kernel {label} is {gpu}, not {expected + 2}.");
                    }
            foreach (var type in new[] { "Float", "FloatX2", "FloatX3", "FloatX4", "Color", "Bool", "Matrix" })
                Require(GpuRenderGraph.Compile(Renderer("GpuParticleModelRenderer", type, 3, 1, true), new GpuEditorState()).Base64.Length > 0, "GPU Render Graph: " + type);
            foreach (var truth in new[] { false, true })
                Require(Kernel($"@Rotation = choose({(truth ? "greaterthan(2.0, 1.0)" : "greaterthan(1.0, 2.0)")}, 5.0, 6.0);") == (truth ? 6 : 5), "A Bool chooses in a kernel.");
            VerifyNotChosen(library);
            VerifyEveryPlace(library);
        }
        finally { NativeLibrary.Free(library); }
    }

    private static string Text(double number) => (number < 0 ? "-" : "") + Math.Abs(number).ToString("0.0", System.Globalization.CultureInfo.InvariantCulture);

    // 1 / 0 on an input that is not chosen is ignored; chosen, it is 0 (#581), as without a Select.
    private static void VerifyNotChosen(IntPtr library)
    {
        foreach (var nested in new[] { false, true })
            foreach (var chosen in new[] { false, true })
            {
                var (graph, result) = ModelDraw("CpuParticleModelDraw", out var definition);
                var one = Node("Float", ("value", "float", 1d));
                var zero = Node("Float", ("value", "float", 0d));
                var divide = Node("Divide");
                var root = Node("Add", ("b", "float", 1d));
                var select = Node("Select", ("index", "float", chosen ? 1d : 0d), ("in0", "float", 7d));
                var inner = Node("Select", ("index", "float", 1d));
                var widen = Node("ScalarToVector3");
                List<GraphNodeSnapshot> nodes = [.. graph.Nodes, one, zero, divide, root, select, widen];
                List<GraphConnectionSnapshot> edges = [.. graph.Connections, new(one.Id, divide.Id, "a"), new(zero.Id, divide.Id, "b"), new(divide.Id, root.Id, "a"),
                    new(select.Id, widen.Id, "a", "value"), new(widen.Id, result, "scale")];
                if (nested) { nodes.Add(inner); edges.AddRange([new(root.Id, inner.Id, "in1"), new(inner.Id, select.Id, "in1", "value")]); }
                else edges.Add(new(root.Id, select.Id, "in1"));
                var value = Evaluate(library, new(Guid.NewGuid(), definition.Kind, "Select", 0, 0, definition.PortType, definition.PortCategory, ChildGraph: new(nodes, edges)));
                Require(value == (chosen ? 1 : 7), $"1 / 0 behind an input that is {(chosen ? "" : "not ")}chosen: {value}{(nested ? " (nested)" : "")}");
            }
    }

    // The wrong number at each input in turn, with each input chosen, for a Select of 3 and of 16 inputs and a Select in a
    // Select: 0 where the wrong input is the chosen one (#581), and its number elsewhere. (More than two inputs are a chain of operations.)
    private static void VerifyEveryPlace(IntPtr library)
    {
        foreach (var type in new[] { "Float", "FloatX3", "Bool", "Matrix" })
            foreach (var count in new[] { 3, 16 })
                for (var wrong = 0; wrong < count; wrong++)
                    for (var chosen = 0; chosen < count; chosen++)
                    {
                        var want = type == "Bool" ? chosen % 2 : chosen + 2;
                        var value = Evaluate(library, Renderer("CpuParticleModelDraw", type, count, chosen, false, wrong));
                        Require(value == (chosen == wrong ? type == "Bool" ? 1 : 0 : want), $"Select of {count} {type}, input {wrong} is 1 / 0, input {chosen} is chosen: {value}");
                        if (count == 16) continue;
                        // The same Select as input 1 of another one with three inputs.
                        for (var outer = 0; outer < 3; outer++)
                        {
                            value = Evaluate(library, Renderer("CpuParticleModelDraw", type, count, chosen, false, wrong, outer));
                            want = outer == 1 ? type == "Bool" ? chosen % 2 : chosen + 2 : 0;
                            Require(value == (outer == 1 && chosen == wrong ? type == "Bool" ? 1 : 0 : want),
                                $"Select in Select ({type}), outer input {outer}, inner input {wrong} is 1 / 0 and {chosen} is chosen: {value}");
                        }
                    }
    }

    private static (GraphSnapshot Graph, Guid Result) ModelDraw(string type, out GraphNodeDefinition definition)
    {
        definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == type);
        var graph = RenderGraphSchema.CreateDefault(definition.Kind);
        var result = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind).Id;
        return (graph with { Connections = graph.Connections.Where(edge => edge.TargetNodeId != result || edge.TargetPortId != "scale").ToArray() }, result);
    }

    // The Render Graph of a model whose Scale is the chosen input. Input `wrong` comes from 1 / 0; with `outer`, the Select is
    // input 1 of another one that chooses `outer` (its other inputs are 0, a Matrix 0 by its Scale).
    private static GraphNodeSnapshot Renderer(string renderer, string type, int count, double chooser, bool wrap, int wrong = -1, int? outer = null)
    {
        var (graph, result) = ModelDraw(renderer, out var definition);
        List<GraphNodeSnapshot> nodes = [.. graph.Nodes];
        List<GraphConnectionSnapshot> edges = [.. graph.Connections];
        GraphNodeSnapshot Add(string kind, params (string, string, object)[] parameters)
        {
            nodes.Add(Node(kind, parameters));
            return nodes[^1];
        }
        var number = Add("Float", ("value", "float", chooser));
        var select = Add("Select", ("inputCount", "int", count), ("outOfRange", "enum:e9778c40-209b-4ce8-918d-35c000000120", wrap ? 1 : 0));
        edges.Add(new(number.Id, select.Id, "index"));
        GraphNodeSnapshot Wrong()
        {
            var division = Add("Divide", ("b", "float", 0d));
            edges.Add(new(Add("Float", ("value", "float", 1d)).Id, division.Id, "a"));
            if (type == "Float") return division;
            var use = type == "Bool" ? Add("Select") : Add("ScalarToVector3");
            edges.Add(new(division.Id, use.Id, type == "Bool" ? "index" : "a"));
            if (type == "Bool") edges.Add(new(Add("Bool", ("value", "bool", true)).Id, use.Id, "in0"));
            if (type != "Matrix") return use;
            var transform = Add("Transform");
            edges.Add(new(use.Id, transform.Id, "scale"));
            return transform;
        }
        for (var input = 0; input < count; input++)
        {
            double value = input + 2;
            var source = input == wrong ? Wrong() : type switch
            {
                "Float" => Add("Float", ("value", "float", value)),
                "FloatX2" => Add("FloatX2", ("value", "vector2", new[] { value, value })),
                "FloatX3" => Add("FloatX3", ("value", "vector3", new[] { value, value, value })),
                "FloatX4" => Add("FloatX4", ("value", "vector4", new[] { value, value, value, value })),
                "Color" => Add("Color", ("value", "color", new[] { value, value, value, 1 })),
                "Bool" => Add("Bool", ("value", "bool", input % 2 == 1)),
                _ when definition.TypeName.StartsWith("Gpu", StringComparison.Ordinal) => Add("RenderView"), // a GPU Render Graph has no Transform
                _ => Add("Transform", ("scale", "vector3", new[] { value, value, value }))
            };
            edges.Add(new(source.Id, select.Id, $"in{input}", type != "Matrix" ? source.Kind.Value == "Select" ? "value" : null : source.Kind.Value == "RenderView" ? "matrix" : "value"));
        }
        if (outer is { } outside)
        {
            var second = Add("Select", ("inputCount", "int", 3), ("index", "float", (double)outside));
            edges.Add(new(select.Id, second.Id, "in1", "value"));
            if (type == "Matrix")
                foreach (var pin in new[] { "in0", "in2" }) edges.Add(new(Add("Transform", ("scale", "vector3", new[] { 0d, 0, 0 })).Id, second.Id, pin, "value"));
            select = second;
        }
        string[] path = type switch
        {
            "Float" => ["ScalarToVector3"], "FloatX2" => ["Vector2ToVector3"], "FloatX3" => [], "FloatX4" => ["Vector4ToVector3"],
            "Color" => ["ColorToVector4", "Vector4ToVector3"], "Bool" => ["BoolToFloat", "ScalarToVector3"], _ => ["TransformPoint"]
        };
        var (last, port) = (select.Id, (string?)"value");
        foreach (var kind in path)
        {
            var next = kind == "TransformPoint" ? Add(kind, ("point", "vector3", new[] { 1d, 1, 1 })) : Add(kind);
            edges.Add(new(last, next.Id, kind == "TransformPoint" ? "matrix" : "a", port));
            (last, port) = (next.Id, next.Kind.Value == "TransformPoint" ? "value" : null);
        }
        edges.Add(new(last, result, "scale", port));
        return new(Guid.NewGuid(), definition.Kind, "Select", 0, 0, definition.PortType, definition.PortCategory, ChildGraph: new(nodes, edges));
    }

    /// <summary>The Scale of one particle, or NaN when the evaluation stops with an error. The first of two particles goes through the batch as well.</summary>
    private static double Evaluate(IntPtr library, GraphNodeSnapshot renderer)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var compiled = RenderGraphCompilation.Compile(renderer);
        Require(Export<GraphCreate>("libera_render_graph_create")(compiled.Binary, (ulong)compiled.Binary.Length, out var graph) == 0, "The Render Graph must load.");
        try
        {
            var values = new double[compiled.Stride * 2];
            var particles = new byte[320];
            BitConverter.TryWriteBytes(particles.AsSpan(104), 1.0); // life
            BitConverter.TryWriteBytes(particles.AsSpan(264), 1.0);
            if (Export<GraphEvaluate>("libera_render_graph_evaluate")(graph, particles, 2, IntPtr.Zero, 0, values) != 0) return double.NaN;
            var offset = compiled.Outputs.Single(item => item.Id == "scale").Offset;
            Require(values[offset] == values[offset + compiled.Stride], "Both particles have the same value.");
            return values[offset];
        }
        finally { Export<GraphDestroy>("libera_render_graph_destroy")(graph); }
    }

    /// <summary>What a kernel writes to Rotation, lowered as for the interpreters: no Choose is left.</summary>
    private static float Kernel(string text)
    {
        var kernel = GpuDsl.Compile(text, "k", KernelStage.Update);
        var sample = GpuSamples.CreateEmitter();
        var program = sample with { Kernels = [.. sample.Kernels.Select(item => item.Stage == KernelStage.Update ? kernel with { Id = item.Id } : item)] };
        GpuCompiler.Compile(program);
        var lowered = GpuCompiler.Lower(program).Kernels.Single(item => item.Stage == KernelStage.Update);
        var byId = lowered.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        float Value(string id)
        {
            var node = byId[id];
            float In(int input) => Value(node.Inputs[input]);
            return node.Op switch
            {
                GpuOp.Constant => (float)node.Value[0],
                GpuOp.Select => In(0) != 0 ? In(1) : In(2),
                GpuOp.LessThan => In(0) < In(1) ? 1 : 0,
                GpuOp.GreaterThan => In(0) > In(1) ? 1 : 0,
                GpuOp.Sub => In(0) - In(1),
                GpuOp.Mul => In(0) * In(1),
                GpuOp.Div => In(0) / In(1),
                GpuOp.Floor => MathF.Floor(In(0)),
                _ => throw new InvalidOperationException($"A Select left the operator {node.Op}.")
            };
        }
        return Value(lowered.Writes.Single(write => write.Attribute == "Rotation").Value);
    }

    private static void VerifyKernelText()
    {
        foreach (var source in new[] { "@Rotation = choose(\"wrap\", @Age, 1.0, 2.0, 3.0);", "@Rotation = choose(greaterthan(@Age, 1.0), 1.0, 2.0);", "@Velocity = choose(@Age, @Velocity, float3(1.0, 2.0, 3.0));",
            // A kernel chooses a shape by choosing between the places it picks on each.
            "@Position = pointSetRead(\"Position\", choose(@Age, pointSetSample(\"A:curve\", 0.5), pointSetSample(\"B:curve\", 0.5)));" })
        {
            var text = GpuDsl.Emit(GpuDsl.Compile(source, "k", KernelStage.Update)).Text;
            Require(text.Contains("choose(") && text.Contains("\"wrap\"") == source.Contains("\"wrap\"") && GpuDsl.Emit(GpuDsl.Compile(text, "k", KernelStage.Update)).Text == text, "The text of a Select reads back: " + text);
        }
        try
        {
            GpuDsl.Compile("@Rotation = choose(@Velocity, 1.0, 2.0);", "k", KernelStage.Update);
            throw new InvalidOperationException("A vector does not choose.");
        }
        catch (GpuValidationException) { }
    }

    // Only what nothing but a Select reads may wait for the choice.
    private static void VerifyWaitingInstructions()
    {
        var (a, divide, shared, select, add) = (Node("Float"), Node("Divide"), Node("Divide"), Node("Select"), Node("Add"));
        // Without the step that settles a choice made by a number (FixedChoiceLowering, #360).
        var bytes = VfxProgram.CompileForPackage(new([a, divide, shared, select, add], [new(a.Id, divide.Id, "a"), new(a.Id, shared.Id, "a"), new(divide.Id, select.Id, "in0"),
            new(shared.Id, select.Id, "in1"), new(shared.Id, add.Id, "a"), new(select.Id, add.Id, "b", "value")])).ToBinary();
        var code = System.Text.Encoding.ASCII.GetString(bytes).IndexOf("CODE", StringComparison.Ordinal);
        var length = BitConverter.ToInt32(bytes, code + 4);
        var waiting = 0;
        for (var at = code + 8; at < code + 8 + length; at += 4 + bytes[at + 3] * 4) waiting += bytes[at + 2] & 1;
        Require(waiting == 1, $"One division feeds only the Select, {waiting} instructions wait.");
    }

    private static void CapturePointSets(string path)
    {
        var graph = UpdateStage();
        foreach (var node in graph.Nodes.ToArray()) graph.DeleteNode(node);
        GraphNodeViewModel Add(string kind, double x, double y) { var node = graph.CreateNode(Kind(kind), x, y); node.IsDetailsExpanded = true; return node; }
        var (one, two, select, sample) = (Add("PointSet", 30, 60), Add("PointSet", 30, 280), Add("Select", 420, 60), Add("PointSetCurveSample", 820, 60));
        Require(graph.TryConnectNodes(one, select, out var error, "in0", "value") && graph.TryConnectNodes(two, select, out error, "in1", "value") &&
            graph.TryConnectNodes(select, sample, out error, "pointSet", "value"), error ?? "");
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Content = view, Width = 1300, Height = 560, ShowActivated = false };
        window.Show();
        try
        {
            for (var turn = 0; turn < 20; turn++) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(20); }
            using var bitmap = new RenderTargetBitmap(new PixelSize(1300, 560));
            bitmap.Render(view);
            bitmap.Save(path, PngBitmapEncoderOptions.Default);
        }
        finally { window.Close(); }
    }

    /// <summary>--select-node &lt;directory&gt;: a picture of the card, chosen by a number and by a Bool, in English and Japanese.</summary>
    public static void Capture(string directory)
    {
        Directory.CreateDirectory(directory);
        var appearance = new ThemeSettingsService();
        appearance.Apply(appearance.Current with { ColorScheme = "Dark" });
        var text = LocalizationService.Shared;
        var (language, nodes) = (text.SelectedLanguage, text.SelectedNodeLanguage);
        try
        {
            foreach (var id in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == id);
                var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
                var vector = graph.CreateNode(Kind("FloatX3"), 30, 60);
                var byNumber = graph.CreateNode(Kind("Select"), 460, 60);
                byNumber.AddDynamicInputCommand.Execute(null);
                byNumber.IsDetailsExpanded = true;
                Require(graph.TryConnectNodes(vector, byNumber, out var error, "in1"), "The vector goes on a value: " + error);
                var compare = graph.CreateNode(Kind("Compare"), 830, 60);
                var byBool = graph.CreateNode(Kind("Select"), 1160, 60);
                Require(graph.TryConnectNodes(compare, byBool, out error, "index", "condition"), "The Bool chooses: " + error);
                var view = new GraphEditorView { DataContext = graph };
                var window = new Window { Content = view, Width = 1500, Height = 620, ShowActivated = false };
                window.Show();
                try
                {
                    for (var turn = 0; turn < 20; turn++) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(20); }
                    using var bitmap = new RenderTargetBitmap(new PixelSize(1500, 620));
                    bitmap.Render(view);
                    bitmap.Save(Path.Combine(directory, $"select-{id}.png"), PngBitmapEncoderOptions.Default);
                }
                finally { window.Close(); }
                CapturePointSets(Path.Combine(directory, $"select-point-sets-{id}.png"));
            }
        }
        finally { (text.SelectedNodeLanguage, text.SelectedLanguage) = (nodes, language); }
    }
}
