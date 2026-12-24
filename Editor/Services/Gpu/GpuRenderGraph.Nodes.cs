using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Gpu;

/// <summary>#319: how each node of a Render Graph becomes GPU operators, looked up by the node's type.</summary>
public static partial class GpuRenderGraph
{
    private sealed partial class GpuRenderKernelBuilder
    {
        /// <summary>One node being translated: its connected inputs, and where its outputs go.</summary>
        private sealed partial class Translation(GpuRenderKernelBuilder builder, GraphNodeDefinition definition, GraphNodeSnapshot node, GpuType type,
            IReadOnlyList<GraphConnectionSnapshot> incoming, Dictionary<(Guid, string), string> values)
        {
            public GpuRenderKernelBuilder Builder => builder;
            public GraphNodeSnapshot Node => node;
            /// <summary>The node's type: its bare name for a LIBERA FX node, with the namespace for a project's.</summary>
            public string Name { get; } = definition.Namespace == "LiberaFx" ? definition.TypeName : definition.QualifiedName;
            public GpuType Type => type;

            public string? Source(string? port)
            {
                GraphConnectionSnapshot? edge = null;
                foreach (var candidate in incoming)
                {
                    if (candidate.TargetPortId != port) continue;
                    if (edge is not null) throw new InvalidDataException($"'{node.Name}' has multiple connections to one input.");
                    edge = candidate;
                }
                if (edge is null) return null;
                if (values.TryGetValue((edge.SourceNodeId, edge.SourcePortId ?? ""), out var value) ||
                    edge.SourcePortId is null && values.TryGetValue((edge.SourceNodeId, ""), out value))
                    return value;
                throw new InvalidDataException($"'{node.Name}' reads an output that is not available on the GPU.");
            }

            public string Input(string port, GpuType expected) => Source(port) is { } source ? builder.Coerce(source, expected)
                : builder.Constant(expected, Default(port, Width(expected)));
            public string Input(string port) => Input(port, type);

            /// <summary>The type of an input port; one that names none has the node's.</summary>
            public GpuType InputType(string port)
            {
                foreach (var input in definition.InputPorts ?? [])
                    if (input.Id == port) return input.PortType is { } own && own != definition.PortType ? PortType(own, node.Name) : type;
                return type;
            }

            public void Output(string value, string? port = null)
            {
                values[(node.Id, port ?? "")] = value;
                if (port is null)
                    foreach (var output in definition.OutputPorts ?? [])
                        values[(node.Id, output.Id)] = value;
            }

            public InvalidDataException Missing() => new($"'{node.Name}' ({definition.Name}) has no GPU translation; " +
                $"it is not usable in {NodeAvailability.PlaceName(NodePlace.GpuRender)}.");

            public double[] Default(string port, int width) => GpuRenderKernelBuilder.Default(definition, node, port, width);
            public string Scalar(double value) => builder.Scalar(value);
            public string Emit(GpuOp op, params string[] inputs) => builder.Emit(op, type, inputs);
            public string Emit(GpuType result, GpuOp op, params string[] inputs) => builder.Emit(op, result, inputs);
        }

        /// <summary>One operator over these input ports, each in the port's own type.</summary>
        private static Action<Translation> Operator(GpuOp op, string[] ports) => t =>
        {
            var inputs = new string[ports.Length];
            for (var index = 0; index < ports.Length; index++) inputs[index] = t.Input(ports[index], t.InputType(ports[index]));
            t.Output(t.Emit(op, inputs));
        };
        /// <summary>#328: a node of the project that is an operator of a pack; its formula is put in place by GpuRenderKernel.Compile.</summary>
        private static void PackOperator(Translation t, GraphNodeDefinition definition, PackNodeLink link)
        {
            var (inputs, output) = PackNodes.Ports(definition, link);
            t.Output(t.Emit(output.Type, link.Operator.Descriptor.Op, [.. inputs.Select(input => t.Input(input.Port, input.Type))]));
        }
        private static Action<Translation> Constant(double value) => t => t.Output(t.Scalar(value));
        /// <summary>#395: a node whose formula the GPU has no instruction for; its input ports are a, b, c.</summary>
        private static void VmFormula(Translation t)
        {
            var inputs = Enumerable.Range(0, VmFormulas.InputCount(t.Name)).Select(index => t.Input($"{(char)('a' + index)}")).ToArray();
            t.Output(VmFormulas.Make(t.Name, inputs, (op, number, values) => op == GpuOp.Constant ? t.Scalar(number)
                : t.Emit(op is GpuOp.LessThan or GpuOp.GreaterThan ? GpuType.Bool : t.Type, op, values)));
        }
        private static Action<Translation> Uniform(string name, GpuType type) => t => t.Output(t.Builder.Emit(GpuOp.ReadUniform, type, uniform: name));

