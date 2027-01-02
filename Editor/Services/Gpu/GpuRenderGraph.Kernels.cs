using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Gpu;

/// <summary>#360: the same translations for the nodes of a Graph Group in a Spawn or Update kernel (GpuKernelGroups).</summary>
public static partial class GpuRenderGraph
{
    /// <summary>
    /// The operators of <paramref name="graph"/>, without groups or reroutes. <paramref name="sources"/>: the nodes that stand for a
    /// value of the kernel. Returns the operators and, for each of <paramref name="sinks"/>, the one that has its value.
    /// </summary>
    internal static (IReadOnlyList<GpuNode> Nodes, IReadOnlyDictionary<Guid, string> Values) TranslateKernelNodes(GraphNodeSnapshot group, GraphSnapshot graph,
        string prefix, IReadOnlyDictionary<Guid, (string Node, GpuType Type)> sources, IReadOnlyDictionary<Guid, GpuType> sinks) =>
        new GpuRenderKernelBuilder(group, kernelPrefix: prefix).BuildKernelNodes(graph, sources, sinks);

    private sealed partial class GpuRenderKernelBuilder
    {
        public (IReadOnlyList<GpuNode>, IReadOnlyDictionary<Guid, string>) BuildKernelNodes(GraphSnapshot graph,
            IReadOnlyDictionary<Guid, (string Node, GpuType Type)> sources, IReadOnlyDictionary<Guid, GpuType> sinks)
        {
            foreach (var (node, type) in sources.Values) _types[node] = type;
            var values = new Dictionary<(Guid, string), string>();
            var results = new Dictionary<Guid, string>();
            foreach (var node in Order(graph, out var incoming))
            {
                var definition = GraphNodeDefinition.ByKind[node.Kind];
                _card = node.ContentCard?.ToString("N");
                var translation = new Translation(this, definition, node, PortType(node.PortType, node.Name), incoming[node.Id], values);
                if (sources.TryGetValue(node.Id, out var source))
                    translation.Output(source.Type == GpuType.Bool ? Emit(GpuOp.Select, GpuType.Float, [source.Node, Scalar(1), Scalar(0)])
                        : node.PortType == "Int32" ? Truncate(Coerce(source.Node, GpuType.Float)) : Coerce(source.Node, translation.Type));
                else Translate(translation, definition);
                if (sinks.TryGetValue(node.Id, out var wanted))
                    results[node.Id] = wanted == GpuType.Bool ? Emit(GpuOp.GreaterThan, GpuType.Bool, [values[(node.Id, "")], Scalar(0.5)]) : Coerce(values[(node.Id, "")], wanted);
            }
            return (_nodes, results);
        }

        private string Truncate(string value) => VmFormulas.Make("Truncate", [value], (op, number, inputs) => op == GpuOp.Constant ? Scalar(number)
            : Emit(op, op is GpuOp.LessThan or GpuOp.GreaterThan ? GpuType.Bool : GpuType.Float, inputs));

        /// <summary>In a kernel, a lane of a vector that was just made of numbers is that number.</summary>
        private string? Lane(string vector, int index) => IsKernel && _nodes.FirstOrDefault(item => item.Id == vector) is { Op: GpuOp.Compose, Inputs: var lanes } &&
            lanes.Count == Width(_types[vector]) ? lanes[index] : null;

        /// <summary>The noises, in a kernel and in a Render Graph.</summary>
        private static void AddNoiseNodes(Action<Action<Translation>, ReadOnlySpan<string>> add)
        {
            foreach (var (name, op, type) in new[] { ("GradientNoise", GpuOp.GradientNoise3D, GpuType.Float), ("Fbm", GpuOp.Fbm, GpuType.Float), ("Turbulence", GpuOp.Turbulence, GpuType.Float), ("CurlNoise", GpuOp.CurlNoise, GpuType.Float3) })
                add(t => t.Output(t.Emit(type, op, t.Noise(op != GpuOp.GradientNoise3D))), [name]);
        }

        /// <summary>The Random nodes, in a kernel and in a Render Graph; ParticleRandomLowering gave those without a wire the particle's Seed.</summary>
        private static void AddRandomNodes(Action<Action<Translation>, ReadOnlySpan<string>> add)
        {
            add(t => t.Output(t.Range("min", "max", GpuType.Float, t.Random(0)), "value"), ["RandomFloat"]);
            add(t => t.Output(t.Range("min", "max", GpuType.Float3, t.Emit(GpuType.Float3, GpuOp.Compose, t.Random(0), t.Random(1), t.Random(2))), "value"), ["RandomVector3"]);
            add(t => t.Output(t.RandomInteger(), "value"), ["RandomInt"]);
            add(t => t.Output(Direction(t), "value"), ["RandomUnitSphere"]);
            add(t => t.Output(t.Emit(GpuType.Float3, GpuOp.Mul, Direction(t),
                t.Emit(GpuType.Float, GpuOp.Pow, t.Random(2), t.Scalar(1d / 3))), "value"), ["RandomInSphere"]);
        }

