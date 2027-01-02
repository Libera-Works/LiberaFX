using System.Runtime.InteropServices;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.Tests;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;
using static ValueLogicTests;

/// <summary>
/// #359 variables (docs/design/variables.md): the cards of one graph stay together in the editor, a wrong name says what to do,
/// memory is taken only for what is set and read, and a CPU particle starts with the initial value and keeps the one that was set.
/// A Read gives the value the variable had at the start of the step, in a particle stage and in the Effect Graph.
/// </summary>
internal static class VariableTests
{
    internal const double SetAt = 0.5, Frame = 1 / 60.0;

    // The initial value and the one that is set, as numbers in the order of the components.
    internal static readonly (string Type, object Initial, object Set, double[] First, double[] Then)[] Cases =
    [
        ("Float", 1.5, -2d, [1.5], [-2]),
        ("FloatX2", new[] { 1d, 0 }, new[] { 3d, 4 }, [1, 0], [3, 4]),
        ("FloatX3", new[] { 0d, 0, 0 }, new[] { 3d, 4, 5 }, [0, 0, 0], [3, 4, 5]),
        ("FloatX4", new[] { 0d, 2, 0, 1 }, new[] { 3d, 4, 5, 6 }, [0, 2, 0, 1], [3, 4, 5, 6]),
        ("Color", new[] { .5, .25, 0, 1 }, new[] { 0d, 1, 2, .5 }, [.5, .25, 0, 1], [0, 1, 2, .5]),
        ("Bool", false, true, [0], [1]),
        ("Bool", true, false, [1], [0])
    ];

    public static void Run()
    {
        VerifyAuthoring();
        VerifyErrors();
        VerifyMemory();
        VerifyValues();
        Console.WriteLine("Variables: authoring, errors, memory, and every type kept from step to step on the CPU passed.");
    }

    private static GraphNodeSnapshot Card(string kind, string name, string type = "Float", object? value = null) => Node(kind, [("name", "string", name), ("type", "string", type),
        .. value is null ? Array.Empty<(string, string, object)>() : [(kind == "Variable" ? "initial" : "value", VariableSchema.ParameterType(type), value)]]);

