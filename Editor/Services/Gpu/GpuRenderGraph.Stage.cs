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
                if (sources.TryGetValue(node.Id, out var source)) { Of(node).Output(Coerce(source.Node, Of(node).Type)); continue; }
                if (!IsCompare(node) && IsSignal(node, definition)) continue;
                Translate(Of(node), definition);
            }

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
                                var (attribute, type) = StageAttribute(pin) ?? throw new InvalidDataException($"stage output pin '{pin}'");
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
                        Write("Material_" + name, taken, t.Input("value", taken), condition);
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
            if (spawn && !written.ContainsKey("Lifetime")) Write("Lifetime", GpuType.Float, Scalar(2), null); // what a CPU particle starts with; a GPU particle has 1
            return new(_nodes, [.. written.Select((item, index) => new AttributeWrite($"w{index}", item.Key, item.Value))], _custom);
        }

        private string Raw(GpuNode node)
        {
            var id = NextId();
            _nodes.Add(node with { Id = id });
            _types[id] = node.Type;
            return id;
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

        private string StageRead(string attribute, GpuType type)
        {
            if (GpuParticleAttribute(attribute) is null) _custom[attribute] = type;
            return Attribute(attribute, type);
        }

        private static string? StageValue(Translation t, string port) => StageAttribute(port) is var (attribute, type) ? t.Builder.StageRead(attribute, type) : null;

        private static void AddStageNodes(Action<string, Action<Translation>> add)
        {
            void Add(string name, Action<Translation> translate) => add(name, t => { if (t.Builder._stage) translate(t); else throw t.Missing(); });
            Add("CpuParticlePosition", t => t.Output(t.Builder.Attribute("Position", GpuType.Float3)));
            Add("CpuParticleVelocity", t => t.Output(t.Builder.Attribute("Velocity", GpuType.Float3)));
            Add("CpuParticleColor", t => t.Output(t.Builder.Attribute("Color", GpuType.Float4)));
            Add("CpuParticleSize", t => t.Output(t.Builder.Attribute("Size", GpuType.Float2)));
            Add("CpuParticleLife", t => t.Output(t.Builder.Attribute("Lifetime", GpuType.Float)));
            Add("CpuParticleStepDelta", t => t.Output(t.Builder.Emit(GpuOp.ReadUniform, GpuType.Float, uniform: "deltaTime")));
            Add("CpuParticleId", t => t.Output(t.Builder.Emit(GpuOp.ReadUniform, GpuType.Float, uniform: "particleId")));
            Add("CpuParticleSpawnIndex", t => t.Output(t.Builder.Emit(GpuOp.ReadUniform, GpuType.Float, uniform: "spawnIndex")));
            Add("CpuParticleSeed", t => t.Output(t.Builder.Attribute("Seed", GpuType.UInt)));
            Add("CpuParticleCustomRead", t => t.Output(t.Builder.StageRead($"Custom_{t.Default("slot", 1)[0]:0}", GpuType.Float)));
            Add("CpuParticleIntegrateMotion", t =>
            {
                var delta = t.Input("delta", GpuType.Float);
                string V(GpuOp op, string a, string b) => t.Emit(GpuType.Float3, op, a, b);
                var velocity = V(GpuOp.Add, t.Input("velocity", GpuType.Float3), V(GpuOp.Mul, t.Input("acceleration", GpuType.Float3), delta));
                t.Output(velocity, "velocity");
                t.Output(V(GpuOp.Add, t.Input("position", GpuType.Float3), V(GpuOp.Mul, velocity, delta)), "position");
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
            Add("Compare", t =>
            {
                string a = t.Input("a", GpuType.Float), b = t.Input("b", GpuType.Float), one = t.Scalar(1), none = t.Scalar(0);
                string If(GpuOp op, string yes, string no) => t.Emit(GpuType.Float, GpuOp.Select, t.Emit(GpuType.Bool, op, a, b), yes, no);
                t.Output((int)t.Default("operation", 1)[0] switch
                {
                    0 => If(GpuOp.LessThan, one, none), 1 => If(GpuOp.GreaterThan, none, one), 2 => If(GpuOp.LessThan, none, If(GpuOp.GreaterThan, none, one)),
                    3 => If(GpuOp.LessThan, one, If(GpuOp.GreaterThan, one, none)), 4 => If(GpuOp.LessThan, none, one), _ => If(GpuOp.GreaterThan, one, none)
                }, "condition");
            });
            Add("PointSetCount", t => t.Output(PointCount(t, CpuParticleCompilation.ParameterText(t.Node, "pointSet", "").Trim(), CpuParticleCompilation.ParameterText(t.Node, "domain", "vertex") == "vertex" ? 0 : 1)));
            Add("CollidePlane", t => Collide(t, GpuCollideLowering.Plane, t.Input("point", GpuType.Float3), t.Input("normal", GpuType.Float3)));
            Add("CollideSphere", t => Collide(t, GpuCollideLowering.Sphere, t.Input("center", GpuType.Float3), t.Input("sphereRadius", GpuType.Float3)));
            Add("CollideBox", t => Collide(t, GpuCollideLowering.Box, t.Input("center", GpuType.Float3), t.Input("halfSize", GpuType.Float3)));
            Add("CollideSceneDepth", t => throw new InvalidDataException("scene depth collision"));
            Add("CpuParticleWorldField", t =>
            {
                var field = CpuParticleCompilation.ParameterText(t.Node, "field", "").Trim();
                foreach (var port in t.ReadPorts)
                {
                    var selector = GpuWorldFields.Outputs[port.Length == 0 ? "influence" : port];
                    t.Output(t.Builder.Raw(new() { Op = GpuOp.WorldField, Type = GpuWorldFields.Type(selector), Inputs = [t.Builder.Attribute("Position", GpuType.Float3)], Resource = field, ComponentIndex = selector }), port);
                }
            });
            Add("PointSetSample", t =>
            {
                if (t.Source("pointSet") is not null) throw new InvalidDataException("a Point Set that comes by a wire");
                var domain = GpuPointSets.Domains.ToList().IndexOf(CpuParticleCompilation.ParameterText(t.Node, "domain", "surface"));
                var number = domain == 3 ? t.Default("duration", 1)[0] : t.Default("stream", 1)[0];
                var inputs = new List<string> { Index(t, domain) };
                if (GpuPointSets.IsCurvePick(domain) && (t.Source("curve") is not null || t.Default("curve", 1)[0] != 0)) inputs.Add(t.Input("curve", GpuType.Float));
                t.Output(t.Builder.Raw(new() { Op = GpuOp.PointSetSample, Type = GpuType.Float4, Inputs = inputs, Resource = CpuParticleCompilation.ParameterText(t.Node, "pointSet", "").Trim(),
                    ComponentIndex = domain, Value = domain == 3 || number != 0 ? [number] : [] }));
            });
            Add("PointSetRead", t =>
            {
                foreach (var port in t.ReadPorts)
                {
                    var column = GpuPointSets.Attributes.ToList().IndexOf(port);
                    t.Output(t.Builder.Raw(new() { Op = GpuOp.PointSetRead, Type = GpuPointSets.AttributeType(column), Inputs = [t.Input("location", GpuType.Float4)], ComponentIndex = column }), port);
                }
            });
            Add("PointSetReadAttribute", t => t.Output(t.Builder.Raw(new() { Op = GpuOp.PointSetRead, Type = GpuPointSets.UserType(PointAttributeReadSchema.Width(t.Node.Parameters)),
                Inputs = [t.Input("location", GpuType.Float4)], Resource = PointAttributeReadSchema.Name(t.Node.Parameters) })));
            Add("PointSetInfo", t =>
            {
                foreach (var port in t.ReadPorts)
                    t.Output(t.Builder.Raw(new() { Op = GpuOp.PointSetCount, Type = GpuType.Float, Resource = CpuParticleCompilation.ParameterText(t.Node, "pointSet", "").Trim(), ComponentIndex = port == "pointCount" ? 0 : 1 }), port);
            });
        }

        private static string PointCount(Translation t, string set, int domain) =>
            t.Builder.Emit(GpuOp.Add, GpuType.Float, [t.Builder.Raw(new() { Op = GpuOp.PointSetCount, Type = GpuType.Float, Resource = set, ComponentIndex = domain }), t.Scalar(0)]);

        // Index mode, as LowerIndexMode for the CPU.
        private static string Index(Translation t, int domain)
        {
            var index = t.Input("index", GpuType.Float);
            var mode = CpuParticleCompilation.ParameterText(t.Node, "indexMode", "wrap");
            if (mode == "wrap" || domain > 1 || t.Source("index") is null && t.Default("index", 1)[0] < 0) return index;
            string F(GpuOp op, params string[] inputs) => t.Emit(GpuType.Float, op, inputs);
            var count = PointCount(t, CpuParticleCompilation.ParameterText(t.Node, "pointSet", "").Trim(), domain);
            if (mode == "clamp") return F(GpuOp.Min, index, F(GpuOp.Sub, count, t.Scalar(1)));
            return F(GpuOp.Floor, F(GpuOp.Div, F(GpuOp.Mul, index, count), F(GpuOp.Max, PointCount(t, CpuParticleCompilation.ParameterText(t.Node, "fitTo", "").Trim(), domain), t.Scalar(1))));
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

        private static void Collide(Translation t, int shape, string center, string size)
        {
            var inside = shape != GpuCollideLowering.Plane && (t.Source("inside") is null ? t.Default("inside", 1)[0] > 0.5 : throw new InvalidDataException("Inside of a collision by a wire"));
            var settings = t.Emit(GpuType.Float3, GpuOp.Compose, t.Input("radius", GpuType.Float), t.Input("bounce", GpuType.Float), t.Input("friction", GpuType.Float));
            string[] inputs = [t.Input("position", GpuType.Float3), t.Input("velocity", GpuType.Float3), settings, center, size];
            foreach (var port in t.ReadPorts)
            {
                var selector = port switch { "velocity" => 1, "hit" => 2, _ => 0 };
                t.Output(t.Builder.Raw(new() { Op = GpuOp.CollideShape, Type = GpuCollideLowering.Type(selector), Inputs = [.. inputs], Value = [shape, inside ? 1 : 0], ComponentIndex = selector }), port);
            }
        }
    }
}