        /// <summary>Not in a Custom Topology of GPU particles, whose kernel has no such uniforms.</summary>
        private static Action<Translation> NotInTopology(Action<Translation> translate) => t =>
        {
            if (t.Builder.IsTopology)
                throw new InvalidDataException($"'{t.Node.Name}' is not available in a GPU Custom Topology ('{t.Builder.RendererName}').");
            translate(t);
        };

        private static readonly Dictionary<string, Action<Translation>> Translations = CreateTranslations();

        private static Dictionary<string, Action<Translation>> CreateTranslations()
        {
            var table = new Dictionary<string, Action<Translation>>(StringComparer.Ordinal);
            void Add(Action<Translation> translate, params ReadOnlySpan<string> names)
            {
                foreach (var name in names) table.Add(name, translate);
            }
            // A node that is one operator: "renderNodes" in Converter/Gpu.Nodes/operators.json. Below: the nodes that are more.
            foreach (var (name, op, ports) in GpuOperationRegistry.RenderNodes()) Add(Operator(op, ports), name);
            Add(Constants, "Float", "FloatX2", "FloatX3", "FloatX4", "Color", "Bool"); // #359: a Bool is the number 0 or 1 here
            Add(t => t.Output(t.Input("a", GpuType.Float)), "BoolToFloat", "LogicRuntimeBool");
            Add(t =>
            {
                var below = t.Emit(GpuType.Bool, GpuOp.LessThan, t.Input("number", GpuType.Float), t.Input("limit", GpuType.Float));
                t.Output(t.Emit(GpuOp.Select, below, t.Input("below"), t.Input("reached")));
            }, "LogicRuntimeSelectFloat", "LogicRuntimeSelectVector2", "LogicRuntimeSelectVector3", "LogicRuntimeSelectVector4", "LogicRuntimeSelectColor");
            Add(Constant(Math.PI), "PI");
            Add(Constant(2 * Math.PI), "TwoPI");
            // #395: Core/Shared/Vm/Formulas.lsl says what these are, for the CPU and here.
            foreach (var name in (string[])["DegToRad", "RadToDeg", "Tan", "Truncate", "InverseLerp", "Step", "Exp2", "Log10", "Floor", "Mad"]) Add(VmFormula, name);
            Add(t => t.Output(t.Default("type", 1)[0] == EaseSchema.Speeds
                ? t.Emit(GpuType.Float, GpuOp.EaseSpeeds, t.Input("t", GpuType.Float), t.Input(EaseSchema.StartSpeed, GpuType.Float), t.Input(EaseSchema.EndSpeed, GpuType.Float))
                : t.Emit(GpuType.Float, GpuOp.Ease, t.Input("t", GpuType.Float), t.Scalar(t.Default("type", 1)[0]))), "Ease");

            Add(Curve, "FloatFCurve");
            AddKernelNodes(Add);
            Add(Uniform("time", GpuType.Float), "Time"); // #368: of the effect, for CPU particles too
            // #109: the same tier select as GPU programs, on the render-graph qualityTier uniform (slot 22).
            Add(NotInTopology(t => t.Output(t.Builder.Emit(GpuOp.Scalability, GpuType.Float,
                value: new[] { "low", "medium", "high", "ultra", "cinematic" }.Select(tier => t.Default(tier, 1)[0]).ToArray()))), "Scalability");
            Add(NotInTopology(Uniform(GpuScalabilityLowering.TierUniform, GpuType.Float)), "QualityTier");
            Add(NotInTopology(t => // #290
            {
                foreach (var (port, uniform) in GpuFinishUniforms.Ports)
                    t.Output(t.Builder.Emit(GpuOp.ReadUniform, GpuType.Float, uniform: uniform), port);
            }), "FinishState");

            for (var width = 2; width <= 4; width++)
            {
                var vector = Vector(width);
                Add(t =>
                {
                    var value = t.Input("a", vector);
                    string[] ports = ["x", "y", "z", "w"];
                    for (var lane = 0; lane < Width(vector); lane++) t.Output(t.Builder.Component(value, lane), ports[lane]);
                }, $"BreakVector{width}");
            }
            Add(t => t.Output(t.Builder.Coerce(t.Input("a", GpuType.Float), t.Type)), "ScalarToVector2", "ScalarToVector3", "ScalarToVector4");
            Add(t => t.Output(t.Builder.Coerce(t.Input("a", Vector(t.Name[6] - '0')), t.Type, t.Default("fill", 1)[0])),
                "Vector2ToVector3", "Vector2ToVector4", "Vector3ToVector4");
            Add(t => t.Output(t.Builder.Coerce(t.Input("a", Vector(t.Name[6] - '0')), t.Type)),
                "Vector3ToVector2", "Vector4ToVector2", "Vector4ToVector3");
            Add(t => t.Output(t.Input("a", GpuType.Float4)), "ColorToVector4", "Vector4ToColor");
            // #182: Decompose Transform's row form (GraphMatrixLowering) is the interpreter's opcode 66 per output.
            for (var output = 0; output < GpuOperationRegistry.DecomposeOutputs.Count; output++)
            {
                var (selector, id) = (output, GpuOperationRegistry.DecomposeOutputs[output]);
                Add(t => t.Output(t.Builder.Emit(GpuOp.DecomposeTransform, GpuOperationRegistry.DecomposeType(selector),
                        Enumerable.Range(0, 4).Select(row => t.Input($"row{row}", GpuType.Float4)).ToArray(), component: selector)),
                    $"MatrixRuntimeDecompose{char.ToUpperInvariant(id[0])}{id[1..]}");
            }
            return table;
        }

