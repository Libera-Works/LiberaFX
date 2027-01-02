using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Gpu;

/// <summary>#562, trial of step d: a whole stage of a Particle card, with the cards that write, as a kernel.</summary>
public static partial class GpuRenderGraph
{
    internal sealed record StageKernel(IReadOnlyList<GpuNode> Nodes, IReadOnlyList<AttributeWrite> Writes, IReadOnlyDictionary<string, GpuType> Attributes);

    internal static StageKernel TranslateStage(GraphNodeSnapshot particle, GraphSnapshot graph, string prefix, bool spawn, IReadOnlyDictionary<Guid, (string Node, GpuType Type)> sources) =>
        new GpuRenderKernelBuilder(particle, kernelPrefix: prefix).BuildStage(graph, spawn, sources);

    private sealed partial class GpuRenderKernelBuilder
    {
        private bool _stage;
        private readonly SortedDictionary<string, GpuType> _custom = new(StringComparer.Ordinal);

        private static bool IsCompare(GraphNodeSnapshot node) => GraphNodeDefinition.ByKind[node.Kind].TypeName == "Compare";

        private static bool IsSignal(GraphNodeSnapshot node, GraphNodeDefinition definition) => node.PortCategory == GraphPortCategory.Signal ||
            (definition.InputPorts ?? []).Any(port => port.Category == GraphPortCategory.Signal);

