using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using Source = LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #328: a node of the project that is an operator of a pack, with <c>"cpu": "graph"</c>, becomes LIBERA FX's own nodes before a CPU
/// program compiles (docs/design/node-pack-contract.md, section 1.2). The VM needs nothing new and nothing is compiled into the game.
/// The value is the GPU's: both sides run the formulas of Core/Shared/Vm/Formulas.lsl, and where one has no result (a division by 0, the root
/// of a negative number) both give 0. The CPU also tells the author (#581).
/// A GPU Render Graph keeps the node and reads the operator itself (GpuRenderGraph).
/// </summary>
internal static class PackNodeLowering
{
    /// <summary>Lowers the nodes of one graph whose groups are already flat; other child graphs compile on their own.</summary>
    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        if (graph.Nodes.FirstOrDefault(node => GraphNodeDefinition.Find(node.Kind) is { } made && PackNodes.UnlinkedOnCpu(made) is not null) is { } gone)
            throw NodeAvailability.NodeError($"'{gone.Name}': {PackNodes.Unlinked(GraphNodeDefinition.Find(gone.Kind)!)}", gone.Id, []);
        if (graph.Nodes.All(node => PackNodes.Link(node.Kind) is null)) return graph;
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        foreach (var node in graph.Nodes)
        {
            if (PackNodes.Link(node.Kind) is not { } link) continue;
            var definition = GraphNodeDefinition.Find(node.Kind)!;
            if (PackNodes.CpuProblem(definition, link) is { } problem) throw NodeAvailability.NodeError($"'{node.Name}': {problem}", node.Id, []);
            if (!link.IsFormulaOnCpu) continue; // its C++ version runs as any custom node
            nodes.Remove(node);
            try { new Formula(node, definition, link, nodes, edges).Lower(); }
            catch (GpuValidationException error)
            { throw NodeAvailability.NodeError($"'{node.Name}' ({link.Name}): {error.Diagnostics[0].Message}", node.Id, []); }
        }
        return graph with { Nodes = [.. nodes], Connections = [.. edges] };
    }

    private sealed class Formula(GraphNodeSnapshot node, GraphNodeDefinition definition, PackNodeLink link,
        List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        /// <summary>A value: Float (a truth value is 0 or 1) or a vector; <paramref name="Constant"/>: written in the formula.</summary>
        private sealed record Value(Source Source, int Width, double[]? Constant = null);

        private readonly CameraLoweringBuilder _builder = new("PackNode", node, nodes, edges);
        private readonly Dictionary<Source, Guid> _broken = [];
        private int _step;

        private string Role() => $"{_step++}";

        public void Lower()
        {
            var (ports, output) = PackNodes.Ports(definition, link);
            var values = new Dictionary<string, Value>(StringComparer.Ordinal);
            var inputs = new List<GpuNode>();
            foreach (var (port, type) in ports)
            {
                var id = $"input_{inputs.Count}";
                var wires = edges.Where(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == port).ToArray();
                if (wires.Length > 1) throw new InvalidDataException($"Node '{node.Name}' has multiple connections to one input.");
                values[id] = wires.Length == 1 ? new(new(wires[0].SourceNodeId, wires[0].SourcePortId), ParticleAbi.FloatComponentCount(type))
                    : Number(PackNodes.Default(node, definition, port, ParticleAbi.FloatComponentCount(type))) with { Constant = null };
                inputs.Add(new() { Id = id, Op = GpuOp.Reroute, Type = type });
            }
            var next = 0;
            var (made, result) = link.Formula(inputs, output.Type, () => $"node_{next++}");
            foreach (var item in made) values[item.Id] = Make(item, [.. item.Inputs.Select(input => values[input])]);
            CameraLoweringBuilder.Redirect(node, new Dictionary<string, Source>(StringComparer.Ordinal) { [output.Port] = values[result.Id].Source }, edges);
        }

        private Value Make(GpuNode item, Value[] v)
        {
            var width = item.Type is GpuType.Bool or GpuType.Int or GpuType.UInt ? 1 : ParticleAbi.FloatComponentCount(item.Type);
            switch (item.Op)
            {
                case GpuOp.Constant: return Number(item.Value.Count == width ? [.. item.Value] : [.. Enumerable.Repeat(item.Value[0], width)]);
                case GpuOp.Add: return Add(Widen(v[0], width), Widen(v[1], width));
                case GpuOp.Sub: return Subtract(Widen(v[0], width), Widen(v[1], width));
                case GpuOp.Mul: return Multiply(Widen(v[0], width), Widen(v[1], width));
                case GpuOp.Mad: return width == 1 ? Node("Mad", 1, ("a", v[0]), ("b", v[1]), ("c", v[2]))
                    : Add(Multiply(Widen(v[0], width), Widen(v[1], width)), Widen(v[2], width));
                case GpuOp.Min: return Wide("Min", Widen(v[0], width), Widen(v[1], width));
                case GpuOp.Max: return Wide("Max", Widen(v[0], width), Widen(v[1], width));
                case GpuOp.Div: return Wide("Divide", Widen(v[0], width), Widen(v[1], width));
                // The Clamp node has one number only; its formula is these two (Core/Shared/Vm/Formulas.lsl).
                case GpuOp.Clamp: return Wide("Min", Wide("Max", Widen(v[0], width), Widen(v[1], width)), Widen(v[2], width));
                case GpuOp.Abs: return Wide("Abs", v[0]);
                case GpuOp.Lerp when v[2].Width == 1: return Lerp(width, Widen(v[0], width), Widen(v[1], width), v[2]);
                case GpuOp.Compose: return Compose(v);
                case GpuOp.Component: return Lane(v[0], item.ComponentIndex ?? 0);
                case GpuOp.Normalize: return Node($"NormalizeVector{width}", width, ("a", v[0]));
                case GpuOp.Length: return Node($"LengthVector{v[0].Width}", 1, ("a", v[0]));
                case GpuOp.Dot: return Node($"DotVector{v[0].Width}", 1, ("a", v[0]), ("b", v[1]));
                case GpuOp.Cross: return Node("CrossVector3", 3, ("a", v[0]), ("b", v[1]));
                case GpuOp.Distance:
                    var apart = Subtract(v[0], v[1]);
                    return apart.Width == 1 ? Wide("Abs", apart) : Node($"LengthVector{apart.Width}", 1, ("a", apart));
                case GpuOp.GreaterThan: return Greater(v[0], v[1]);
                case GpuOp.LessThan: return Greater(v[1], v[0]);
                case GpuOp.Select: // the GPU's: the chosen value as it is; what the other side is does not count (#359)
                    var chosen = _builder.Node(SelectSchema.RuntimePrefix + (width == 1 ? "Float" : $"Vector{width}"), Role(), ("limit", "float", 1d));
                    _builder.Wire(v[0].Source, chosen, "number");
                    _builder.Wire(Widen(v[2], width).Source, chosen, "below");
                    _builder.Wire(Widen(v[1], width).Source, chosen, "reached");
                    return new(new(chosen, "value"), width);
                case GpuOp.GradientNoise3D: return Node("GradientNoise", 1, ("position", v[0]), ("seed", v[1]));
                case GpuOp.Fbm or GpuOp.Turbulence or GpuOp.CurlNoise:
                    return Node(item.Op.ToString(), width, ("position", v[0]), ("seed", v[1]), ("octaves", v[2]), ("gain", v[3]));
                default:
                    var lanes = new Value[width];
                    for (var lane = 0; lane < width; lane++)
                        lanes[lane] = Scalar(item.Op, [.. v.Select((value, index) => item.Op == GpuOp.Remap && index > 0 || value.Width == 1 ? value : Lane(value, lane))]);
                    return width == 1 ? lanes[0] : Compose(lanes);
            }
        }

        /// <summary>One lane of a function that works lane by lane.</summary>
        private Value Scalar(GpuOp op, Value[] v)
        {
            switch (op)
            {
                case GpuOp.Mod: return Node("Modulo", 1, ("a", v[0]), ("b", v[1]));
                case GpuOp.Floor: return Floor(v[0]);
                case GpuOp.Lerp: return Lerp(1, v[0], v[1], v[2]);
                case GpuOp.Sqrt: return Node("Sqrt", 1, ("a", v[0]));
                case GpuOp.Log: return Node("Log", 1, ("a", v[0]));
                case GpuOp.FLog: return Node(MathPrecision.FastPrefix + "Log", 1, ("a", v[0]));
                case GpuOp.Exp: return Node("Exp", 1, ("a", v[0]));
                case GpuOp.FExp: return Node(MathPrecision.FastPrefix + "Exp", 1, ("a", v[0]));
                case GpuOp.Pow: return Node("Pow", 1, ("a", v[0]), ("b", v[1]));
                case GpuOp.FPow: return Node(MathPrecision.FastPrefix + "Pow", 1, ("a", v[0]), ("b", v[1]));
                case GpuOp.FAtan2: return Node(MathPrecision.FastPrefix + "ATan2", 1, ("a", v[0]), ("b", v[1]));
                case GpuOp.Smoothstep: return Node("Smoothstep", 1, ("a", v[2]), ("b", v[0]), ("c", v[1]));
                case GpuOp.Remap:
                    // An empty source range gives 0, not the target's start.
                    if (v[1].Constant is { } range && (float)range[0] == (float)range[1]) return Number(0);
                    var mapped = VmFormula("Remap", v[0], Lane(v[1], 0), Lane(v[1], 1), Lane(v[2], 0), Lane(v[2], 1));
                    return v[1].Constant is null ? Multiply(mapped, NotZero(Subtract(Lane(v[1], 1), Lane(v[1], 0)))) : mapped;
                case GpuOp.Ease:
                    var ease = _builder.Node("Ease", Role(), ("type", "enum:74305ac1-91b2-4c33-8d44-00000000013a", EaseType(v[1].Constant![0])));
                    _builder.Wire(v[0].Source, ease, "t");
                    return new(new(ease, "value"), 1);
                case GpuOp.EaseSpeeds:
                    var speeds = _builder.Node("Ease", Role(), ("type", "enum:74305ac1-91b2-4c33-8d44-00000000013a", EaseSchema.Speeds));
                    _builder.Wire(v[0].Source, speeds, "t");
                    _builder.Wire(v[1].Source, speeds, EaseSchema.StartSpeed);
                    _builder.Wire(v[2].Source, speeds, EaseSchema.EndSpeed);
                    return new(new(speeds, "value"), 1);
                case GpuOp.Sin or GpuOp.Cos or GpuOp.Ceil or GpuOp.Round or GpuOp.Sign or GpuOp.Saturate:
                    return Node(op.ToString(), 1, ("a", v[0]));
                case GpuOp.FSin or GpuOp.FCos or GpuOp.FTan:
                    return Node(MathPrecision.FastPrefix + op.ToString()[1..], 1, ("a", v[0]));
                case GpuOp.Frac: return Node("Fraction", 1, ("a", v[0]));
                default: throw new InvalidDataException($"'{node.Name}' ({link.Name}): '{op}' has no node on the CPU.");
            }
        }

        /// <summary>#395: an operation that is no node, by its formula in Core/Shared/Vm/Formulas.lsl.</summary>
        private Value VmFormula(string name, params Value[] numbers) => VmFormulas.Make(name, numbers, (op, number, values) =>
            Make(new() { Op = op, Type = op is GpuOp.LessThan or GpuOp.GreaterThan ? GpuType.Bool : GpuType.Float, Value = [number] }, values));

        /// <summary>A number that is no type is Linear, on both sides.</summary>
        private static int EaseType(double type) => Math.Round(type, MidpointRounding.AwayFromZero) is >= 0 and <= EaseSchema.Speeds and var known ? (int)known : 0;

        private Value Lerp(int width, Value a, Value b, Value amount) =>
            Node(width == 1 ? "Lerp" : $"LerpVector{width}", width, ("a", a), ("b", b), ("c", amount));

        private Value Floor(Value a) => Node("Floor", 1, ("a", a), ("b", Number(1)));
        private Value NotZero(Value a) => Wide("Abs", Node("Sign", 1, ("a", a)));
        private Value Not(Value truth) => Subtract(Number(1), truth);
        /// <summary>1 when a is greater than b, else 0. Step gives 0 below its second input.</summary>
        private Value Greater(Value a, Value b) => Not(Node("Step", 1, ("a", b), ("b", a)));

        private Value Add(Value a, Value b) => Wide("Add", a, b);
        private Value Subtract(Value a, Value b) => Wide("Subtract", a, b);
        private Value Multiply(Value a, Value b) => Wide("Multiply", a, b);
        /// <summary>A node that exists for every width.</summary>
        private Value Wide(string kind, Value a, Value? b = null)
        {
            var name = a.Width == 1 ? kind : $"{kind}Vector{a.Width}";
            return b is null ? Node(name, a.Width, ("a", a)) : Node(name, a.Width, ("a", a), ("b", b));
        }

        private Value Node(string kind, int width, params (string Port, Value Value)[] inputs) =>
            new(_builder.Op(kind, Role(), [.. inputs.Select(input => (input.Port, input.Value.Source))]), width);

        private Value Number(params double[] value) => new(value.Length switch
        {
            1 => _builder.Float(Role(), value[0]),
            3 => _builder.Vector3(Role(), value),
            var width => new Source(_builder.Node($"FloatX{width}", Role(), ("value", $"vector{width}", value)), CameraLoweringBuilder.OutputPort($"FloatX{width}"))
        }, value.Length, value);

        private Value Widen(Value a, int width) => a.Width == width ? a
            : a.Constant is { } number ? Number([.. Enumerable.Repeat(number[0], width)])
            : Node($"ScalarToVector{width}", width, ("a", a));

        private Value Compose(Value[] lanes)
        {
            string[] ports = lanes.Length == 4 ? ["r", "g", "b", "a"] : ["x", "y", "z"];
            return Node($"ComposeVector{lanes.Length}", lanes.Length, [.. lanes.Select((lane, index) => (ports[index], lane))]);
        }

        private Value Lane(Value a, int lane)
        {
            if (a.Width == 1) return a;
            if (a.Constant is { } number) return Number(number[lane]);
            if (!_broken.TryGetValue(a.Source, out var id))
                _broken[a.Source] = id = _builder.Op($"BreakVector{a.Width}", Role(), ("a", a.Source)).Node;
            return new(new(id, ((string[])["x", "y", "z", "w"])[lane]), 1);
        }
    }
}
