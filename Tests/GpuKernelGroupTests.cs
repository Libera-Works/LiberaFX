using System.Runtime.InteropServices;
using Avalonia;
using Avalonia.Controls;
using Avalonia.LogicalTree;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.Tests;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Gpu;
using static ValueLogicTests;

/// <summary>
/// #360 (docs/design/graph-group-inputs.md, part A): a Graph Group in a kernel of a GPU Particle gives the values that the same group
/// gives in the Update of a CPU Particle, every node that may stand there has a translation, and mistakes name what to change.
/// </summary>
internal static class GpuKernelGroupTests
{
    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern int libera_gpu_pure_operation(uint[] instruction, uint[] operands, uint[]? constants, uint constantWords, [Out] uint[] result);

    private const double Frame = 1 / 60.0;
    private const string Card = "card", Wire = "wire", Seen = "seen";

    public static void Run()
    {
        VerifyValues();
        VerifyEveryNode();
        VerifyProgram();
        VerifyPrecision();
        VerifyRandomNumber();
        VerifySampleKernels();
        VerifyMistakes();
        VerifyLinked();
        VerifyEditor(null);
        Console.WriteLine("Graph Groups in kernels: the CPU's values, every node, stable programs and mistakes passed.");
    }

    private static string In(GraphNodeSnapshot input) => GroupBoundarySchema.InputPortId(input.Id);
    private static string Out(GraphNodeSnapshot output) => GroupBoundarySchema.OutputPortId(output.Id);
    private static string? Port(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind)!.OutputPorts?.FirstOrDefault()?.Id;

    /// <summary>A group whose input Age (the number 0.25 without a wire) goes through <paramref name="content"/> to a Float output.</summary>
    private static (GraphNodeSnapshot Group, GraphNodeSnapshot Input, GraphNodeSnapshot Output) Group(
        Func<GraphNodeSnapshot, (GraphNodeSnapshot[] Nodes, GraphConnectionSnapshot[] Edges, GraphNodeSnapshot End, string? Port)> content)
    {
        var (input, output) = (Node("GroupInputFloat", ("value", "float", 0.25d)), Node("GroupOutputFloat"));
        var (nodes, edges, end, port) = content(input);
        return (Node("GraphGroup") with { ChildGraph = new([input, output, .. nodes], [.. edges, new(end.Id, output.Id, null, port)]) }, input, output);
    }

    private static (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) One(string kind, string? pin, params (string, string, object)[] parameters) => Group(input =>
    {
        var node = Made(kind, parameters);
        return ([node], pin is null ? [] : [new(input.Id, node.Id, pin)], node, Port(node));
    });

