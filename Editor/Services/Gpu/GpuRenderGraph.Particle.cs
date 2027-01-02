using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Gpu;

/// <summary>#562: what a GPU particle does with the world around it, its own attributes and its goal, in a Graph Group of a kernel too.</summary>
public static partial class GpuRenderGraph
{
    private sealed partial class GpuRenderKernelBuilder
    {
        private static void AddParticleNodes(Action<string, Action<Translation>> add)
        {
            add("CpuParticleSpawnIndex", t => t.Output(t.Builder.Emit(GpuOp.ReadUniform, GpuType.Float, uniform: "spawnIndex")));
            add("CpuParticleId", t => t.Output(t.Builder.Emit(GpuOp.ReadUniform, GpuType.Float, uniform: GpuBirthNumber.Uniform)));
            add("CpuParticleReadAttribute", t => t.Output(t.Builder._stage ? StageNamed(t) : t.Builder.Named(ParticleAttributeSchema.NameOf(t.Node.Parameters), ParticleAttributeSchema.TypeOf(t.Node.Parameters), t.Node)));
            add("CpuParticleIntegrateMotion", t =>
            {
                var delta = t.Input("delta", GpuType.Float);
                var velocity = t.Emit(GpuType.Float3, GpuOp.Add, t.Input("velocity", GpuType.Float3), t.Emit(GpuType.Float3, GpuOp.Mul, t.Input("acceleration", GpuType.Float3), delta));
                t.Output(velocity, "velocity");
                t.Output(t.Emit(GpuType.Float3, GpuOp.Add, t.Input("position", GpuType.Float3), t.Emit(GpuType.Float3, GpuOp.Mul, velocity, delta)), "position");
            });
            add("Compare", Compare);
            add("CollidePlane", t => Collide(t, GpuCollideLowering.Plane, t.Input("point", GpuType.Float3), t.Input("normal", GpuType.Float3)));
            add("CollideSphere", t => Collide(t, GpuCollideLowering.Sphere, t.Input("center", GpuType.Float3), t.Input("sphereRadius", GpuType.Float3)));
            add("CollideBox", t => Collide(t, GpuCollideLowering.Box, t.Input("center", GpuType.Float3), t.Input("halfSize", GpuType.Float3)));
            // #562: with what the camera sees, and with a surface of a Field: GpuWorldFieldBinding makes one of the two of it.
            add("CollideSceneDepth", t => CollideSurface(t, GpuSceneDepth.SlotId, t.Source("thickness") is null ? [t.Default("thickness", 1)[0]]
                : throw new InvalidDataException($"'{t.Node.Name}' takes a number as Thickness on the GPU, not a wire")));
            add("CollideField", t => CollideSurface(t, Text(t, "field") is { Length: > 0 } field ? field : throw new InvalidDataException($"'{t.Node.Name}' names no Field"), []));
            add("CpuParticleSpring", Spring);
            add("CpuParticleArrive", Arrive);
            add("CpuParticleWorldField", t =>
            {
                if (t.ReadPorts.Count == 0) return;
                var inputs = new List<string> { t.Source("position") is null ? t.Builder.Attribute("Position", GpuType.Float3) : t.Input("position", GpuType.Float3) };
                // #521: an Enabled that is on costs nothing; the operator asks the opposite, so that an input that is not there is no skip.
                if (t.Source("enabled") is not null) inputs.Add(t.Emit(GpuType.Bool, GpuOp.LessThan, t.Input("enabled", GpuType.Float), t.Scalar(0.5)));
                else if (t.Default("enabled", 1)[0] == 0) inputs.Add(t.Builder.Constant(GpuType.Bool, 1));
                foreach (var port in t.ReadPorts)
                {
                    var selector = GpuWorldFields.Outputs[port.Length == 0 ? "influence" : port];
                    t.Output(t.Builder.Raw(new() { Op = GpuOp.WorldField, Type = GpuWorldFields.Type(selector), Inputs = [.. inputs], Resource = Text(t, "field"), ComponentIndex = selector,
                        Search = t.Node.Id.ToString("N") }), port);
                }
            });
            add("PointSetCount", t => t.Output(Count(t, Set(t), Text(t, "domain", "vertex") == "vertex" ? 0 : 1)));
            add("PointSetInfo", t =>
            {
                foreach (var port in t.ReadPorts) t.Output(Count(t, Set(t), port == "pointCount" ? 0 : 1), port);
            });
            add("PointSetSample", t =>
            {
                var domain = GpuPointSets.Domains.ToList().IndexOf(Text(t, "domain", "surface"));
                var number = t.Default(domain == 3 ? "duration" : "stream", 1)[0];
                var inputs = new List<string> { PointIndex(t, domain) };
                if (GpuPointSets.IsCurvePick(domain) && (t.Source("curve") is not null || t.Default("curve", 1)[0] != 0)) inputs.Add(t.Input("curve", GpuType.Float));
                t.Output(t.Builder.Raw(new() { Op = GpuOp.PointSetSample, Type = GpuType.Float4, Inputs = inputs, Resource = Set(t), ComponentIndex = domain, Value = domain == 3 || number != 0 ? [number] : [] }));
            });
            add("PointSetRead", t =>
            {
                foreach (var port in t.ReadPorts)
                {
                    var column = GpuPointSets.Attributes.ToList().IndexOf(port);
                    t.Output(t.Builder.Raw(new() { Op = GpuOp.PointSetRead, Type = GpuPointSets.AttributeType(column), Inputs = [t.Input("location", GpuType.Float4)], ComponentIndex = column }), port);
                }
            });
            add("PointSetReadAttribute", t => t.Output(t.Builder.Raw(new() { Op = GpuOp.PointSetRead, Type = GpuPointSets.UserType(PointAttributeReadSchema.Width(t.Node.Parameters)),
                Inputs = [t.Input("location", GpuType.Float4)], Resource = PointAttributeReadSchema.Name(t.Node.Parameters) })));
        }