        private static void Constants(Translation t) => t.Output(t.Source(null) is { } connected ? t.Builder.Coerce(connected, t.Type)
            : t.Builder.Constant(t.Type, t.Default("value", Width(t.Type))));

        // #151 2b: a CPU sprite's F-Curve reads what the CPU VM reads: the same table (#270, one CurveLut instruction with the
        // same lookup), or with the table off its keys (LbVfxRuntimeValueInternal.h evaluateCurve), in float.
        private static void Curve(Translation t)
        {
            if (!t.Builder.IsCpuParticles && !t.Builder.IsKernel) throw t.Missing();
            if (t.Node.Curve is null) throw new InvalidDataException($"Node '{t.Node.Name}' has no F-Curve data.");
            // A curve that stays level is a number: the standard modules have one until an author draws another.
            if (t.Builder.IsKernel && t.Node.Curve.Keys is { Count: > 0 } keys && keys.All(key => key.Value == keys[0].Value && key is { InSlope: 0, OutSlope: 0 })) { t.Output(t.Scalar(keys[0].Value)); return; }
            var time = t.Source("time") is { } source ? t.Builder.Coerce(source, GpuType.Float)
                : t.Builder.Emit(GpuOp.ReadUniform, GpuType.Float, uniform: "time"); // #389: without a wire as a Time node
            var settings = CurveLutSettings.Current.For(t.Node);
            t.Output(settings.Enabled ? t.Builder.CurveTable(FCurveLut.Bake(t.Node.Curve, settings.Samples, settings.Bits), time)
                : t.Builder.CurveFromKeys(FCurve.ExpandWeightedCurves(t.Node.Curve.Keys), time));
        }
    }
}