        /// <summary>The nodes that read the particle. In a Render Graph Render Particle does that.</summary>
        private static void AddKernelNodes(Action<Action<Translation>, ReadOnlySpan<string>> add)
        {
            void Add(string name, Action<Translation> translate) => add(t => { if (t.Builder.IsKernel) translate(t); else throw t.Missing(); }, [name]);
            Add("CpuParticleAge", t => t.Output(t.Builder.Attribute("Age", GpuType.Float)));
            Add("DeltaTime", t => t.Output(t.Builder.Emit(GpuOp.ReadUniform, GpuType.Float, uniform: "deltaTime"), "value"));
            Add("CpuParticleAttributesInput", StageInput);
            AddParticleNodes(Add);
            AddStageNodes(Add);
        }

        /// <summary>Core's randomSphereDirection: z = 2u - 1 of the first draw, the angle of the second.</summary>
        private static string Direction(Translation t)
        {
            string F(GpuOp op, params string[] inputs) => t.Emit(GpuType.Float, op, inputs);
            var z = F(GpuOp.Sub, F(GpuOp.Mul, t.Scalar(2), t.Random(0)), t.Scalar(1));
            var angle = F(GpuOp.Mul, t.Scalar(2 * Math.PI), t.Random(1));
            var radius = F(GpuOp.Sqrt, F(GpuOp.Max, t.Scalar(0), F(GpuOp.Sub, t.Scalar(1), F(GpuOp.Mul, z, z))));
            return t.Emit(GpuType.Float3, GpuOp.Compose, F(GpuOp.Mul, radius, F(GpuOp.Cos, angle)), F(GpuOp.Mul, radius, F(GpuOp.Sin, angle)), z);
        }

        // Particle Stage Input: the attributes that a GPU particle has under the same meaning.
        private static readonly (string Port, string Attribute, GpuType Type)[] StageAttributes =
        [
            ("position", "Position", GpuType.Float3), ("velocity", "Velocity", GpuType.Float3), ("color", "Color", GpuType.Float4), ("size", "Size", GpuType.Float2),
            ("life", "Lifetime", GpuType.Float), ("age", "Age", GpuType.Float), ("rotation", "Rotation", GpuType.Float), ("seed", "Seed", GpuType.UInt),
            // #562: these a GPU particle has when its list of attributes names them; the four goals come by themselves (GpuKernelGroups).
            ("home", GpuGoalLowering.HomeAttribute, GpuType.Float3), ("target", GpuGoalLowering.TargetAttribute, GpuType.Float3),
            ("sourceColor", GpuGoalLowering.SourceColorAttribute, GpuType.Float4), ("targetColor", GpuGoalLowering.TargetColorAttribute, GpuType.Float4),
            ("orientation", GpuOrientation.Attribute, GpuType.Float4), ("invMass", GpuConstraints.InvMassAttribute, GpuType.Float),
            ("restScale", GpuConstraints.RestScaleAttribute, GpuType.Float), ("tension", GpuConstraints.TensionAttribute, GpuType.Float)
        ];
        // Only the pins that are read; one that a GPU particle does not have is an error that names it.
        private static void StageInput(Translation t)
        {
            foreach (var port in t.ReadPorts)
                if (t.Builder._stage && StageValue(t, port) is { } value) t.Output(value, port); else
                if (StageAttributes.FirstOrDefault(item => item.Port == port) is { Port: not null } known) t.Output(t.Builder.Attribute(known.Attribute, known.Type), port);
                else if (ParticleAttributeSchema.Read(t.Node.Parameters).FirstOrDefault(item => ParticleAttributeSchema.PinId(item.Name) == port) is { } own) t.Output(t.Builder.Named(own.Name, own.Type, t.Node), port);
                else if (port is "stepDelta" or "id") t.Output(t.Builder.Emit(GpuOp.ReadUniform, GpuType.Float, uniform: port == "id" ? GpuBirthNumber.Uniform : "deltaTime"), port);
                else throw new InvalidDataException($"'{t.Node.Name}' reads '{port}', which a GPU particle does not have. Give the group an input pin and wire the attribute in.");
        }

        private static void EnumValue(Translation t) => t.Output(t.Source("value") is { } wired ? wired : t.Scalar(t.Default("value", 1)[0]));