        private string Raw(GpuNode node)
        {
            var id = NextId();
            _emitted = true;
            _nodes.Add(node with { Id = id, Owner = _owner });
            _types[id] = node.Type;
            return id;
        }

        private static string Text(Translation t, string parameter, string standard = "") => CpuParticleCompilation.ParameterText(t.Node, parameter, standard).Trim();

        /// <summary>A Bool is the number 0 or 1 here.</summary>
        private string Number(string condition) => Emit(GpuOp.Select, GpuType.Float, [condition, Scalar(1), Scalar(0)]);

        /// <summary>An attribute that the author added to the particle.</summary>
        private string Named(string name, string type, GraphNodeSnapshot node) => name.Length == 0 ? throw new InvalidDataException($"'{node.Name}' names no attribute.")
            : type == "Bool" ? Number(Attribute(name, GpuType.Bool)) : Attribute(name, PortType(type, node.Name));

        // The numbers of ValueComparison; a number that is not one gives what the CPU's comparison gives.
        private static void Compare(Translation t)
        {
            string a = t.Input("a", GpuType.Float), b = t.Input("b", GpuType.Float), one = t.Scalar(1), none = t.Scalar(0);
            string If(GpuOp op, string yes, string no) => t.Emit(GpuType.Float, GpuOp.Select, t.Emit(GpuType.Bool, op, a, b), yes, no);
            t.Output((int)t.Default("operation", 1)[0] switch
            {
                0 => If(GpuOp.LessThan, one, none),
                1 => If(GpuOp.GreaterThan, none, one),
                2 => If(GpuOp.LessThan, none, If(GpuOp.GreaterThan, none, one)),
                3 => If(GpuOp.LessThan, one, If(GpuOp.GreaterThan, one, none)),
                4 => If(GpuOp.LessThan, none, one),
                _ => If(GpuOp.GreaterThan, one, none)
            }, "condition");
        }

        private static void Collide(Translation t, int shape, string center, string size)
        {
            var settings = t.Emit(GpuType.Float3, GpuOp.Compose, t.Input("radius", GpuType.Float), t.Input("bounce", GpuType.Float), t.Input("friction", GpuType.Float));
            string[] inputs = [t.Input("position", GpuType.Float3), t.Input("velocity", GpuType.Float3), settings, center, size];
            double? fromSize = t.Default("radiusFromSize", 1)[0] != 0 ? t.Default("sizeFactor", 1)[0] : null;
            var wired = shape == GpuCollideLowering.Plane ? null : t.Source("inside");
            foreach (var port in t.ReadPorts)
            {
                var selector = port switch { "velocity" => 1, "hit" => 2, _ => 0 };
                string Of(bool inside) => t.Builder.Raw(new() { Op = GpuOp.CollideShape, Type = GpuCollideLowering.Type(selector), Inputs = [.. inputs], Value = [shape, inside ? 1 : 0],
                    ComponentIndex = selector, RadiusFromSize = fromSize });
                t.Output(wired is null ? Of(shape != GpuCollideLowering.Plane && t.Default("inside", 1)[0] > 0.5)
                    : t.Emit(GpuCollideLowering.Type(selector), GpuOp.Select, t.Emit(GpuType.Bool, GpuOp.GreaterThan, wired, t.Scalar(0.5)), Of(true), Of(false)), port);
            }
        }