    private static void VerifyValues()
    {
        var clock = One("Time", null);
        (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) Lane(string kind, string lane, params (string, string, object)[] parameters) => Group(_ =>
        {
            var (node, split) = (Node(kind, parameters), Node("BreakVector3"));
            return ([node, split], [new(node.Id, split.Id, "a", "value")], split, lane);
        });
        (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) Line(double scale, double offset, Func<(GraphNodeSnapshot Node, string Port), (GraphNodeSnapshot[], GraphConnectionSnapshot[], GraphNodeSnapshot, string?)> rest) => Group(input =>
        {
            var (scaled, moved) = (Node("Multiply", ("b", "float", scale)), Node("Add", ("b", "float", offset)));
            var (more, wires, end, port) = rest((moved, Port(moved)!));
            return ([scaled, moved, .. more], [new(input.Id, scaled.Id, "a"), new(scaled.Id, moved.Id, "a", Port(scaled)), .. wires], end, port);
        });
        (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) Scaled(string kind, double scale, double offset) => Line(scale, offset, from =>
        {
            var node = Node(kind);
            return ([node], [new(from.Node.Id, node.Id, "a", from.Port)], node, Port(node));
        });
        (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) Masked(string channels, string kind, string split, string lane) => Line(3, -1, from =>
        {
            var (vector, mask, parts) = (Node("ComposeVector4", ("r", "float", 2d), ("g", "float", 3d), ("b", "float", 5d)), Node(kind, ("channels", "string", channels)), Node(split));
            return ([vector, mask, parts], [new(from.Node.Id, vector.Id, "a", from.Port), new(vector.Id, mask.Id, "a", Port(vector)), new(mask.Id, parts.Id, "a", Port(mask))], parts, lane);
        });
        (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) Whole(string kind, int b) => Line(60, -17.5, from =>
        {
            var (whole, node, number) = (Node("FloatToInt32"), Node(kind, ("b", "int", b)), Node("Int32ToFloat"));
            return ([whole, node, number], [new(from.Node.Id, whole.Id, "a", from.Port), new(whole.Id, node.Id, "a", Port(whole)), new(node.Id, number.Id, "a", Port(node))], number, Port(number));
        });
        (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) Noise(string kind, params (string, string, object)[] parameters) => Line(4, -1, from =>
        {
            var (place, node, split) = (Node("ComposeVector3", ("y", "float", 0.4), ("z", "float", -1.3)), Node(kind, [("seed", "float", 17d), .. parameters]), Node("BreakVector3"));
            GraphNodeSnapshot[] nodes = kind == "CurlNoise" ? [place, node, split] : [place, node];
            GraphConnectionSnapshot[] wires = [new(from.Node.Id, place.Id, "x", from.Port), new(place.Id, node.Id, "position", Port(place))];
            return kind == "CurlNoise" ? (nodes, [.. wires, new(node.Id, split.Id, "a", Port(node))], split, "y") : (nodes, wires, node, Port(node));
        });
        // A key that holds its value: its table (#270) has the steps as extra words.
        (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) Stepped() => Group(input =>
        {
            var node = Node("FloatFCurve", ("lut", "string", "on")) with { Curve = new([new(Guid.NewGuid(), 0, 1, 0, 0, CurveInterpolation.Constant), new(Guid.NewGuid(), 0.31, 4, 0, 0, CurveInterpolation.Linear), new(Guid.NewGuid(), 0.7, 2, 0, 0, CurveInterpolation.Linear)]) };
            return ([node], [new(input.Id, node.Id, "time")], node, Port(node));
        });
        // Quaternions and matrices: a turn that grows with the age, then one lane of the result.
        (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) Turned(string kind, string pin, string lane, double scale = 900, double offset = -200) => Line(scale, offset, from =>
        {
            var (degrees, turn, node) = (Node("ComposeVector3", ("y", "float", 35d), ("z", "float", -70d)), Node("QuaternionFromEuler"), Node(kind));
            var split = Node(GraphNodeDefinition.Find(node.Kind)!.PortType == "FloatX3" ? "BreakVector3" : "BreakVector4");
            return ([degrees, turn, node, split], [new(from.Node.Id, degrees.Id, "x", from.Port), new(degrees.Id, turn.Id, "euler", Port(degrees)), new(turn.Id, node.Id, pin, Port(turn)), new(node.Id, split.Id, "a", Port(node))], split, lane);
        });
        (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) Axis(string lane, double[] axis) => Line(2500, -300, from =>
        {
            var (node, split) = (Node("QuaternionAxisAngle", ("axis", "vector3", axis)), Node("BreakVector4"));
            return ([node, split], [new(from.Node.Id, node.Id, "angle", from.Port), new(node.Id, split.Id, "a", Port(node))], split, lane);
        });
        (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) Between(string lane, double[] a, double[] b) => Line(2, -0.2, from =>
        {
            var (node, split) = (Node("QuaternionSlerp", ("a", "vector4", a), ("b", "vector4", b)), Node("BreakVector4"));
            return ([node, split], [new(from.Node.Id, node.Id, "t", from.Port), new(node.Id, split.Id, "a", Port(node))], split, lane);
        });
        // A point through Transform and then through the node; "Point" is Transform alone.
        (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) Placed(string kind, int order, string lane, double scale = 900) => Line(scale, -200, from =>
        {
            var (degrees, matrix) = (Node("ComposeVector3", ("x", "float", 20d), ("z", "float", -70d)), Node("Transform", ("position", "vector3", new[] { 3d, -40, 5 }), ("scale", "vector3", new[] { 0.02, 1.5, 3 }),
                ("order", "enum:b0af61d2-29f6-4cc9-a71e-000000000201", order)));
            var (point, split) = (Node("TransformPoint", ("point", "vector3", new[] { 1d, 2, -3 })), Node("BreakVector3"));
            GraphConnectionSnapshot[] wires = [new(from.Node.Id, degrees.Id, "y", from.Port), new(degrees.Id, matrix.Id, "rotation", Port(degrees)), new(point.Id, split.Id, "a", "value")];
            if (kind == "Point") return ([degrees, matrix, point, split], [.. wires, new(matrix.Id, point.Id, "matrix", "value")], split, lane);
            if (kind == "ToMatrix4x4")
            {
                var (whole, back) = (Node(kind), Node("MatrixInverse"));
                return ([degrees, matrix, whole, back, point, split], [.. wires, new(matrix.Id, whole.Id, "matrix", "value"), new(whole.Id, back.Id, "matrix", "value"), new(back.Id, point.Id, "matrix", "value")], split, lane);
            }
            var node = Node(kind);
            return ([degrees, matrix, node, point, split], [.. wires, new(matrix.Id, node.Id, "matrix", "value"), new(node.Id, point.Id, "matrix", "value")], split, lane);
        });
        // #562: what a particle does with the world and with its goal. A place that falls through the shape, with the velocity of the fall.
        (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) Falls(string kind, string pin, string lane, params (string, string, object)[] parameters) => Line(-5, 1.5, from =>
        {
            var (place, node, split) = (Node("ComposeVector3", ("x", "float", 0.3), ("z", "float", 0.2)), Node(kind, [("velocity", "vector3", new[] { 0.5, -4, 0.25 }), ("friction", "float", 0.3), .. parameters]), Node("BreakVector3"));
            GraphConnectionSnapshot[] wires = [new(from.Node.Id, place.Id, "y", from.Port), new(place.Id, node.Id, "position", Port(place))];
            return pin == "hit" ? ([place, node], wires, node, pin) : ([place, node, split], [.. wires, new(node.Id, split.Id, "a", pin)], split, lane);
        });
        (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) Compared(int operation, bool wired = true) => Group(input =>
        {
            // #346: B is a wire, or the number on the card, which does not count beside a wire.
            var node = Node("Compare", ("operation", "enum:e9778c40-209b-4ce8-918d-35c000000010", operation), ("b", "float", wired ? 9d : 0.25));
            var (limit, number) = (Node("Float", ("value", "float", 0.25)), Node("BoolToFloat"));
            return ([node, limit, number], [new(input.Id, node.Id, "a"), .. wired ? new GraphConnectionSnapshot[] { new(limit.Id, node.Id, "b", Port(limit)) } : [], new(node.Id, number.Id, "a", "condition")], number, Port(number));
        });
        (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) Goal(string kind, string pin, string output, string lane, double scale, double offset, params (string, string, object)[] parameters) => Line(scale, offset, from =>
        {
            var (vector, ends, node) = (Node("ComposeVector3", ("y", "float", 2d), ("z", "float", -1d)), Node("FloatX3", ("value", "vector3", new[] { 3d, -2, 0.5 })), Node(kind, parameters));
            var number = pin is "time" or "arrivalTime";
            var split = Node("BreakVector3");
            GraphConnectionSnapshot[] wires = [new(from.Node.Id, number ? node.Id : vector.Id, number ? pin : "x", from.Port), .. number ? [] : new GraphConnectionSnapshot[] { new(vector.Id, node.Id, pin, Port(vector)) },
                new(ends.Id, node.Id, "target", Port(ends)), .. pin is not "position" ? new GraphConnectionSnapshot[] { new(ends.Id, node.Id, kind == "CpuParticleSpring" ? "position" : "start", Port(ends)) } : []];
            return output == "progress" ? ([vector, ends, node], wires, node, output) : ([vector, ends, node, split], [.. wires, new(node.Id, split.Id, "a", output)], split, lane);
        });
        (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) Moves(string output) => Line(3, -1, from =>
        {
            var (fall, up, delta, node, split) = (Node("FloatX3", ("value", "vector3", new[] { 1d, -9.8, 0 })), Node("ComposeVector3", ("x", "float", 0.5)), Node("Float", ("value", "float", 0.05)), Node("CpuParticleIntegrateMotion"), Node("BreakVector3"));
            return ([fall, up, delta, node, split], [new(from.Node.Id, up.Id, "y", from.Port), new(up.Id, node.Id, "position", Port(up)), new(up.Id, node.Id, "velocity", Port(up)), new(fall.Id, node.Id, "acceleration", Port(fall)),
                new(delta.Id, node.Id, "delta", Port(delta)), new(node.Id, split.Id, "a", output)], split, "y");
        });
        var cases = new List<(string Label, (GraphNodeSnapshot Group, GraphNodeSnapshot Input, GraphNodeSnapshot Output) Case, bool Wired)>
        {
            ("Add", One("Add", "a", ("b", "float", 2d)), true), ("Multiply without a wire", One("Multiply", "a", ("b", "float", 3d)), false),
            ("Sine", One("Sin", "a"), true), ("Particle Age", One("CpuParticleAge", null), false), ("Time", clock, false),
            ("Random Scalar", One("RandomFloat", null, ("min", "float", 2d), ("max", "float", 5d), ("nodeSeed", "float", 7d)), false),
            ("Random Scalar from 0 to 1", One("RandomFloat", null, ("min", "float", 0d), ("max", "float", 1d), ("nodeSeed", "float", 7d)), false),
            ("Random Integer", One("RandomInt", null, ("min", "float", -3d), ("max", "float", 3d), ("nodeSeed", "float", 7d)), false), ("Random Integer below a wire", One("RandomInt", "max", ("min", "float", -5d)), true),
            ("Random Vector", Lane("RandomVector3", "y"), false), ("Random Unit Sphere x", Lane("RandomUnitSphere", "x"), false),
            ("Random Unit Sphere y", Lane("RandomUnitSphere", "y"), false), ("Random In Sphere z", Lane("RandomInSphere", "z"), false),
            ("F-Curve over a wire", One("FloatFCurve", "time", ("lut", "string", "off")), true), ("F-Curve with a step", Stepped(), true), ("F-Curve over the time", One("FloatFCurve", null, ("lut", "string", "off")), false),
            // #562: Particle Age runs from 0 to 0.65 here; the first Multiply gives numbers on both sides of 0 and of a half turn.
            ("ATan", Scaled("ATan", 9, -3), true), ("NormalizeDeg", Scaled("NormalizeDeg", 2400, -700), true), ("NormalizeRad", Scaled("NormalizeRad", 40, -13), true),
            ("Mask", Masked("wx", "MaskVector2", "BreakVector2", "y"), true), ("Mask of four", Masked("wzyx", "MaskVector4", "BreakVector4", "z"), true),
            ("Whole numbers", Whole("Int32Add", 7), true), ("Whole numbers, difference", Whole("Int32Subtract", -5), true), ("Whole numbers, product", Whole("Int32Multiply", -3), true),
            ("Whole numbers, quotient", Whole("Int32Divide", 3), true), ("Whole numbers, quotient below 0", Whole("Int32Divide", -4), true),
            ("Gradient Noise", Noise("GradientNoise"), true), ("Fbm", Noise("Fbm", ("octaves", "float", 5d), ("gain", "float", 0.6)), true),
            ("Turbulence", Noise("Turbulence", ("octaves", "float", 2d), ("gain", "float", 0.4)), true), ("Curl Noise", Noise("CurlNoise"), true),
            ("Quaternion Rotate Vector", Turned("QuaternionRotateVector", "q", "y"), true), ("Quaternion Multiply", Turned("QuaternionMultiply", "a", "z"), true),
            ("Quaternion Conjugate", Turned("QuaternionConjugate", "q", "x"), true), ("Quaternion Inverse", Turned("QuaternionInverse", "q", "x"), true), ("Quaternion Normalize", Turned("QuaternionNormalize", "q", "w"), true),
            ("Quaternion To Euler x", Turned("QuaternionToEuler", "q", "x"), true), ("Quaternion To Euler y", Turned("QuaternionToEuler", "q", "y"), true), ("Quaternion To Euler z", Turned("QuaternionToEuler", "q", "z"), true),
            ("Quaternion Axis Angle", Axis("y", [1, -2, 0.5]), true), ("Quaternion Axis Angle w", Axis("w", [1, -2, 0.5]), true), ("Quaternion Axis Angle without an axis", Axis("w", [0, 0, 0]), true),
            ("Quaternion Slerp", Between("y", [0, 1, 0, 1], [0.3, -0.5, 2, 0.7]), true), ("Quaternion Slerp the short way", Between("w", [0, 1, 0, 1], [0.3, -0.5, -2, -0.7]), true),
            ("Quaternion Slerp, near", Between("x", [0, 0, 0, 1], [0.001, 0, 0, 1]), true),
            // A group in a group, and a default that is a card (part C).
            ("Nested", Group(input =>
            {
                var (group, inner, result) = One("Multiply", "a", ("b", "float", -2d));
                return ([group], [new(input.Id, group.Id, In(inner))], group, Out(result));
            }), true),
            ("A default from a card", Group(input =>
            {
                var (age, twice) = (Node("CpuParticleAge"), Node("Multiply", ("b", "float", 2d)));
                return ([age, twice], [new(age.Id, input.Id, "value", Port(age)), new(input.Id, twice.Id, "a")], twice, Port(twice));
            }), false),
        };
        cases.AddRange(Enumerable.Range(0, 6).SelectMany(order => new[] { "x", "y", "z" }.Select(lane => ($"Transform, order {order} {lane}", Placed("Point", order, lane), true))));
        cases.AddRange(new[] { "x", "y", "z" }.SelectMany(lane => new[] { "MatrixInverse", "ToMatrix4x4", "ExtractTRMatrix" }.Select(kind => ($"{kind} {lane}", Placed(kind, 0, lane), true))));
        foreach (var wired in new[] { true, false })
            cases.AddRange(Enumerable.Range(0, 6).Select(operation => ($"Compare {operation}, B {(wired ? "by a wire" : "on the card")}", Compared(operation, wired), true)));
        cases.AddRange(new[] { ("value", "y"), ("velocity", "x"), ("velocity", "y"), ("hit", "") }.SelectMany(of => new (string, (GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot), bool)[]
        {
            ($"Collide Plane {of}", Falls("CollidePlane", of.Item1, of.Item2, ("point", "vector3", new[] { 0, -0.5, 0 }), ("normal", "vector3", new[] { 0.2, 1, 0 })), true),
            ($"Collide Sphere {of}", Falls("CollideSphere", of.Item1, of.Item2, ("center", "vector3", new[] { 0, -1.5, 0 })), true),
            ($"Collide Box {of}", Falls("CollideBox", of.Item1, of.Item2, ("center", "vector3", new[] { 0, -1.5, 0 })), true),
            ($"Collide Box, inside {of}", Falls("CollideBox", of.Item1, of.Item2, ("inside", "float", 1d)), true)
        }));
        cases.AddRange([("Spring", Goal("CpuParticleSpring", "velocity", "acceleration", "x", 8, -2, ("stiffness", "float", 30d), ("dampingRatio", "float", 0.4)), true),
            ("Spring, velocity", Goal("CpuParticleSpring", "position", "velocity", "x", 8, -2), true), ("Arrive", Goal("CpuParticleArrive", "time", "position", "y", 3, -0.4, ("arrivalTime", "float", 0.9)), true),
            ("Integrate Motion", Moves("position"), true), ("Integrate Motion, velocity", Moves("velocity"), true),
            ("Arrive, progress", Goal("CpuParticleArrive", "arrivalTime", "progress", "", 1, -0.1), true)]);
        cases.Add(("Particle ID", Group(input =>
        {
            var (id, sum) = (Node("CpuParticleId"), Node("Add"));
            return ([id, sum], [new(input.Id, sum.Id, "a"), new(id.Id, sum.Id, "b", Port(id))], sum, Port(sum));
        }), true));
        using var native = new GroupInputDefaultTests.NativeLibraryScope();
        foreach (var (label, item, wired) in cases)
        {
            var program = Expanded(Particle(item, wired)).Program;
            Require(!GpuGroupCards.HasAny(program), label + ": the card is replaced.");
            var kernel = GpuCompiler.Lower(program).Kernels.Single(one => one.Id == "update");
            var graph = Cpu(item, wired);
            var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
            var number = FirstId(native.Handle, graph, system.Id);
            var seed = CoreValues.ParticleSeed(CoreValues.InstanceSystemSeed(1, 0), number);
            VariableTests.Steps(native.Handle, graph, label, 40, (frame, lane) =>
            {
                var gpu = Evaluate(kernel, new() { ["Age"] = [lane(1)], ["Size"] = [1, 1], ["Velocity"] = [0, 0, 0], ["Seed"] = [BitConverter.UInt32BitsToSingle(seed)] }, new() { [GpuBirthNumber.Uniform] = [number], ["time"] = [(float)(frame * Frame)], ["deltaTime"] = [frame == 0 ? 0 : (float)Frame] });
                Require(Math.Abs(gpu - lane(0)) <= Math.Max(2e-5, Math.Abs(lane(0)) * 2e-5), $"{label}, step {frame}: CPU {lane(0)}, GPU {gpu}.");
            });
            _ = GpuCompiler.Compile(program);
        }
    }