        /// <summary>An Enum Select whose choice is not settled: every input is computed, as with a Select.</summary>
        private static void EnumSelect(Translation t, IReadOnlyList<GraphEnumValue> cases)
        {
            var selector = t.Source("selector") ?? throw new InvalidDataException($"'{t.Node.Name}' needs an Enum on its first pin.");
            var result = t.Source("default") is { } other ? t.Builder.Coerce(other, t.Type) : t.Builder.Constant(t.Type, t.Default("fallback", Width(t.Type)));
            foreach (var item in cases.Reverse())
            {
                var distance = t.Emit(GpuType.Float, GpuOp.Abs, t.Emit(GpuType.Float, GpuOp.Sub, selector, t.Scalar(item.Value)));
                var chosen = t.Source(GraphEnumBranchSchema.CasePortId(item.Value)) is { } value ? t.Builder.Coerce(value, t.Type) : t.Builder.Constant(t.Type, new double[Width(t.Type)]);
                result = t.Emit(GpuOp.Select, t.Emit(GpuType.Bool, GpuOp.LessThan, distance, t.Scalar(0.5)), chosen, result);
            }
            t.Output(result);
        }

        private sealed partial class Translation
        {
            /// <summary>The output pins of this node that a wire reads.</summary>
            public IReadOnlyList<string> ReadPorts => builder._read[node.Id];

            /// <summary>The random number <paramref name="unit"/> between two pins; between 0 and 1 it is that number itself.</summary>
            public string Range(string low, string high, GpuType result, string unit)
            {
                if (Source(low) is null && Source(high) is null && Default(low, Width(result)).All(value => value == 0) && Default(high, Width(result)).All(value => value == 1)) return unit;
                var from = Input(low, result);
                return Emit(result, GpuOp.Lerp, from, Input(high, result), unit);
            }

            /// <summary>One draw of a Random node, value for value the CPU's: stream = Node Seed x 65536 + lane (GpuRandom).</summary>
            public string Random(uint lane)
            {
                var stream = GpuRandom.NodeSeedStream((uint)Number("nodeSeed", GpuRandom.NodeSeedMax)) + lane;
                string[] inputs = [Whole("seed", calculated: true), Whole("sampleIndex", calculated: true)];
                return Emit(GpuType.Float, GpuOp.Random, stream == 0 ? inputs : [.. inputs, builder.Constant(GpuType.UInt, stream)]); // without a stream it is 0
            }

            /// <summary>Core's randomInteger: the operator rounds Min and Max down and draws until the number is fair.</summary>
            public string RandomInteger()
            {
                var stream = GpuRandom.NodeSeedStream((uint)Number("nodeSeed", GpuRandom.NodeSeedMax));
                var range = Source("min") is null && Source("max") is null ? builder.Constant(GpuType.Float2, Default("min", 1)[0], Default("max", 1)[0])
                    : Emit(GpuType.Float2, GpuOp.Compose, Input("min", GpuType.Float), Input("max", GpuType.Float));
                string[] inputs = [Whole("seed", calculated: true), Whole("sampleIndex", calculated: true), range];
                return Emit(GpuType.Float, GpuOp.RandomInteger, stream == 0 ? inputs : [.. inputs, builder.Constant(GpuType.UInt, stream)]);
            }

            /// <summary>The inputs of a noise. Seed and Octaves are whole numbers, so they cannot be computed in the kernel.</summary>
            public string[] Noise(bool octaves)
            {
                string[] place = [Input("position", GpuType.Float3), Whole("seed")];
                return octaves ? [.. place, builder.Constant(GpuType.Int, Number("octaves", 8)), Input("gain", GpuType.Float)] : place;
            }

            /// <summary><paramref name="calculated"/>: the operator takes a Float too and rounds it down itself.</summary>
            public string Whole(string port, bool calculated = false) => Source(port) is not { } source ? builder.Constant(GpuType.UInt, Number(port, uint.MaxValue))
                : builder._types[source] == GpuType.UInt ? source
                : builder._nodes.FirstOrDefault(item => item.Id == source) is { Op: GpuOp.Constant, Value: [var number] } ? builder.Constant(GpuType.UInt, WholeNumber(number, port, uint.MaxValue))
                : calculated && builder._types[source] == GpuType.Float ? source
                : throw new InvalidDataException($"'{node.Name}' takes a number or the particle's Seed on '{port}' in a GPU kernel, not a computed value.");

            private double Number(string port, double most) => Source(port) is { } source
                ? builder._nodes.FirstOrDefault(item => item.Id == source) is { Op: GpuOp.Constant, Value: [var number] } ? WholeNumber(number, port, most)
                    : throw new InvalidDataException($"'{node.Name}' takes a number on '{port}' in a GPU kernel, not a computed value.")
                : WholeNumber(Default(port, 1)[0], port, most);

            private double WholeNumber(double value, string port, double most) => value >= 0 && value <= most && value == Math.Floor(value) ? value
                : throw new InvalidDataException($"'{node.Name}': '{port}' must be a whole number from 0 to {most:0}.");
        }
    }
}