        public StageKernel BuildStage(GraphSnapshot graph, bool spawn, IReadOnlyDictionary<Guid, (string Node, GpuType Type)> sources)
        {
            _stage = true;
            foreach (var (node, type) in sources.Values) _types[node] = type;
            var values = new Dictionary<(Guid, string), string>();
            var order = Order(graph, out var incoming);
            var byId = graph.Nodes.ToDictionary(node => node.Id);
            Translation Of(GraphNodeSnapshot node) => new(this, GraphNodeDefinition.ByKind[node.Kind], node,
                node.PortCategory == GraphPortCategory.Signal || node.PortType is "Signal" or "Location" or "" ? GpuType.Float4 : PortType(node.PortType, node.Name), incoming[node.Id], values);
            foreach (var node in order)
            {
                var definition = GraphNodeDefinition.ByKind[node.Kind];
                _card = node.ContentCard?.ToString("N");
                if (sources.TryGetValue(node.Id, out var source)) { Of(node).Output(Coerce(source.Node, Of(node).Type)); continue; }
                if (!IsCompare(node) && IsSignal(node, definition)) continue;
                var t = Of(node);
                if (CpuParticleSchema.Name(node.Kind) == "Add" && t.Source("a") is { } seed && _types[seed] == GpuType.UInt) t.Output(Emit(GpuOp.Add, GpuType.UInt, [seed, t.Whole("b")]));
                else Translate(t, definition);
            }

            _card = null;
            // The cards that write, in the order the Signal reaches them. Every value was read before: the last write stays.
            var written = new Dictionary<string, string>(StringComparer.Ordinal);
            void Write(string attribute, GpuType type, string value, string? condition)
            {
                if (GpuParticleAttribute(attribute) is null) _custom[attribute] = type;
                value = Coerce(value, type);
                written[attribute] = condition is null ? value
                    : Emit(GpuOp.Select, type, [condition, value, written.GetValueOrDefault(attribute) ?? Attribute(attribute, type)]);
            }
            var next = graph.Connections.ToLookup(edge => edge.SourceNodeId);
            var steps = 0;
            var fired = new HashSet<GraphConnectionSnapshot>();
            void Follow(Guid from, string port, string? condition)
            {
                foreach (var edge in next[from])
                {
                    if ((edge.SourcePortId ?? port) != port) continue;
                    fired.Add(edge);
                    var node = byId[edge.TargetNodeId];
                    if (++steps > 4096) throw new InvalidDataException("The Signals of the stage run in a circle.");
                    Fire(node, Of(node), condition);
                    Follow(node.Id, "then", condition);
                }
            }
            void Fire(GraphNodeSnapshot node, Translation t, string? condition)
            {
                string Read(string attribute, GpuType type) => Attribute(attribute, type);
                switch (CpuParticleSchema.Name(node.Kind))
                {
                    case "CpuParticleAttributesOutput":
                        foreach (var edge in incoming[node.Id])
                            if (edge.TargetPortId is { } pin and not "signal")
                            {
                                var (attribute, type) = StageAttribute(pin) ?? Own(node, pin) ?? throw new InvalidDataException($"stage output pin '{pin}'");
                                Write(attribute, type, t.Input(pin, type), condition);
                            }
                        break;
                    case "CpuParticleSetPosition": Write("Position", GpuType.Float3, t.Input("value", GpuType.Float3), condition); break;
                    case "CpuParticleSetVelocity": Write("Velocity", GpuType.Float3, t.Input("value", GpuType.Float3), condition); break;
                    case "CpuParticleSetColor": Write("Color", GpuType.Float4, t.Input("value", GpuType.Float4), condition); break;
                    case "CpuParticleSetSize": Write("Size", GpuType.Float2, t.Input("value", GpuType.Float2), condition); break;
                    case "CpuParticleSetLife": Write("Lifetime", GpuType.Float, t.Input("value", GpuType.Float), condition); break;
                    case "CpuParticleSetAge": Write("Age", GpuType.Float, t.Input("value", GpuType.Float), condition); break;
                    case "CpuParticleCustomWrite": Write($"Custom_{t.Default("slot", 1)[0]:0}", GpuType.Float, t.Input("value", GpuType.Float), condition); break;
                    case ParticleAttributeSchema.SetKind:
                        var own = Named(node);
                        Write(own.Id, own.Type, t.Input("value", own.Type), condition);
                        break;
                    case "CpuParticleMove":
                        var delta = Emit(GpuOp.ReadUniform, GpuType.Float, uniform: "deltaTime");
                        var velocity = Emit(GpuOp.Add, GpuType.Float3, [Read("Velocity", GpuType.Float3), Emit(GpuOp.Mul, GpuType.Float3, [t.Input("acceleration", GpuType.Float3), delta])]);
                        Write("Velocity", GpuType.Float3, velocity, condition);
                        Write("Position", GpuType.Float3, Emit(GpuOp.Add, GpuType.Float3, [Read("Position", GpuType.Float3), Emit(GpuOp.Mul, GpuType.Float3, [velocity, delta])]), condition);
                        break;
                    case "CpuParticleSetMaterial":
                        var name = CpuParticleCompilation.ParameterText(node, "parameterName", "Parameter");
                        var kind = CpuParticleCompilation.ParameterText(node, "type", "Float");
                        var taken = PortType(kind, node.Name);
                        Write(MaterialValue(name, taken), taken, t.Input("value", taken), condition);
                        break;
                    case "CpuParticleEmitEvent":
                        Raw(new() { Op = GpuOp.EmitEvent, Type = GpuType.Float, Inputs = [condition is null ? Scalar(1) : Emit(GpuOp.Select, GpuType.Float, [condition, Scalar(1), Scalar(0)])] });
                        break;
                    default: throw new InvalidDataException($"signal card {CpuParticleSchema.Name(node.Kind)}");
                }
            }
            foreach (var entry in graph.Nodes.Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleStageEvent")) Follow(entry.Id, "then", null);
            foreach (var compare in order.Where(node => IsCompare(node) && next[node.Id].Any(edge => edge.SourcePortId == "event")))
            {
                var now = values[(compare.Id, "condition")];
                var condition = Emit(GpuOp.GreaterThan, GpuType.Bool, [now, Scalar(0.5)]);
                if (!spawn && Of(compare).Default("mode", 1)[0] == 0)
                {
                    // Edge: only in the step in which it becomes true. The particle remembers the step before.
                    var memory = "Edge_" + compare.Id.ToString("N")[..8];
                    var before = Attribute(memory, GpuType.Float);
                    Write(memory, GpuType.Float, now, null);
                    condition = Emit(GpuOp.GreaterThan, GpuType.Bool, [Emit(GpuOp.Sub, GpuType.Float, [now, before]), Scalar(0.5)]);
                }
                Follow(compare.Id, "event", condition);
            }
            foreach (var edge in graph.Connections)
            {
                var from = GraphNodeDefinition.ByKind[byId[edge.SourceNodeId].Kind];
                var signal = byId[edge.SourceNodeId].PortCategory == GraphPortCategory.Signal || from.OutputPorts?.FirstOrDefault(port => port.Id == edge.SourcePortId)?.Category == GraphPortCategory.Signal;
                if (signal && !fired.Contains(edge)) throw new InvalidDataException($"a Signal from {from.TypeName}");
            }
            return new(_nodes, [.. written.Select((item, index) => new AttributeWrite($"w{index}", item.Key, item.Value))], _custom);
        }

        private static GpuType? GpuParticleAttribute(string name) => name switch
        {
            "Position" or "Velocity" => GpuType.Float3, "Color" => GpuType.Float4, "Size" => GpuType.Float2, "Lifetime" or "Age" or "Rotation" => GpuType.Float, _ => null
        };

        // The pins of the stage cards. A CPU particle keeps the lower ones in channels, a GPU particle as attributes.
        private static (string, GpuType)? StageAttribute(string pin) => pin switch
        {
            "position" => ("Position", GpuType.Float3), "velocity" => ("Velocity", GpuType.Float3), "color" => ("Color", GpuType.Float4), "size" => ("Size", GpuType.Float2),
            "life" => ("Lifetime", GpuType.Float), "age" => ("Age", GpuType.Float), "rotation" => ("Rotation", GpuType.Float),
            "orientation" => ("Orientation", GpuType.Float4), "location" => ("Location", GpuType.Float4), "target" => ("Target", GpuType.Float3), "targetColor" => ("TargetColor", GpuType.Float4),
            "home" => ("Home", GpuType.Float3), "sourceColor" => ("SourceColor", GpuType.Float4),
            "invMass" => ("InvMass", GpuType.Float), "restScale" => ("RestScale", GpuType.Float), "tension" => ("Tension", GpuType.Float),
            _ when pin.StartsWith("custom", StringComparison.Ordinal) && int.TryParse(pin.AsSpan(6), out var slot) => ($"Custom_{slot}", GpuType.Float),
            _ => null
        };

        /// <summary>A value for the material is an attribute with the parameter's name: the material finds it by that.</summary>
        private string MaterialValue(string name, GpuType type) => ParticleAttributeSchema.Read(renderer.Parameters).All(own => own.Name != name) ? GpuKernelGroups.AttributeId(name, type)
            : throw new InvalidDataException($"a custom attribute and a material parameter that it sets are both named '{name}'. Give the attribute another name.");

        private static (string Id, GpuType Type) Named(GraphNodeSnapshot node) => ParticleAttributeSchema.NameOf(node.Parameters) is { Length: > 0 } name
            ? GpuKernelGroups.AttributeType(ParticleAttributeSchema.TypeOf(node.Parameters)) is var type ? (GpuKernelGroups.AttributeId(name, type), type) : default
            : throw new InvalidDataException($"'{node.Name}' names no custom attribute: choose one of its particle's.");

        private static (string, GpuType)? Own(GraphNodeSnapshot node, string pin) => ParticleAttributeSchema.Read(node.Parameters)
            .FirstOrDefault(item => ParticleAttributeSchema.PinId(item.Name) == pin) is { } own ? (GpuKernelGroups.AttributeId(own.Name, GpuKernelGroups.AttributeType(own.Type)), GpuKernelGroups.AttributeType(own.Type)) : null;

        private string StageRead(string attribute, GpuType type)
        {
            if (GpuParticleAttribute(attribute) is null) _custom[attribute] = type;
            return Attribute(attribute, type);
        }

        private static string? StageValue(Translation t, string port) => (StageAttribute(port) ?? Own(t.Node, port)) is var (attribute, type) ? t.Builder.StageRead(attribute, type) : null;

        private static string StageNamed(Translation t) => t.Builder.StageRead(Named(t.Node).Id, Named(t.Node).Type);

        private static void AddStageNodes(Action<string, Action<Translation>> add)
        {
            void Add(string name, Action<Translation> translate) => add(name, t => { if (t.Builder._stage) translate(t); else throw t.Missing(); });
            Add("CpuParticlePosition", t => t.Output(t.Builder.Attribute("Position", GpuType.Float3)));
            Add("CpuParticleVelocity", t => t.Output(t.Builder.Attribute("Velocity", GpuType.Float3)));
            Add("CpuParticleColor", t => t.Output(t.Builder.Attribute("Color", GpuType.Float4)));
            Add("CpuParticleSize", t => t.Output(t.Builder.Attribute("Size", GpuType.Float2)));
            Add("CpuParticleLife", t => t.Output(t.Builder.Attribute("Lifetime", GpuType.Float)));
            Add("CpuParticleStepDelta", t => t.Output(t.Builder.Emit(GpuOp.ReadUniform, GpuType.Float, uniform: "deltaTime")));
            Add("CpuParticleSeed", t => t.Output(t.Builder.Attribute("Seed", GpuType.UInt)));
            Add("CpuParticleCustomRead", t => t.Output(t.Builder.StageRead($"Custom_{t.Default("slot", 1)[0]:0}", GpuType.Float)));
            Add("CpuParticleReadById", t =>
            {
                var id = t.Input("id", GpuType.Float);
                foreach (var port in t.ReadPorts.Where(port => port != "found"))
                {
                    var (attribute, type) = StageAttribute(port) ?? Own(t.Node, port) ?? throw new InvalidDataException($"'{t.Node.Name}' reads '{port}', which no particle has.");
                    if (GpuParticleAttribute(attribute) is null) t.Builder._custom[attribute] = type;
                    t.Output(t.Builder.Raw(new() { Op = GpuOp.ReadAttributeById, Type = type, Attribute = attribute, Inputs = [id] }), port);
                }
                if (t.ReadPorts.Contains("found")) t.Output(t.Emit(GpuType.Float, GpuOp.Select, t.Builder.Raw(new() { Op = GpuOp.ReadParticleFound, Type = GpuType.Bool, Inputs = [id] }), t.Scalar(1), t.Scalar(0)), "found"); // a Bool is the number 0 or 1 here
            });
            string Turn(Translation t, string draw, GpuOp op) => t.Emit(GpuType.Float, op, t.Emit(GpuType.Float, GpuOp.Mul, draw, t.Scalar(2 * Math.PI)));
            Add("CpuParticleEmitterRuntimeSphere", t => Shape(t, "radius", draw =>
            {
                string F(GpuOp op, params string[] inputs) => t.Emit(GpuType.Float, op, inputs);
                var z = F(GpuOp.Sub, F(GpuOp.Mul, t.Scalar(2), draw(0)), t.Scalar(1));
                var radial = F(GpuOp.Sqrt, F(GpuOp.Max, F(GpuOp.Sub, t.Scalar(1), F(GpuOp.Mul, z, z)), t.Scalar(0)));
                var direction = t.Emit(GpuType.Float3, GpuOp.Compose, F(GpuOp.Mul, Turn(t, draw(1), GpuOp.Cos), radial), F(GpuOp.Mul, Turn(t, draw(1), GpuOp.Sin), radial), z);
                return t.Emit(GpuType.Float3, GpuOp.Mul, direction, F(GpuOp.Pow, draw(2), t.Scalar(1d / 3)));
            }));
            Add("CpuParticleEmitterRuntimeBox", t => Shape(t, "extent", draw => t.Emit(GpuType.Float3, GpuOp.Compose, [.. Enumerable.Range(0, 3).Select(axis =>
                t.Emit(GpuType.Float, GpuOp.Sub, t.Emit(GpuType.Float, GpuOp.Mul, draw((uint)axis), t.Scalar(2)), t.Scalar(1)))])));
            Add("CpuParticleEmitterRuntimeCircle", t => Shape(t, "radius", draw => t.Emit(GpuType.Float3, GpuOp.Compose, Turn(t, draw(0), GpuOp.Cos), Turn(t, draw(0), GpuOp.Sin), t.Scalar(0))));
        }

        // The places in a shape that has a formula, with the CPU's random numbers (GpuEmitterShapeLowering).
        private static void Shape(Translation t, string size, Func<Func<uint, string>, string> place)
        {
            string Draw(uint stream) => t.Emit(GpuType.Float, GpuOp.Random, t.Builder.Attribute("Seed", GpuType.UInt), t.Builder.Constant(GpuType.UInt, GpuRandom.ShapeSample), t.Builder.Constant(GpuType.UInt, stream));
            var offset = t.Emit(GpuType.Float3, GpuOp.Mul, place(Draw), t.Input(size, GpuType.Float3));
            t.Output(t.Emit(GpuType.Float3, GpuOp.Add, t.Input("center", GpuType.Float3), offset), "value");
            if (t.ReadPorts.Contains("")) t.Output(t.Emit(GpuType.Float3, GpuOp.Add, t.Input("center", GpuType.Float3), offset), "");
            if (t.ReadPorts.Contains("normal")) t.Output(t.Emit(GpuType.Float3, GpuOp.Normalize, offset), "normal");
        }
    }
}