    /// <summary>The group in the Update of a CPU Particle: red is its value, green the Age it saw.</summary>
    internal static GraphSnapshot Cpu((GraphNodeSnapshot Group, GraphNodeSnapshot Input, GraphNodeSnapshot Output) item, bool wired) =>
        ParticleGoalTests.Edit(ParticleGoalTests.Container(), update: stage =>
        {
            GraphNodeSnapshot Of(string kind) => stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == kind);
            var (entry, output, age, vector, color) = (Of("CpuParticleStageEvent"), Of("CpuParticleAttributesOutput"), Node("CpuParticleAge"), Node("ComposeVector4"), Node("Vector4ToColor"));
            GraphConnectionSnapshot[] wire = wired ? [new(age.Id, item.Group.Id, In(item.Input), Port(age))] : [];
            return new([entry, output, age, vector, color, item.Group], [new(entry.Id, output.Id, "signal", "then"), new(item.Group.Id, vector.Id, "r", Out(item.Output)),
                new(age.Id, vector.Id, "g", Port(age)), new(vector.Id, color.Id, "a", Port(vector)), new(color.Id, output.Id, "color", Port(color)), .. wire]);
        });

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostCreate(byte[] bytes, ulong size, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostAdvance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostRelease(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ParticleAt(ulong host, byte[] system, uint index, byte[] particle);

    internal static ulong FirstId(IntPtr library, GraphSnapshot graph, Guid system)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Require(Export<HostCreate>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 8, 4 << 20, 128, 10000, out var host) == 0, "The package loads.");
        try
        {
            var particle = new byte[48];
            Require(Export<HostAdvance>("libera_spawnable_host_advance")(host, 0, 0) == 0 && Export<HostAdvance>("libera_spawnable_host_advance")(host, Frame, Frame) == 0, "The effect runs.");
            Require(Export<ParticleAt>("libera_spawnable_host_cpu_particle_at")(host, system.ToByteArray(true), 0, particle) == 0, "The particle lives.");
            return BitConverter.ToUInt64(particle);
        }
        finally { Export<HostRelease>("libera_spawnable_host_release")(host); }
    }

    /// <summary>A GPU Particle whose Update writes the group's output to Rotation; its input reads Age when <paramref name="wired"/>.</summary>
    internal static GraphNodeSnapshot Particle((GraphNodeSnapshot Group, GraphNodeSnapshot Input, GraphNodeSnapshot Output) item, bool wired, string kernelId = "update",
        GpuType type = GpuType.Float, string? pin = null)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = GpuParticleEditorService.Create(graph).Id;
        var particle = graph.CreateSnapshot().Nodes.Single(node => node.Id == id);
        var state = GpuParticleEditorService.ReadState(particle);
        var (add, value) = Cards(item, wired, type, pin);
        return GpuParticleEditorService.WithState(particle, state with { Program = state.Program with { Kernels = state.Program.Kernels.Select(kernel => kernel.Id != kernelId ? kernel : kernel with
        {
            Nodes = [.. kernel.Nodes, .. add], Writes = [.. kernel.Writes.Where(write => write.Attribute != "Rotation"), new AttributeWrite("group_write", "Rotation", value)]
        }).ToList() } }) with { ChildGraph = new([.. particle.ChildGraph?.Nodes ?? [], item.Group], particle.ChildGraph?.Connections ?? []) };
    }

    private static (GpuNode[] Nodes, string Value) Cards((GraphNodeSnapshot Group, GraphNodeSnapshot Input, GraphNodeSnapshot Output) item, bool wired, GpuType type, string? pin)
    {
        var card = new GpuNode { Id = Card, Op = GpuOp.Group, Type = GpuType.Float, Attribute = item.Group.Id.ToString("D"), Inputs = wired ? [Wire] : [], GroupPins = wired ? [pin ?? In(item.Input)] : [] };
        var nodes = new List<GpuNode> { card, new() { Id = Seen, Op = GpuOp.GroupOutput, Type = type, Inputs = [Card], Attribute = Out(item.Output) } };
        if (wired) nodes.Add(new() { Id = Wire, Op = GpuOp.ReadAttribute, Type = GpuType.Float, Attribute = "Age" });
        var value = Seen;
        if (type is GpuType.Float2 or GpuType.Float3 or GpuType.Float4) { nodes.Add(new() { Id = "lane", Op = GpuOp.Component, Type = GpuType.Float, Inputs = [Seen], ComponentIndex = 0 }); value = "lane"; }
        if (type == GpuType.Bool)
        {
            nodes.AddRange([new() { Id = "one", Op = GpuOp.Constant, Type = GpuType.Float, Value = [1] }, new() { Id = "zero", Op = GpuOp.Constant, Type = GpuType.Float, Value = [0] },
                new() { Id = "lane", Op = GpuOp.Select, Type = GpuType.Float, Inputs = [Seen, "one", "zero"] }]);
            value = "lane";
        }
        return ([.. nodes], value);
    }

    internal static GpuEditorState Expanded(GraphNodeSnapshot particle) => GpuParticleEditorService.ReadState(GpuKernelGroups.Expand(particle));

    /// <summary>The Rotation that the kernel writes, computed by the GPU interpreter's own operations.</summary>
    internal static float Evaluate(KernelGraph kernel, Dictionary<string, float[]> attributes, Dictionary<string, float[]> uniforms) =>
        Written(kernel, "Rotation", attributes, uniforms)[0];

    /// <summary>The value that the kernel writes last to <paramref name="attribute"/>.</summary>
    internal static float[] Written(KernelGraph kernel, string attribute, Dictionary<string, float[]> attributes, Dictionary<string, float[]> uniforms)
    {
        var nodes = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        var values = new Dictionary<string, (uint Type, uint[] Words)>(StringComparer.Ordinal);
        static uint Bits(double value) => BitConverter.SingleToUInt32Bits((float)value);
        static uint[] Four(IEnumerable<uint> words) => [.. words.Concat(new uint[4]).Take(4)];
        (uint Type, uint[] Words) Value(string id)
        {
            if (values.TryGetValue(id, out var known)) return known;
            var node = nodes[id];
            var type = node.Type switch { GpuType.Float => 0u, GpuType.Int => 1u, GpuType.UInt => 2u, GpuType.Bool => 3u, _ => (uint)ParticleAbi.FloatComponentCount(node.Type) + 2 };
            var inputs = node.Inputs.Select(Value).ToArray();
            uint[] words;
            switch (node.Op)
            {
                case GpuOp.Constant:
                    var count = ParticleAbi.FloatComponentCount(node.Type);
                    words = Four(Enumerable.Range(0, count).Select(lane => node.Value[node.Value.Count == count ? lane : 0]).Select(number => type is 1 or 2 ? (uint)(long)number : type == 3 ? number != 0 ? 1u : 0u : Bits(number)));
                    break;
                case GpuOp.ReadAttribute: words = Four(attributes[node.Attribute!].Select(BitConverter.SingleToUInt32Bits)); break;
                case GpuOp.ReadUniform: words = Four(uniforms[node.Uniform!].Select(BitConverter.SingleToUInt32Bits)); break;
                case GpuOp.FCurve when node.CurveTable is { } table: words = Four([Bits(table.Lookup(BitConverter.UInt32BitsToSingle(inputs[0].Words[0])))]); break;
                case GpuOp.Random: words = Four([Bits(CoreValues.RandomUnit(inputs[0].Words[0], inputs[1].Words[0], inputs.Length > 2 ? inputs[2].Words[0] : 0))]); break;
                default:
                    uint[] instruction = [(uint)node.Op | type << 16, 0, ~0u, ~0u, ~0u, ~0u, (uint)(node.ComponentIndex ?? 0), 0], operands = new uint[16];
                    words = new uint[4];
                    for (var index = 0; index < inputs.Length; index++) { instruction[2 + index] = inputs[index].Type << 24 | (uint)(index * 4); inputs[index].Words.CopyTo(operands, index * 4); }
                    Require(libera_gpu_pure_operation(instruction, operands, null, 0, words) == 0, $"The GPU's {node.Op} runs.");
                    break;
            }
            return values[id] = (type, words);
        }
        return [.. Value(kernel.Writes.Last(write => write.Attribute == attribute).Value).Words.Select(BitConverter.UInt32BitsToSingle)];
    }

    // #562: the Update of a Particle card that runs on the GPU has them (--stage-trial, --runs-on); an old kernel does not.
    private static readonly string[] OnlyInStages = ["ReadVariable", "EmitFromShape", "CpuParticlePosition", "CpuParticleVelocity", "CpuParticleColor", "CpuParticleSize", "CpuParticleLife",
        "CpuParticleSeed", "CpuParticleStepDelta", "CpuParticleCustomRead", "CpuParticleEmitterRuntimeBox", "CpuParticleEmitterRuntimeSphere", "CpuParticleEmitterRuntimeCircle",
        "EffectAge", "InstanceAge", "InstanceNormalizedAge", "PhaseTime", "CurrentPhase", "CpuParticleReadById"];

    /// <summary>What the editor offers in a group of an Update kernel also compiles there.</summary>
    private static void VerifyEveryNode()
    {
        var failed = new List<string>();
        var count = 0;
        var usable = GraphNodeDefinition.All.Where(item => item.Namespace == "LiberaFx" && !item.TypeName.StartsWith(SelectSchema.RuntimePrefix, StringComparison.Ordinal) && item.Places.IsUsable(NodePlace.GpuUpdate) && !GroupBoundarySchema.IsInput(item.Kind) && !GroupBoundarySchema.IsOutput(item.Kind) &&
            item.Kind != GraphNodeKind.GraphGroup && item.Kind != GraphNodeKind.Comment && item.TypeName is not ("Reroute" or "NamedRerouteDeclaration" or "NamedRerouteUsage")).ToArray();
        foreach (var definition in usable)
            foreach (var port in (definition.OutputPorts ?? []).Where(port => port.Category != GraphPortCategory.Signal))
            {
                var name = $"{definition.TypeName}.{port.Id}";
                var portType = definition.GetOutputPortType(port.Id)!;
                var node = Named(definition.TypeName);
                (GraphNodeSnapshot Node, string Input, string? Output, string Type)? next = null;
                if (GpuKernelGroups.Type(portType) is null)
                {
                    // A matrix does not leave a group: a node that takes it and gives a number shows it.
                    next = usable.SelectMany(item => (item.InputPorts ?? []).Where(input => item.GetInputPortType(input.Id) is { } taken && (taken == portType || taken == "Matrix" && portType.StartsWith(taken, StringComparison.Ordinal))).SelectMany(input => (item.OutputPorts ?? [])
                        .Where(output => GpuKernelGroups.Type(item.GetOutputPortType(output.Id)) is not null).Select(output => ((GraphNodeSnapshot, string, string?, string)?)(Named(item.TypeName), input.Id, output.Id, item.GetOutputPortType(output.Id)!)))).FirstOrDefault();
                    if (next is null && (portType == "Location" || definition.TypeName == "CurrentPhase")) continue; // a place in the scene is no number: no kernel has it; a phase goes to an Enum Select (--runs-on, stage_inputs)
                    if (next is null) { failed.Add($"{name}: nothing takes {portType}"); continue; }
                    portType = next.Value.Type;
                }
                var type = GpuKernelGroups.Type(portType)!.Value;
                var kind = portType switch { "Float" => "Float", "FloatX2" => "Vector2", "FloatX3" => "Vector3", "FloatX4" => "Vector4", "Color" => "Color", _ => "Bool" };
                var output = Node("GroupOutput" + kind);
                var group = Node("GraphGroup") with { ChildGraph = next is { } reader
                    ? new([node, reader.Node, output], [new(node.Id, reader.Node.Id, reader.Input, port.Id), new(reader.Node.Id, output.Id, null, reader.Output)])
                    : new([node, output], [new(node.Id, output.Id, null, port.Id)]) };
                count++;
                var refused = OnlyInStages.Contains(definition.TypeName) || definition.TypeName == "CpuParticleAttributesInput" && port.Id is "seed" or "location" ||
                    definition.TypeName == "CpuParticleEmitterInput" && port.Id == "rate";
                // An attribute that not every particle has: the author adds it to the list of the card.
                (string Name, GpuType Type)? own = definition.TypeName == "CpuParticleReadAttribute" ? ("Heat", GpuType.Float) : definition.TypeName != "CpuParticleAttributesInput" ? null : port.Id switch
                {
                    "orientation" => ("Orientation", GpuType.Float4), "invMass" => ("InvMass", GpuType.Float), "restScale" => ("RestScale", GpuType.Float), "tension" => ("Tension", GpuType.Float), _ => null
                };
                try
                {
                    var particle = Particle((group, output, output), false, type: type);
                    if (own is { } attribute)
                    {
                        try { _ = Expanded(particle); failed.Add($"{name}: a particle without the attribute {attribute.Name} is accepted."); }
                        catch (InvalidDataException error) when (error.Message.Contains($"'{attribute.Name}'", StringComparison.Ordinal)) { }
                        var state = GpuParticleEditorService.ReadState(particle);
                        particle = GpuParticleEditorService.WithState(particle, state with { Program = state.Program with { Attributes = [.. state.Program.Attributes, new(attribute.Name, attribute.Type)] } });
                    }
                    var program = Expanded(particle).Program;
                    _ = GpuCompiler.Compile(program);
                    if (refused) failed.Add(name + " is accepted.");
                }
                catch (InvalidDataException error) when (OnlyInStages.Contains(definition.TypeName) && error.Message.Contains("has no GPU translation", StringComparison.Ordinal)) { }
                catch (InvalidDataException error) when (refused && error.Message.Contains(port.Id == "seed" && definition.TypeName == "CpuParticleAttributesInput" ? "Seed" : port.Id, StringComparison.Ordinal)) { }
                catch (Exception error) when (error is InvalidDataException or GpuValidationException) { failed.Add($"{name}: {error.Message}"); }
            }
        Require(failed.Count == 0, $"{failed.Count} of {count} outputs have no translation:\n" + string.Join('\n', failed));
        Console.WriteLine($"  {count} outputs compile in an Update kernel.");
    }

    private static void VerifyProgram()
    {
        var item = One("Sin", "a");
        var particle = Particle(item, true);
        string Text(GraphNodeSnapshot node) => System.Text.Json.JsonSerializer.Serialize(Expanded(node).Program, GpuParticleEditorService.Json);
        Require(Text(particle) == Text(particle), "The same document gives the same program.");
        Require(GpuKernelGroups.Stages(particle).Single() is { Value: NodePlace.GpuUpdate } stage && stage.Key == item.Item1.Id, "The group stands in Update.");
        Require(GpuKernelGroups.Stages(Particle(item, true, "spawn")).Single().Value == NodePlace.GpuSpawn, "Or in Spawn.");
        Require(GpuKernelGroups.Expand(particle).ChildGraph!.Nodes.All(node => node.Kind != GraphNodeKind.GraphGroup), "The compiled document has no group left.");
        _ = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(new([particle], [])));
    }

    /// <summary>#361: a maths node in a group follows the project, or what is set on the node.</summary>
    private static void VerifyPrecision()
    {
        var before = MathPrecision.Current;
        try
        {
            foreach (var (project, own, exact) in new[] { ("fast", "", false), ("fast", "exact", true), ("fast", "fast", false), ("exact", "", true), ("exact", "fast", false), ("exact", "exact", true) })
            {
                MathPrecision.Current = project;
                foreach (var (kind, pin, whole, fast) in new[] { ("Sin", "a", GpuOp.Sin, GpuOp.FSin), ("Exp", "a", GpuOp.Exp, GpuOp.FExp), ("Pow", "a", GpuOp.Pow, GpuOp.FPow) })
                {
                    var made = Expanded(Particle(One(kind, pin, (MathPrecision.ParameterId, "string", own)), true)).Program.Kernels.Single(kernel => kernel.Id == "update").Nodes;
                    Require(made.Any(node => node.Op == (exact ? whole : fast)) && made.All(node => node.Op != (exact ? fast : whole)), $"{kind} in a group, project {project}, node \"{own}\": the wrong formula.");
                }
            }
        }
        finally { MathPrecision.Current = before; }
    }

    /// <summary>A Random Scalar from 0 to 1 is the random number itself; with other limits, or a wire to one, it is a Lerp of it.</summary>
    private static void VerifyRandomNumber()
    {
        int Lerps(double low, double high) => Expanded(Particle(One("RandomFloat", null, ("min", "float", low), ("max", "float", high), ("nodeSeed", "float", 7d)), false)).Program
            .Kernels.Single(kernel => kernel.Id == "update").Nodes.Count(node => node.Op == GpuOp.Lerp && node.Id.Contains(Card, StringComparison.Ordinal));
        Require(Lerps(0, 1) == 0, "A Random Scalar from 0 to 1 needs no Lerp.");
        Require(Lerps(2, 5) == 1 && Lerps(0, 2) == 1 && Lerps(-1, 1) == 1, "With other limits it needs one.");
        var wired = Expanded(Particle(One("RandomFloat", "min", ("max", "float", 1d)), true)).Program.Kernels.Single(kernel => kernel.Id == "update");
        Require(wired.Nodes.Any(node => node.Op == GpuOp.Lerp && node.Id.Contains(Card, StringComparison.Ordinal)), "A wire to a limit needs one too.");
    }

    // The kernels of GpuRibbonDust and GpuRibbonSleeve as text, as they were before they had Graph Groups.
    private const string DustLook = """

        let blink = 0.8 + 0.2 * sin(time * (1 + 3 * random(@Seed, 20u)) + 6.2832 * random(@Seed, 21u));
        let cold = lerp(float3(0.13, 0.45, 1.35), float3(0.5, 0.9, 1.45), random(@Seed, 22u)) * @Brightness;
        let hot = lerp(float3(3.4, 0.95, 0.12), float3(3, 0.5, 0.75), random(@Seed, 23u));
        let shine = (cold * (1 - 0.6 * @Heat) + hot * HEAT) * blink;
        @Color = float4(shine.x, shine.y, shine.z, 1);
        @Size = float2(1, 1) * @Width * (1 + 1.1 * @Heat);
        """, DustSpawn = """
        let box = (float3(random(@Seed, 1u), random(@Seed, 2u), random(@Seed, 3u)) - float3(0.5, 0.5, 0.62)) * float3(40, 22, 24);
        let spread = float3(random(@Seed, 4u) + random(@Seed, 5u), random(@Seed, 6u) + random(@Seed, 7u), random(@Seed, 8u) + random(@Seed, 9u)) - float3(1, 1, 1);
        let beside = pointSetRead("Position", pointSetSample("Path:curve", random(@Seed, 10u))) + spread * 3.2;
        let place = select(lessthan(random(@Seed, 11u), 0.5), box, beside);
        @Position = transformPoint(emitterMatrix, place + float3(fbm(place * 0.35, 3u, 3i, 0.5), fbm(place * 0.35, 4u, 3i, 0.5), fbm(place * 0.35, 5u, 3i, 0.5)) * 6);
        @Velocity = float3(0, 0, 0);
        @Lifetime = 1000;
        @Heat = 0;
        let rare = pow(random(@Seed, 12u), 40);
        @Width = 0.036 + 0.034 * random(@Seed, 12u) + 0.07 * rare;
        @Brightness = 0.18 + 0.55 * random(@Seed, 13u) * random(@Seed, 13u) + 1.2 * rare;
        """, DustStirred = """
        let influence = worldField("Near:influence", @Position);
        let near = influence * influence;
        @Heat = max(@Heat * exp(dt * -0.9), smoothstep(0, 1, influence));
        let push = worldField("Carry:velocity", @Position) * influence * 0.55 - worldField("Near:direction", @Position) * 2.2 * near;
        @Velocity = (@Velocity + push * dt) * exp(dt * -1.3);

        """, DustGripped = """
        @Heat = max(@Heat * exp(dt * -1.1), smoothstep(0, 1, worldField("Sleeve:influence", @Position)));
        let grip = 0.4 + 1.2 * random(@Seed, 30u);
        @Velocity = (@Velocity + worldField("Carry:velocity", @Position) * grip * dt) * exp(dt * -1.3);

        """, DustMoves = """
        let drift = curlnoise(@Position * 0.25 + float3(0, time * 0.05, 0), 7u, 2i, 0.5) * 0.2;
        @Position += (@Velocity + drift) * dt;
        """;

    /// <summary>The groups in the kernels of a sample cost nothing: the operators behind each written attribute are those of the text.</summary>
    private static void VerifySampleKernels()
    {
        var others = new List<string>();
        // The numbers are exact: the text takes up to four multiplications more, and behind those a wasted one of the groups would hide. Fewer is a better kernel: write it here.
        foreach (var (sample, heat, update, work) in new[] { (ParticleSamples.RibbonDustName, "@Heat", DustStirred, new[] { ("spawn", 74), ("update", 54) }),
            (ParticleSamples.RibbonSleeveName, "@Heat * @Heat", DustGripped, [("spawn", 75), ("update", 52)]) })
        {
            var dust = LiberaFx.Converter.Cpu.RunsOnLowering.Lower(ParticleSamples.Create(sample)).Nodes.Single(node => node.Kind == GpuParticleEditorService.Kind);
            var program = Expanded(dust).Program;
            var options = new DslLoweringOptions { AttributeDeclarations = [.. program.Attributes] };
            var look = DustLook.Replace("HEAT", heat, StringComparison.Ordinal);
            KernelGraph[] text = [GpuDsl.Compile(DustSpawn + look, "spawn", KernelStage.Spawn, options: options), GpuDsl.Compile(update + DustMoves + look, "update", KernelStage.Update, options: options)];
            // The card is compiled with the rows of the emitter's matrix, so the text is read with them too.
            program = WithRows(program);
            foreach (var before in WithRows(program with { Kernels = [.. text] }).Kernels)
            {
                var after = program.Kernels.Single(kernel => kernel.Id == before.Id);
                Require(before.Writes.Select(write => write.Attribute).Order(StringComparer.Ordinal).SequenceEqual(after.Writes.Select(write => write.Attribute).Order(StringComparer.Ordinal)), $"{sample}/{before.Id}: the same attributes are written.");
                foreach (var write in before.Writes)
                {
                    var (old, now) = (Formula(before, write.Value), Formula(after, after.Writes.Single(item => item.Attribute == write.Attribute).Value));
                    if (old == now) continue;
                    var same = old.Zip(now).TakeWhile(pair => pair.First == pair.Second).Count();
                    string Part(string text) => text[Math.Max(0, same - 60)..Math.Min(text.Length, same + 200)];
                    others.Add($"{sample}/{before.Id}/{write.Attribute}: {Part(old)}\n  now {Part(now)}");
                }
                var (many, few) = (Operators(before), Operators(after));
                Console.WriteLine($"{sample}/{before.Id}: {many} operators as text, {few} with groups.");
                var wanted = work.Single(item => item.Item1 == before.Id).Item2;
                if (few != wanted || few > many) others.Add($"{sample}/{before.Id}: {few} operators with groups, {wanted} expected, {many} as text.");
                Require(Operators(OnceMore(after)) == few + 1, "The same value calculated twice is counted.");
            }
        }
        Require(others.Count == 0, "Another formula than before the groups:\n" + string.Join("\n", others));
    }

    /// <summary>The kernel with a value of two readers calculated once for each of them: the formulas are the same, the work is not.</summary>
    private static KernelGraph OnceMore(KernelGraph kernel)
    {
        var live = Live(kernel);
        GpuNode[] Readers(GpuNode node) => [.. kernel.Nodes.Where(reader => live.Contains(reader.Id) && reader.Inputs.Contains(node.Id))];
        var shared = kernel.Nodes.First(node => node.Op == GpuOp.Mul && Readers(node).Length > 1);
        var readers = Readers(shared);
        return kernel with
        {
            Nodes = [.. kernel.Nodes.Select(node => node != readers[0] ? node : node with { Inputs = [.. node.Inputs.Select(input => input == shared.Id ? "once_more" : input)] }), shared with { Id = "once_more" }]
        };
    }

    private static GpuProgram WithRows(GpuProgram program) => GpuMatrixLowering.RemoveMatrices(GpuLowering.Run(program, GpuLoweringStage.Early));

    // The operators that a write needs, without constants and reads: a group reads the time of the step for itself, which is no work. Nor is
    // the vector that a node makes of one number (Compose) for the next: the text says the number itself.
    private static int Operators(KernelGraph kernel)
    {
        var read = Live(kernel);
        return kernel.Nodes.Count(node => read.Contains(node.Id) && node.Op is not (GpuOp.Constant or GpuOp.ReadAttribute or GpuOp.ReadUniform or GpuOp.Compose));
    }

    /// <summary>The nodes that a write needs.</summary>
    private static HashSet<string> Live(KernelGraph kernel)
    {
        var read = new HashSet<string>(StringComparer.Ordinal);
        var waiting = new Stack<string>(kernel.Writes.Select(write => write.Value));
        while (waiting.TryPop(out var id)) if (read.Add(id)) foreach (var input in kernel.Nodes.Single(node => node.Id == id).Inputs) waiting.Push(input);
        return read;
    }

    // The operators behind a value as text. A vector of one number, and a vector of constants, read the same however they are made; 1 × a value is the value.
    private static string Formula(KernelGraph kernel, string id)
    {
        var node = kernel.Nodes.Single(item => item.Id == id);
        var inputs = node.Inputs.Select(input => Formula(kernel, input)).ToArray();
        static string Numbers(IEnumerable<string> lanes) => lanes.Distinct().Count() == 1 ? lanes.First() : "(" + string.Join(" ", lanes) + ")";
        if (node.Op == GpuOp.Constant) return Numbers(node.Value!.Select(value => ((float)value).ToString("R", System.Globalization.CultureInfo.InvariantCulture)));
        if (node.Op == GpuOp.Compose && (inputs.Distinct().Count() == 1 || inputs.All(input => float.TryParse(input, System.Globalization.CultureInfo.InvariantCulture, out _)))) return Numbers(inputs);
        if (node.Op == GpuOp.Mul && inputs[0] == "1") return inputs[1];
        return $"{node.Op}[{node.Attribute}{node.Uniform}{node.Resource}{node.ComponentIndex}]({string.Join(", ", inputs)})";
    }

    private static void VerifyMistakes()
    {
        void Fails(string label, string part, GraphNodeSnapshot particle)
        {
            try { _ = GpuKernelGroups.Expand(particle); }
            catch (Exception error) when (error is InvalidDataException or GpuValidationException) { Require(error.Message.Contains(part, StringComparison.Ordinal), $"{label}: {error.Message}"); return; }
            throw new InvalidOperationException(label + " is accepted.");
        }
        var item = One("Sin", "a");
        Fails("A pin that is gone", "input pin that is gone", Particle(item, true, pin: "p_gone"));
        Fails("Another type", "not Float3", Particle(item, true, type: GpuType.Float3));
        var particle = Particle(item, true);
        Fails("A group that is gone", "that is gone", particle with { ChildGraph = GpuKernelGroups.WithoutGroups(particle) });
        Fails("A node without a translation", "Delta", Particle(One("CpuParticleDeltaPosition", null), false));
    }

    /// <summary>
    /// A group from a library in a kernel: the converter takes its latest revision and the editor takes an update, and the wires of the
    /// card stay on the pins although every node of the group gets a new id.
    /// </summary>
    private static void VerifyLinked()
    {
        var root = System.IO.Path.Combine(AppDataDirectory.Root, "kernel-group-library", Guid.NewGuid().ToString("N"));
        try
        {
            var profiles = new TeamProfilesService(System.IO.Path.Combine(root, "profiles.json"));
            Require(profiles.Save(null, "Kernel groups", System.IO.Path.Combine(root, "groups")), profiles.Status);
            var library = new GroupAssetLibrary(System.IO.Path.Combine(root, "groups"));
            var item = One("Sin", "a");
            var asset = library.Create("Wave of age", item.Item1.ChildGraph!);
            var linked = item.Item1 with { GroupAsset = new(asset.Id, asset.Revision, asset.Locked) };
            var particle = Particle((linked, item.Item2, item.Item3), true);
            void Holds(GraphNodeSnapshot node, GpuOp op, string label)
            {
                var kernel = Expanded(node).Program.Kernels.Single(one => one.Id == "update");
                var result = kernel.Nodes.Single(one => one.Id == kernel.Writes.Single(write => write.Attribute == "Rotation").Value);
                Require(result.Op == op && kernel.Nodes.Single(one => one.Id == result.Inputs[0]) is { Op: GpuOp.ReadAttribute, Attribute: "Age" }, $"{label}: {op} of Age, not {result.Op}.");
            }
            GraphNodeSnapshot Resolved(GraphNodeSnapshot node) => new GroupCompilationResolver([library]).Resolve(new([node], [])).Nodes.Single();
            // #361: a group in a kernel follows the project, and a project starts with the fast formulas.
            Holds(particle, GpuOp.FSin, "The group as it is placed");
            Holds(Resolved(particle), GpuOp.FSin, "The converter, same revision");

            using var catalog = new GroupAssetCatalog(profiles);
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager(), catalog);
            graph.InitializeFromSnapshot(new([particle], []));
            var cosine = Kind("Cos");
            library.Save(asset.Id, asset.Revision, asset.Name, asset.Graph with
                { Nodes = asset.Graph.Nodes.Select(node => node.Kind == Kind("Sin") ? node with { Kind = cosine, Name = "Cos" } : node).ToArray() });
            catalog.Refresh();
            Holds(Resolved(particle), GpuOp.FCos, "The converter, a newer revision");
            Require(graph.FindGroupUpdates() is [{ HasLocalChanges: false }] updates && graph.ApplyGroupUpdates(updates) == 1, "The editor finds the update of a group in a kernel.");
            Holds(graph.CreateSnapshot().Nodes.Single(), GpuOp.FCos, "The editor after the update");
        }
        finally { if (System.IO.Directory.Exists(root)) System.IO.Directory.Delete(root, true); }
    }

    /// <summary>--kernel-groups &lt;directory&gt;: the card in a kernel, in English and Japanese.</summary>
    public static void Capture(string directory)
    {
        System.IO.Directory.CreateDirectory(directory);
        var text = LocalizationService.Shared;
        var (language, nodes) = (text.SelectedLanguage, text.SelectedNodeLanguage);
        try
        {
            foreach (var id in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == id);
                VerifyEditor(System.IO.Path.Combine(directory, $"kernel-group-{id}.png"));
            }
        }
        finally { (text.SelectedNodeLanguage, text.SelectedLanguage) = (nodes, language); }
    }

    private static void VerifyEditor(string? picture)
    {
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        var particle = GpuParticleEditorService.Create(graph).Id;
        GraphNodeSnapshot Particle() => graph.Document.CreateSnapshot().Nodes.Single(node => node.Id == particle);
        KernelGraph Kernel(string id = "update") => GpuParticleEditorService.ReadProgram(Particle()).Kernels.Single(kernel => kernel.Id == id);
        GraphNodeSnapshot[] Groups() => [.. Particle().ChildGraph!.Nodes.Where(node => node.Kind == GraphNodeKind.GraphGroup)];
        var view = new GpuWorkspaceView();
        var inspector = view.FindControl<ScrollViewer>("GpuInspectorHost")!;
        var layout = new Grid { ColumnDefinitions = new ColumnDefinitions("*,420") };
        layout.Children.Add(view);
        Grid.SetColumn(inspector, 1);
        layout.Children.Add(inspector);
        var window = new Window { Width = 1500, Height = 900, Content = layout, ShowActivated = false };
        window.Show();
        try
        {
            view.Open(graph, particle);
            Dispatcher.UIThread.RunJobs();
            var workspace = view.Workspace!;
            workspace.EnterKernel("update");
            Require(!workspace.IsTextReadOnly && workspace.Palette.All(item => !GpuGroupCards.Is(item.Op)), "The two operators of a group are not nodes to add.");
            var before = graph.CreateSnapshot();
            var card = workspace.AddGroup(null, new(700, 60));
            var group = Groups().Single().Id;
            history.Undo();
            Require(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "One undo takes the card and its group back.");
            history.Redo();

            // Inside, the group is an ordinary graph; its pins are on the card.
            var inside = graph.Document.WorkspaceAtPath([particle, group]);
            Require(inside.CurrentPlace == NodePlace.GpuUpdate && !inside.CanCreateNode(Kind("OnStart"), out _) && inside.CanCreateNode(Kind("RandomFloat"), out _), "Inside is a graph of an Update kernel.");
            var (input, sine, output) = (inside.CreateNode(Kind("GroupInputFloat"), 40, 60), inside.CreateNode(Kind("Sin"), 340, 60), inside.CreateNode(Kind("GroupOutputFloat"), 640, 60));
            Require(inside.TryConnectNodes(input, sine, out var error, "a") && inside.TryConnectNodes(sine, output, out error, null, "value"), "Sine is wired: " + error);
            inside.RenameNode(input, "Phase");
            inside.RenameNode(output, "Height");
            Dispatcher.UIThread.RunJobs();
            workspace = view.Workspace!;
            GpuNode Card() => workspace.Kernel!.Nodes.Single(node => node.Id == card);
            var pin = workspace.Kernel!.Nodes.Single(node => node.Op == GpuOp.GroupOutput && node.Inputs[0] == card);
            Require(Card().GroupPins!.SequenceEqual([GroupBoundarySchema.InputPortId(input.Id)]) && pin.Attribute == GroupBoundarySchema.OutputPortId(output.Id), "The card has the pins of the group.");
            var labels = view.FindControl<Canvas>("NodeCanvas")!.GetLogicalDescendants().OfType<TextBlock>().Select(item => item.Text).ToArray();
            Require(labels.Contains("Phase") && labels.Contains("Height"), "And shows their names: " + string.Join(", ", labels));
            var age = workspace.Add(GpuOp.ReadAttribute, GpuType.Float).Id;
            workspace.Edit(new GpuEdit { Action = "update", KernelId = "update", Node = workspace.Kernel!.Nodes.Single(node => node.Id == age) with { Attribute = "Age" } });
            var vector = workspace.Add(GpuOp.ReadAttribute, GpuType.Float3).Id;
            Require(workspace.CompatibleInputs(age).Contains((card, 0)) && !workspace.CompatibleInputs(vector).Contains((card, 0)), "A Float pin takes a Float.");
            Require(!workspace.CompatibleInputs(card).Any(), "Wires start at the output pins.");
            workspace.Edit(new GpuEdit { Action = "connect", KernelId = "update", NodeId = card, SourceId = age, Input = 0 },
                new GpuEdit { Action = "write", KernelId = "update", Write = new("group_write", "Rotation", pin.Id) });
            Require(workspace.Diagnostics.Count == 0, "The kernel is valid: " + string.Join("; ", workspace.Diagnostics.Select(item => item.Message)));
            Require(!workspace.CompatibleInputs(pin.Id).Contains((card, 0)), "A group does not read itself.");
            Require(workspace.IsTextReadOnly && workspace.Text.Contains("sin(", StringComparison.Ordinal) && !workspace.Text.Contains("roup", StringComparison.Ordinal), "The text shows what runs: " + workspace.Text);
            var program = Kernel();
            workspace.Edit(new GpuEdit { Action = "text", KernelId = "update", Text = "@Rotation = 1.0;" });
            Require(workspace.Diagnostics.Any(item => item.Code == "GroupText") && Kernel().Nodes.Count == program.Nodes.Count, "Text is not applied to a kernel with a group.");
            workspace.Edit(new GpuEdit { Action = "discard-draft", KernelId = "update" });
            _ = SpawnableGroupPackage.Compile(graph.CreateSnapshot());

            typeof(GpuWorkspaceView).GetMethod("SelectVisualNode", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!.Invoke(view, [card, false]);
            for (var turn = 0; turn < 20; turn++) { Dispatcher.UIThread.RunJobs(); if (picture is not null) Thread.Sleep(20); }
            Require(inspector.GetLogicalDescendants().OfType<Button>().Any(item => item.Name == "OpenKernelGroup"), "The Inspector opens the group.");
            if (picture is not null)
            {
                using var bitmap = new RenderTargetBitmap(new PixelSize(1500, 900));
                bitmap.Render(layout);
                bitmap.Save(picture, PngBitmapEncoderOptions.Default);
            }

            // A copy has a group of its own; the wire between the copied cards comes along.
            var pasted = workspace.PasteNodes(workspace.CopyNodes([card, age]), new(700, 400));
            var copy = workspace.Kernel!.Nodes.Single(node => pasted.Contains(node.Id) && node.Op == GpuOp.Group);
            Require(Groups().Length == 2 && copy.Attribute != Card().Attribute && copy.GroupPins![0] != Card().GroupPins![0] && pasted.Contains(copy.Inputs.Single()), "The copy is another group with its wire.");
            Require(workspace.Diagnostics.Count == 0, "The copy is valid: " + string.Join("; ", workspace.Diagnostics.Select(item => item.Message)));
            // So has a copied GPU Particle.
            graph.SelectNode(graph.GetNode(particle));
            var twin = graph.CreateSnapshot().Nodes.Single(node => node.Id == particle);
            var ids = new Dictionary<Guid, Guid>();
            void Collect(GraphNodeSnapshot node) { ids.Add(node.Id, Guid.NewGuid()); foreach (var child in node.ChildGraph?.Nodes ?? []) Collect(child); }
            Collect(twin);
            GraphNodeSnapshot Copy(GraphNodeSnapshot node) => node with { Id = ids[node.Id], Parameters = GpuParticleEditorService.RemapReferences(node, ids), ChildGraph = node.ChildGraph is not { } child ? null
                : child with { Nodes = [.. child.Nodes.Select(Copy)], Connections = [.. child.Connections.Select(edge => edge with { SourceNodeId = ids[edge.SourceNodeId], TargetNodeId = ids[edge.TargetNodeId],
                    SourcePortId = Mapped(edge.SourcePortId), TargetPortId = Mapped(edge.TargetPortId) })] } };
            string? Mapped(string? port) => port;
            Require(Expanded(Copy(twin)).Program.Kernels.Single(kernel => kernel.Id == "update").Nodes.Any(node => node.Op == GpuOp.FSin), "A copied GPU Particle finds its copied groups.");

            // A pin that goes away stays on the card while a wire uses it.
            inside.DeleteNode(inside.GetNode(input.Id));
            Dispatcher.UIThread.RunJobs();
            Require(Card().GroupPins!.Count == 1 && workspace.Diagnostics.Any(item => item.NodeId == card && item.Message.Contains("pin that is gone", StringComparison.Ordinal)), "The lost pin is said at the card.");
            workspace.Edit(new GpuEdit { Action = "disconnect", KernelId = "update", NodeId = card, Input = 0 });
            Require(Card().GroupPins!.Count == 0 && workspace.Diagnostics.All(item => item.NodeId != card), "Without the wire it goes.");
            workspace.Edit(new GpuEdit { Action = "remove", KernelId = "update", NodeId = card });
            Require(Groups().Length == 1 && workspace.Kernel!.Writes.All(write => write.Value != pin.Id), "The group and its wires go with the card.");
        }
        finally
        {
            view.CloseWorkspace();
            window.Close();
        }
    }

    /// <summary>A node, with keys when it is an F-Curve. The table of a curve is the same instruction in the VM and the kernel; here its keys are compared.</summary>
    /// <summary>A node that names what it reads.</summary>
    private static GraphNodeSnapshot Named(string kind) => kind switch
    {
        "CpuParticleWorldField" or "CollideField" => Node(kind, ("field", "string", "Wind")),
        "CpuParticleReadAttribute" => Node(kind, ("attribute", "string", "Heat"), ("type", "string", "Float")),
        "PointSetReadAttribute" => Node(kind, ("attribute", "string", "Heat"), ("type", "string", "Float")),
        "PointSetSample" or "PointSetInfo" or "PointSetCount" or "PointSetCurveSample" => Node(kind, ("pointSet", "string", "Shape")),
        _ => Made(kind)
    };

    private static GraphNodeSnapshot Made(string kind, params (string, string, object)[] parameters) => Node(kind, parameters) with
    {
        Curve = kind != "FloatFCurve" ? null : new([new(Guid.NewGuid(), 0.1, 1, 0, 2, CurveInterpolation.Cubic), new(Guid.NewGuid(), 0.3, 4, -1, 0, CurveInterpolation.Linear),
            new(Guid.NewGuid(), 0.5, -2, 0, 0, CurveInterpolation.Constant)])
    };
}