        private static void CollideSurface(Translation t, string surface, List<double> value)
        {
            var settings = t.Emit(GpuType.Float3, GpuOp.Compose, t.Input("radius", GpuType.Float), t.Input("bounce", GpuType.Float), t.Input("friction", GpuType.Float));
            string[] inputs = [t.Input("position", GpuType.Float3), t.Input("velocity", GpuType.Float3), settings];
            foreach (var port in t.ReadPorts)
            {
                var selector = port switch { "velocity" => 1, "hit" => 2, _ => 0 };
                t.Output(t.Builder.Raw(new() { Op = GpuOp.SceneCollide, Type = GpuSceneDepth.Type(GpuOp.SceneCollide, selector), Inputs = [.. inputs], Value = [.. value], Resource = surface,
                    ComponentIndex = selector, RadiusFromSize = t.Default("radiusFromSize", 1)[0] != 0 ? t.Default("sizeFactor", 1)[0] : null }), port);
            }
        }

        // The goals of a particle under the names of GpuGoalLowering. GpuKernelGroups declares those that a group reads.
        private static void Spring(Translation t)
        {
            if (t.Source("delta") is not null) throw new InvalidDataException($"'{t.Node.Name}' takes the time of the step itself in a GPU kernel. Take the wire off Delta.");
            var home = (int)Math.Round(t.Default("goal", 1)[0]) != 0;
            var velocity = t.Source("velocity") ?? t.Builder.Attribute("Velocity", GpuType.Float3);
            var acceleration = t.Emit(GpuType.Float3, GpuOp.Spring, t.Source("position") ?? t.Builder.Attribute("Position", GpuType.Float3), velocity,
                t.Source("target") ?? t.Builder.Attribute(home ? GpuGoalLowering.HomeAttribute : GpuGoalLowering.TargetAttribute, GpuType.Float3), t.Input("stiffness", GpuType.Float), t.Input("dampingRatio", GpuType.Float));
            t.Output(acceleration, "acceleration");
            if (t.ReadPorts.Contains("velocity"))
                t.Output(t.Emit(GpuType.Float3, GpuOp.Add, velocity, t.Emit(GpuType.Float3, GpuOp.Mul, acceleration, t.Builder.Emit(GpuOp.ReadUniform, GpuType.Float, uniform: "deltaTime"))), "velocity");
        }

        private static void Arrive(Translation t)
        {
            string Goal(string port, string attribute, GpuType type) => t.Source(port) ?? t.Builder.Attribute(attribute, type);
            var time = t.Source("time") ?? t.Builder.Attribute("Age", GpuType.Float);
            if (t.Source("time") is null && (int)Math.Round(t.Default("timeMode", 1)[0]) == 1)
                time = t.Emit(GpuType.Float, GpuOp.Div, time, t.Emit(GpuType.Float, GpuOp.Max, t.Builder.Attribute("Lifetime", GpuType.Float), t.Scalar(GpuGoalLowering.MinimumArrivalTime)));
            string arrival = t.Input("arrivalTime", GpuType.Float), ease = t.Scalar(t.Default("ease", 1)[0]);
            foreach (var port in t.ReadPorts)
                t.Output(port switch
                {
                    "progress" => t.Emit(GpuType.Float, GpuOp.ArriveProgress, time, arrival, ease),
                    "color" => t.Emit(GpuType.Float4, GpuOp.ArriveColor, Goal("startColor", GpuGoalLowering.SourceColorAttribute, GpuType.Float4),
                        Goal("targetColor", GpuGoalLowering.TargetColorAttribute, GpuType.Float4), time, arrival, ease),
                    _ => t.Emit(GpuType.Float3, GpuOp.Arrive, Goal("start", GpuGoalLowering.HomeAttribute, GpuType.Float3), Goal("target", GpuGoalLowering.TargetAttribute, GpuType.Float3), time, arrival, ease)
                }, port);
        }

        private static string Set(Translation t) => t.Source("pointSet") is null ? Text(t, "pointSet")
            : throw new InvalidDataException($"'{t.Node.Name}' needs the name of its Point Set in a GPU kernel; a wire cannot choose one while the effect plays.");

        // The count is a whole number of the shader; the sum makes it an ordinary one.
        private static string Count(Translation t, string set, int domain) => t.Builder.Emit(GpuOp.Add, GpuType.Float,
            [t.Builder.Raw(new() { Op = GpuOp.PointSetCount, Type = GpuType.Float, Resource = set, ComponentIndex = domain }), t.Scalar(0)]);

        // Index mode, as LowerIndexMode for the CPU.
        private static string PointIndex(Translation t, int domain)
        {
            var index = t.Input("index", GpuType.Float);
            var mode = Text(t, "indexMode", "wrap");
            if (mode == "wrap" || domain > 1 || t.Source("index") is null && t.Default("index", 1)[0] < 0) return index;
            string F(GpuOp op, params string[] inputs) => t.Emit(GpuType.Float, op, inputs);
            var count = Count(t, Set(t), domain);
            return mode == "clamp" ? F(GpuOp.Min, index, F(GpuOp.Sub, count, t.Scalar(1)))
                : F(GpuOp.Floor, F(GpuOp.Div, F(GpuOp.Mul, index, count), F(GpuOp.Max, Count(t, Text(t, "fitTo"), domain), t.Scalar(1))));
        }
    }
}