    private static void VerifyAuthoring()
    {
        var history = new UndoRedoManager();
        var workspace = new GraphWorkspaceViewModel(history);
        var system = workspace.CreateNode(Kind("CpuParticle"));
        Require(!NodeAvailability.IsUsable(GraphNodeDefinition.Find(new("Variable"))!, NodePlace.CpuRender), "A renderer has no variables.");
        Require(workspace.EnterGraph(system) && workspace.EnterGraph(workspace.Nodes.Single(node => node.Definition.TypeName == "CpuParticleUpdate")), "The Update stage opens.");
        GraphNodeViewModel Add(string kind) => workspace.CreateNode(Kind(kind));
        void Edit(GraphNodeViewModel node, string id, object value) => workspace.SetParameter(node, id, JsonSerializer.SerializeToElement(value));
        string NameOf(GraphNodeViewModel node) => VariableSchema.NameOf(node.Parameters, node.Definition.Kind);
        var (first, second, read, write) = (Add("Variable"), Add("Variable"), Add("ReadVariable"), Add("SetVariable"));
        Require(NameOf(first) == "Variable" && NameOf(second) == "Variable 2", "Each new card has a name of its own.");
        var choices = read.InlineParameters.Single(item => item.Id == "name").StringChoices.Select(choice => choice.Value).ToArray();
        Require(choices.SequenceEqual(["", "Variable", "Variable 2"]), "A Read offers the variables of its graph: " + string.Join(", ", choices));
        var help = LiberaFx.Services.Settings.LocalizationService.Shared.Get("Variable.Help.Pick");
        Require(read.InlineParameters.Single(item => item.Id == "name") is { } picked && picked.Description == help && picked.NameTip.EndsWith(help, StringComparison.Ordinal) && picked.HelpText.Contains(help, StringComparison.Ordinal),
            "The help that the file of a node gives a value is in its tooltip.");
        // The card of the Read stays when the new name of a variable is undone, and its list follows.
        var (offered, told) = (read.InlineParameters.Single(item => item.Id == "name"), 0);
        Edit(second, "name", "Speed");
        offered.PropertyChanged += (_, e) => told += e.PropertyName == nameof(offered.StringChoices) ? 1 : 0;
        Require(history.Undo() && workspace.Nodes.Contains(read) && told > 0 && offered.StringChoices.Any(choice => choice.Value == "Variable 2"), $"Undo changes the names that a Read offers, told {told} times.");
        (first, second) = (workspace.GetNode(first.Id), workspace.GetNode(second.Id));
        Require(read.InlineParameters.All(item => item.Id != "type"), "The type of a Read is the variable's, not a setting.");
        Edit(first, "type", "FloatX3");
        Edit(read, "name", "Variable"); Edit(write, "name", "Variable");
        Require(read.Definition.GetOutputPortType("value") == "FloatX3" && write.Definition.GetInputPortType("value") == "FloatX3" &&
            write.InlineParameters.Single(item => item.Id == "value").Type == "vector3" && first.InlineParameters.Single(item => item.Id == "initial").Type == "vector3",
            "The pins and the numbers on the cards have the variable's type.");
        var summary = first.VariableSummary;
        var (vector, compare, setVelocity) = (Add("FloatX3"), Add("Compare"), Add("CpuParticleSetVelocity"));
        Require(workspace.TryConnectNodes(vector, write, out var error, "value"), error ?? "");
        Require(workspace.TryConnectNodes(compare, write, out error, "signal", "event"), error ?? "");
        Require(workspace.TryConnectNodes(read, setVelocity, out error, "value", "value"), error ?? "");
        Require(first.VariableSummary != summary && first.VariableSummary.Contains("12") && second.VariableSummary == summary, "Set and read, a Vector 3 takes 12 bytes: " + first.VariableSummary);
        Edit(first, "name", "wind");
        Require(NameOf(read) == "wind" && NameOf(write) == "wind" && workspace.Connections.Any(edge => edge.Source == read), "A new name goes to the cards that use it, and the wires stay.");
        Require(read.DisplayName.EndsWith(": wind", StringComparison.Ordinal), "The closed card says the variable's name: " + read.DisplayName);
        var before = workspace.CreateSnapshot();
        Edit(first, "type", "Bool");
        Require(read.PortType == "Bool" && write.Definition.GetInputPortType("value") == "Bool" && workspace.Connections.All(edge => edge.Source != read && edge.Source != vector) &&
            workspace.Connections.Any(edge => edge.Source == compare), "A new type goes to the cards that use it, without the wires it does not fit.");
        history.Undo();
        Require(GraphSnapshot.ContentEquals(before, workspace.CreateSnapshot()), "One undo brings the type, the numbers and the wires back.");
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, workspace).GetAwaiter().GetResult();
        stream.Position = 0;
        Require(SavedGraph.Same(workspace.CreateSnapshot(), ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph), "Variables survive save and load.");
        workspace.DeleteNode(workspace.Nodes.Single(node => NameOf(node) == "wind" && node.IsVariable));
        stream.SetLength(0);
        new ProjectFileService().SaveAsync(stream, workspace).GetAwaiter().GetResult();
        stream.Position = 0;
        _ = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult(); // without the Variable card the project still opens
    }

    /// <summary>A particle whose Update sends the color it reads; a Compare fires once, when the particle is 0.5 seconds old.</summary>
    internal static GraphSnapshot Particle(Func<GraphNodeSnapshot, GraphNodeSnapshot, (GraphNodeSnapshot[] Nodes, GraphConnectionSnapshot[] Edges)> content) =>
        ParticleGoalTests.Edit(ParticleGoalTests.Container(), update: stage =>
        {
            GraphNodeSnapshot Of(string kind) => stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == kind);
            var (entry, output) = (Of("CpuParticleStageEvent"), Of("CpuParticleAttributesOutput"));
            var compare = Node("Compare", ("operation", "enum:" + GraphLogicalSchema.CompareOperatorTypeId.ToString("D"), 5));
            var (age, limit) = (Node("CpuParticleAge"), Node("Float", ("value", "float", SetAt)));
            var (nodes, edges) = content(compare, output);
            return new([entry, output, compare, age, limit, .. nodes],
                [new(entry.Id, output.Id, "signal", "then"), new(age.Id, compare.Id, "a", "value"), new(limit.Id, compare.Id, "b"), .. edges]);
        });

    /// <summary>One variable with a Set on the Compare and a Read whose components are the particle's color.</summary>
    private static GraphSnapshot One(string type, object initial, object set, bool wired, bool isSet = true, bool isRead = true) => Particle((compare, output) =>
    {
        var nodes = new List<GraphNodeSnapshot> { Card("Variable", "kept", type, initial) };
        var edges = new List<GraphConnectionSnapshot>();
        if (isSet)
        {
            var write = Card("SetVariable", "kept", type, wired ? null : set);
            nodes.Add(write); edges.Add(new(compare.Id, write.Id, "signal", "event"));
            if (wired)
            {
                var value = Node(type, ("value", VariableSchema.ParameterType(type), set));
                nodes.Add(value); edges.Add(new(value.Id, write.Id, "value"));
            }
        }
        if (!isRead) return ([.. nodes], [.. edges]);
        var read = Card("ReadVariable", "kept", type);
        nodes.Add(read);
        var (source, port) = (read, "value");
        void Pass(string kind, string output) { var next = Node(kind); nodes.Add(next); edges.Add(new(source.Id, next.Id, "a", port)); (source, port) = (next, output); }
        string? Port(string kind) => GraphNodeDefinition.Find(Kind(kind))!.OutputPorts?.FirstOrDefault()?.Id;
        if (type != "Color")
        {
            if (type == "Bool") Pass("BoolToFloat", Port("BoolToFloat")!);
            var width = VariableSchema.Width(type);
            if (width > 1) Pass("BreakVector" + width, "x");
            var vector = Node("ComposeVector4");
            for (var lane = 0; lane < width; lane++) edges.Add(new(source.Id, vector.Id, "rgba"[lane].ToString(), width == 1 ? port : "xyzw"[lane].ToString()));
            nodes.Add(vector);
            (source, port) = (vector, Port("ComposeVector4")!);
            Pass("Vector4ToColor", Port("Vector4ToColor")!);
        }
        edges.Add(new(source.Id, output.Id, "color", port));
        return ([.. nodes], [.. edges]);
    });

    private static void VerifyErrors()
    {
        void Fails(string label, string part, GraphNodeSnapshot[] nodes, GraphNodeSnapshot? at)
        {
            try { SpawnableGroupPackage.Compile(Particle((_, _) => (nodes, []))); }
            catch (InvalidDataException error) when (error.Message.Contains(part, StringComparison.Ordinal))
            {
                Require(at is null || NodeAvailability.TryGetNode(error, out var id, out var path) && id == at.Id && path.Count >= 2, label + ": the error points at the card.");
                return;
            }
            throw new InvalidOperationException(label + " must be an error that says: " + part);
        }
        var (kept, again) = (Card("Variable", "kept"), Card("Variable", "kept"));
        Fails("Two of one name", "'kept'", [kept, again], again);
        var missing = Card("ReadVariable", "gone");
        Fails("An unknown name", "There is no variable 'gone'", [kept, missing], missing);
        var other = Card("ReadVariable", "kept", "Color");
        Fails("Another type", "is Float", [kept, other], other);
        var none = Card("SetVariable", "");
        Fails("No name", "names no variable", [none], none);
        var inner = Card("ReadVariable", "kept");
        var group = Node("GraphGroup") with { ChildGraph = new([inner], []) };
        Fails("A Read in a group", "use an attribute", [kept, group], inner);
        var spawned = ParticleGoalTests.Edit(ParticleGoalTests.Container(), spawn: stage => stage with { Nodes = [.. stage.Nodes, Card("Variable", "kept")] });
        try { SpawnableGroupPackage.Compile(spawned); throw new InvalidOperationException("Spawn has no variables."); }
        catch (InvalidDataException error) when (error.Message.Contains("use an attribute", StringComparison.Ordinal)) { }
    }

    private static void VerifyMemory()
    {
        foreach (var (type, initial, set, first, _) in Cases)
        {
            Require(ParticleGoalTests.CustomCount(One(type, initial, set, true)) == first.Length && VariableSchema.Bytes(type) == first.Length * 4, $"A {type} has {first.Length} channels.");
            Require(ParticleGoalTests.CustomCount(One(type, initial, set, true, isSet: false)) == 0 && ParticleGoalTests.CustomCount(One(type, initial, set, true, isRead: false)) == 0,
                $"A {type} that is not both set and read has none.");
        }
    }

    private static void VerifyValues()
    {
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            foreach (var (type, initial, set, first, then) in Cases)
            {
                foreach (var wired in new[] { false, true })
                    Check(library, One(type, initial, set, wired), first, then, $"{type}, {(wired ? "a wire" : "the number on the card")}");
                Check(library, One(type, initial, set, false, isSet: false), first, first, $"{type} that nothing sets");
            }
            VerifySwap(library);
            Check(library, WithGroup(), [1, 10], [2, 20], "A group's variable of the same name");
            VerifyEffect(library);
        }
        finally { NativeLibrary.Free(library); }
    }

    // One Set takes all its components together, also when they come from the variable itself: x and y change places in every step.
    // Beside it a = b and b = a in one chain do the same, because a Read gives the value from the start of the step.
    private static void VerifySwap(IntPtr library)
    {
        var graph = Particle((compare, output) =>
        {
            var pair = Card("Variable", "pair", "FloatX2", new[] { 1d, 2 });
            var (read, write) = (Card("ReadVariable", "pair", "FloatX2"), Card("SetVariable", "pair", "FloatX2"));
            var (a, b, readA, readB) = (Card("Variable", "a", value: 1d), Card("Variable", "b", value: 2d), Card("ReadVariable", "a"), Card("ReadVariable", "b"));
            var (setA, setB) = (Card("SetVariable", "a"), Card("SetVariable", "b"));
            var (split, mixed, vector, color) = (Node("BreakVector2"), Node("ComposeVector2"), Node("ComposeVector4"), Node("Vector4ToColor"));
            string? Port(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind)!.OutputPorts?.FirstOrDefault()?.Id;
            return ([pair, read, write, a, b, readA, readB, setA, setB, split, mixed, vector, color],
                [new(read.Id, split.Id, "a", "value"), new(split.Id, mixed.Id, "x", "y"), new(split.Id, mixed.Id, "y", "x"), new(mixed.Id, write.Id, "value", Port(mixed)),
                 new(output.Id, write.Id, "signal", "then"), new(write.Id, setA.Id, "signal", "then"), new(setA.Id, setB.Id, "signal", "then"),
                 new(readB.Id, setA.Id, "value", "value"), new(readA.Id, setB.Id, "value", "value"),
                 new(split.Id, vector.Id, "r", "x"), new(split.Id, vector.Id, "g", "y"), new(readA.Id, vector.Id, "b", "value"), new(readB.Id, vector.Id, "a", "value"),
                 new(vector.Id, color.Id, "a", Port(vector)), new(color.Id, output.Id, "color", Port(color))]);
        });
        var before = (X: 0f, Y: 0f);
        var pair = (A: 0f, B: 0f);
        Steps(library, graph, "A swap", 20, (frame, lane) =>
        {
            var now = (X: lane(0), Y: lane(1));
            Require(now is (1, 2) or (2, 1), $"A swap: step {frame} has {now}, so one component was written before the other was read.");
            Require(frame == 1 || now == (before.Y, before.X), $"A swap: step {frame} has {now} after {before}.");
            before = now;
            var both = (A: lane(2), B: lane(3));
            Require(both is (1, 2) or (2, 1) && (frame == 1 || both == (pair.B, pair.A)), $"a = b and b = a: step {frame} has {both} after {pair}.");
            pair = both;
        });
    }

    /// <summary>
    /// The same cards outside a particle stage: one value per effect. A Compare sets every type once; another fires in every step
    /// and counts, so a Set that a Read of the same step could see would show. The graph is the Effect Graph itself, a group in it
    /// and the Emission graph of a particle.
    /// </summary>
    private static void VerifyEffect(IntPtr library)
    {
        static GraphNodeSnapshot Compare(int mode) => Node("Compare", ("operation", "enum:" + GraphLogicalSchema.CompareOperatorTypeId.ToString("D"), 4),
            ("mode", "enum:" + GraphLogicalSchema.CompareModeTypeId.ToString("D"), mode));
        foreach (var (type, initial, set, first, then) in Cases)
            foreach (var wired in new[] { false, true })
            {
                var (clock, limit, once, always) = (Node("EffectAge"), Node("Float", ("value", "float", SetAt)), Compare(0), Compare(1));
                var (kept, write, read) = (Card("Variable", "kept", type, initial), Card("SetVariable", "kept", type, wired ? null : set), Card("ReadVariable", "kept", type));
                var (count, countUp, countRead, next) = (Card("Variable", "count"), Card("SetVariable", "count"), Card("ReadVariable", "count"), Node("Add", ("b", "float", 1d)));
                var nodes = new List<GraphNodeSnapshot> { clock, limit, once, always, kept, write, read, count, countUp, countRead, next };
                var edges = new List<GraphConnectionSnapshot> { new(clock.Id, once.Id, "a", "value"), new(limit.Id, once.Id, "b"), new(clock.Id, always.Id, "a", "value"),
                    new(once.Id, write.Id, "signal", "event"), new(always.Id, countUp.Id, "signal", "event"), new(countRead.Id, next.Id, "a", "value"), new(next.Id, countUp.Id, "value") };
                if (wired) { var value = Node(type, ("value", VariableSchema.ParameterType(type), set)); nodes.Add(value); edges.Add(new(value.Id, write.Id, "value")); }
                var (source, port) = (read, (string?)"value");
                void Pass(string kind) { var node = Node(kind); nodes.Add(node); edges.Add(new(source.Id, node.Id, "a", port)); (source, port) = (node, GraphNodeDefinition.Find(node.Kind)!.OutputPorts?.FirstOrDefault()?.Id); }
                if (type == "Bool") Pass("BoolToFloat");
                if (type == "Color") Pass("ColorToVector4");
                if (first.Length > 1) Pass("BreakVector" + first.Length);
                var seen = first.Select((_, lane) => Node("Multiply", ("b", "float", 1d))).ToArray();
                nodes.AddRange(seen);
                edges.AddRange(seen.Select((node, lane) => new GraphConnectionSnapshot(source.Id, node.Id, "a", first.Length > 1 ? "xyzw"[lane].ToString() : port)));
                var content = new GraphSnapshot([.. nodes], [.. edges]);
                var emission = ParticleEmission.Complete(ParticleGoalTests.Container());
                GraphSnapshot Beside(params GraphNodeSnapshot[] more) => new([.. emission.Nodes, .. more], emission.Connections); // an effect without a particle ends at once
                var graphs = new List<(string, GraphSnapshot)> { ("the Effect Graph", Beside(content.Nodes.ToArray()) with { Connections = [.. emission.Connections, .. edges] }) };
                if (wired) graphs.AddRange([("a group", Beside(Node("GraphGroup") with { ChildGraph = content })),
                    ("Emission", new([.. emission.Nodes.Select(node => !CpuParticleSchema.IsContainer(node.Kind) ? node : node with { ChildGraph = node.ChildGraph! with { Nodes =
                        node.ChildGraph.Nodes.Select(stage => !ParticleEmission.IsStage(stage.Kind) ? stage : stage with { ChildGraph = stage.ChildGraph! with
                        { Nodes = [.. stage.ChildGraph.Nodes, .. nodes], Connections = [.. stage.ChildGraph.Connections, .. edges] } }).ToArray() } })], emission.Connections))]);
                foreach (var (place, graph) in graphs)
                    EffectSteps(library, graph, $"{type} in {place}", [.. seen.Select(node => node.Id), next.Id], clock.Id, first, then);
            }
    }

    [StructLayout(LayoutKind.Sequential)] private struct Value { public double X, Y, Z, W; public uint Count, Reserved; }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int RootValue(ulong host, byte[] node, out Value value);

    private static void EffectSteps(IntPtr library, GraphSnapshot graph, string label, Guid[] seen, Guid clock, double[] first, double[] then)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        var (advance, value) = (Export<HostAdvance>("libera_spawnable_host_advance"), Export<RootValue>("libera_spawnable_host_root_value"));
        Require(Export<HostCreate>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 8, 4 << 20, 128, 10000, out var host) == 0, label + ": the package loads.");
        try
        {
            double Read(Guid node) { Require(value(host, node.ToByteArray(true), out var result) == 0, label + ": the value can be read."); return result.X; }
            var (reached, start) = (false, double.NaN);
            for (var frame = 0; frame <= 60; frame++)
            {
                Require(advance(host, frame * Frame, frame == 0 ? 0 : Frame) == 0, $"{label}: step {frame} runs.");
                var expected = reached ? then : first; // the step of the Set still has the old value
                for (var lane = 0; lane < expected.Length; lane++)
                    Require(Read(seen[lane]) == expected[lane], $"{label}: component {lane} in step {frame} is {Read(seen[lane])}, not {expected[lane]}.");
                var number = Read(seen[^1]);
                if (frame == 0) start = number;
                Require(number == start + frame, $"{label}: the count in step {frame} is {number}, not {start + frame}.");
                reached = Read(clock) >= SetAt;
            }
            Require(reached, label + ": the Compare fired.");
        }
        finally { Export<HostRelease>("libera_spawnable_host_release")(host); }
    }

    // The stage and a group in it each have a variable "kept"; both are set by the same Compare, one after the other.
    private static GraphSnapshot WithGroup() => Particle((compare, output) =>
    {
        var (outer, outerSet, outerRead) = (Card("Variable", "kept", value: 1d), Card("SetVariable", "kept", value: 2d), Card("ReadVariable", "kept"));
        var (inner, innerSet, innerRead) = (Card("Variable", "kept", value: 10d), Card("SetVariable", "kept", value: 20d), Card("ReadVariable", "kept"));
        var (signal, result) = (Node("GroupInputSignal"), Node("GroupOutputFloat"));
        var group = Node("GraphGroup") with { ChildGraph = new([inner, innerSet, innerRead, signal, result],
            [new(signal.Id, innerSet.Id, "signal"), new(innerRead.Id, result.Id, null, "value")]) };
        var (vector, color) = (Node("ComposeVector4"), Node("Vector4ToColor"));
        string? Port(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind)!.OutputPorts?.FirstOrDefault()?.Id;
        return ([outer, outerSet, outerRead, group, vector, color],
            [new(compare.Id, outerSet.Id, "signal", "event"), new(outerSet.Id, group.Id, GroupBoundarySchema.InputPortId(signal.Id), "then"),
             new(outerRead.Id, vector.Id, "r", "value"), new(group.Id, vector.Id, "g", GroupBoundarySchema.OutputPortId(result.Id)),
             new(vector.Id, color.Id, "a", Port(vector)), new(color.Id, output.Id, "color", Port(color))]);
    });

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostCreate(byte[] bytes, ulong size, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostAdvance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostRelease(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ParticleAt(ulong host, byte[] system, uint index, byte[] particle);

    // The step of the Set itself is left out on purpose.
    internal static void Check(IntPtr library, GraphSnapshot graph, double[] first, double[] then, string label) => Steps(library, graph, label, 60, (frame, lane) =>
    {
        if (Math.Abs(frame * Frame - SetAt) < 3 * Frame) return;
        var expected = frame * Frame < SetAt ? first : then;
        for (var index = 0; index < expected.Length; index++)
            Require(lane(index) == (float)expected[index], $"{label}: component {index} in step {frame} is {lane(index)}, not {expected[index]}.");
    });

    // Runs the steps and shows the color of the particle after each.
    internal static void Steps(IntPtr library, GraphSnapshot graph, string label, int count, Action<int, Func<int, float>> look)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).Id.ToByteArray(true);
        var (advance, at) = (Export<HostAdvance>("libera_spawnable_host_advance"), Export<ParticleAt>("libera_spawnable_host_cpu_particle_at"));
        Require(Export<HostCreate>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 8, 4 << 20, 128, 10000, out var host) == 0, label + ": the package loads.");
        try
        {
            Require(advance(host, 0, 0) == 0, label + ": the effect starts.");
            var particle = new byte[48];
            for (var frame = 1; frame <= count; frame++)
            {
                Require(advance(host, frame * Frame, Frame) == 0, $"{label}: step {frame} runs.");
                Require(at(host, system, 0, particle) == 0, label + ": the particle lives.");
                look(frame, lane => BitConverter.ToSingle(particle, 20 + lane * 4));
            }
        }
        finally { Export<HostRelease>("libera_spawnable_host_release")(host); }
    }

    /// <summary>--variables &lt;directory&gt;: a picture of the three cards in English and Japanese.</summary>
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
                var system = graph.CreateNode(Kind("CpuParticle"));
                Require(graph.EnterGraph(system) && graph.EnterGraph(graph.Nodes.Single(node => node.Definition.TypeName == "CpuParticleUpdate")), "The Update stage opens.");
                foreach (var node in graph.Nodes.ToArray()) graph.DeleteNode(node);
                GraphNodeViewModel Add(string kind, double x, double y) { var node = graph.CreateNode(Kind(kind), x, y); node.IsDetailsExpanded = true; return node; }
                var (hit, wind, compare, write, read, next) = (Add("Variable", 30, 60), Add("Variable", 30, 330), Add("Compare", 400, 60), Add("SetVariable", 760, 60),
                    Add("ReadVariable", 760, 330), Add("BoolToFloat", 1120, 330));
                void Edit(GraphNodeViewModel node, string parameter, string value) => graph.SetParameter(node, parameter, JsonSerializer.SerializeToElement(value));
                Edit(hit, "name", "hit"); Edit(hit, "type", "Bool"); Edit(wind, "name", "wind"); Edit(wind, "type", "FloatX3");
                Edit(write, "name", "hit"); Edit(read, "name", "hit");
                Require(graph.TryConnectNodes(compare, write, out var error, "signal", "event") && graph.TryConnectNodes(read, next, out error, "a", "value"), error ?? "");
                var view = new GraphEditorView { DataContext = graph };
                var window = new Window { Content = view, Width = 1500, Height = 640, ShowActivated = false };
                window.Show();
                try
                {
                    for (var turn = 0; turn < 20; turn++) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(20); }
                    using var bitmap = new RenderTargetBitmap(new PixelSize(1500, 640));
                    bitmap.Render(view);
                    bitmap.Save(Path.Combine(directory, $"variables-{id}.png"), PngBitmapEncoderOptions.Default);
                }
                finally { window.Close(); }
            }
        }
        finally { (text.SelectedNodeLanguage, text.SelectedLanguage) = (nodes, language); }
    }
}
