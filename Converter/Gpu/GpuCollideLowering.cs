namespace LiberaFx.Converter.Gpu;

/// <summary>
/// Collide Shape (#167, docs/design/collide-shapes.md): a particle against a plane, a ball or an axis-aligned box,
/// without a Field. Inputs position, velocity, settings (radius, bounce, friction), center (plane point, ball or box
/// center) and size (plane normal, (ball radius, -, -) or box half size); Value = [shape, inside]; ComponentIndex
/// 0 position, 1 velocity, 2 hit (Float 0 or 1). An authoring operation: GpuCompiler.Lower replaces it with existing
/// typed math, so the engines need no new opcode. The steps are Runtime/Core/Collision/LbCollideNodes.cpp's (the CPU
/// Collide Plane / Sphere / Box nodes), and the response is the Scene Depth Collide's.
/// </summary>
public static class GpuCollideLowering
{
    public const int Plane = 0, Sphere = 1, Box = 2;
    private const double Epsilon = 1e-6;

    public static IReadOnlyList<string> Shapes { get; } = ["plane", "sphere", "box"];

    public static bool Valid(GpuNode node) =>
        node.ComponentIndex is >= 0 and <= 2 && node.Value.Count == 2 && node.Value[0] is Plane or Sphere or Box &&
        node.Value[1] is 0 or 1 && !(node.Value[0] == Plane && node.Value[1] == 1);

    public static GpuType Type(int selector) => selector == 2 ? GpuType.Float : GpuType.Float3;

    /// <summary>"shape[ inside]:output" (DSL and node labels), as "box inside:velocity".</summary>
    public static string Format(int shape, bool inside, int selector) =>
        Shapes[shape] + (inside ? " inside" : "") + ":" + GpuSceneDepth.CollideOutputs.First(pair => pair.Value == selector).Key;

    public static bool TryParse(string text, out int shape, out bool inside, out int selector)
    {
        var colon = text.LastIndexOf(':');
        var words = (colon < 0 ? text : text[..colon]).Trim().Split(' ', StringSplitOptions.RemoveEmptyEntries);
        var output = colon < 0 ? "position" : text[(colon + 1)..].Trim();
        shape = words.Length is 1 or 2 ? Array.IndexOf(Shapes.ToArray(), words[0]) : -1;
        inside = words.Length == 2 && words[1] == "inside";
        selector = GpuSceneDepth.CollideOutputs.TryGetValue(output, out var found) ? found : -1;
        return shape >= 0 && selector >= 0 && (words.Length == 1 || inside && shape != Plane);
    }

    public static GpuProgram Lower(GpuProgram program)
    {
        if (!program.Kernels.Any(kernel => kernel.Nodes.Any(node => node.Op == GpuOp.CollideShape))) return program;
        return program with { Kernels = program.Kernels.Select(LowerKernel).ToList() };
    }

    private sealed class Builder(KernelGraph kernel, IEnumerable<GpuNode> nodes)
    {
        private readonly HashSet<string> _used = kernel.Nodes.Select(node => node.Id)
            .Concat(kernel.Writes.Select(write => write.Id)).ToHashSet(StringComparer.Ordinal);
        private int _next;
        public List<GpuNode> Nodes { get; } = nodes.ToList();

        private string Id()
        {
            string value;
            do value = $"__gpuCollide_{_next++}";
            while (!_used.Add(value));
            return value;
        }

        public string Add(GpuOp op, GpuType type, string[] inputs, string? id = null, int? component = null)
        {
            var node = new GpuNode { Id = id ?? Id(), Op = op, Type = type, Inputs = inputs.ToList(), ComponentIndex = component };
            Nodes.Add(node);
            return node.Id;
        }

        public string Constant(GpuType type, params double[] value)
        {
            var node = new GpuNode { Id = Id(), Op = GpuOp.Constant, Type = type, Value = value.ToList() };
            Nodes.Add(node);
            return node.Id;
        }

        public string Float(GpuOp op, params string[] inputs) => Add(op, GpuType.Float, inputs);
        public string Vector(GpuOp op, params string[] inputs) => Add(op, GpuType.Float3, inputs);
        public string Less(string a, string b) => Add(GpuOp.LessThan, GpuType.Bool, [a, b]);
        public string Component(string vector, int index) => Add(GpuOp.Component, GpuType.Float, [vector], component: index);
    }

    private static KernelGraph LowerKernel(KernelGraph kernel)
    {
        if (!kernel.Nodes.Any(node => node.Op == GpuOp.CollideShape)) return kernel;
        kernel = GpuCompiler.MaterializeUnconnectedDefaults(kernel);
        var collides = kernel.Nodes.Where(node => node.Op == GpuOp.CollideShape).ToArray();
        var builder = new Builder(kernel, kernel.Nodes.Where(node => node.Op != GpuOp.CollideShape));
        foreach (var collide in collides)
            Collide(builder, collide);
        return kernel with { Nodes = builder.Nodes };
    }

    // The unit direction of a, or straight up when a is (nearly) zero; LbCollideNodes.cpp direction().
    private static string Direction(Builder b, string a)
    {
        var size = b.Float(GpuOp.Length, a);
        var unit = b.Vector(GpuOp.Div, a, b.Float(GpuOp.Max, size, b.Constant(GpuType.Float, Epsilon)));
        return b.Vector(GpuOp.Select, b.Less(b.Constant(GpuType.Float, Epsilon), size), unit, b.Constant(GpuType.Float3, 0, 1, 0));
    }

    private static void Collide(Builder b, GpuNode node)
    {
        var (position, velocity, settings, center, size) = (node.Inputs[0], node.Inputs[1], node.Inputs[2], node.Inputs[3], node.Inputs[4]);
        var shape = (int)node.Value[0];
        var inside = node.Value[1] == 1;
        var selector = node.ComponentIndex!.Value;
        var zero = b.Constant(GpuType.Float, 0);
        var local = b.Vector(GpuOp.Sub, position, center);
        string normal, distance;
        if (shape == Plane)
        {
            normal = Direction(b, size);
            distance = b.Float(GpuOp.Dot, local, normal);
        }
        else if (shape == Sphere)
        {
            var away = Direction(b, local);
            var reach = b.Float(GpuOp.Length, local);
            var radius = b.Component(size, 0);
            normal = inside ? b.Vector(GpuOp.Mul, away, b.Constant(GpuType.Float, -1)) : away;
            distance = inside ? b.Float(GpuOp.Sub, radius, reach) : b.Float(GpuOp.Sub, reach, radius);
        }
        else
        {
            var h = b.Vector(GpuOp.Max, size, b.Constant(GpuType.Float3, 0, 0, 0));
            // The nearest face to a point inside: per axis h - |local|, the least of them, and its sign.
            var room = b.Vector(GpuOp.Sub, h, b.Vector(GpuOp.Abs, local));
            var (ax, ay, az) = (b.Component(room, 0), b.Component(room, 1), b.Component(room, 2));
            var least = b.Float(GpuOp.Min, ax, b.Float(GpuOp.Min, ay, az));
            string Side(int axis)
            {
                var value = b.Component(local, axis);
                return b.Float(GpuOp.Select, b.Less(value, zero), b.Constant(GpuType.Float, -1), b.Constant(GpuType.Float, 1));
            }
            var x = b.Add(GpuOp.Compose, GpuType.Float3, [Side(0), zero, zero]);
            var y = b.Add(GpuOp.Compose, GpuType.Float3, [zero, Side(1), zero]);
            var z = b.Add(GpuOp.Compose, GpuType.Float3, [zero, zero, Side(2)]);
            var face = b.Vector(GpuOp.Select, b.Less(least, ax), b.Vector(GpuOp.Select, b.Less(least, ay), z, y), x);
            if (inside)
            {
                normal = b.Vector(GpuOp.Mul, face, b.Constant(GpuType.Float, -1));
                distance = least;
            }
            else
            {
                var negative = b.Vector(GpuOp.Mul, h, b.Constant(GpuType.Float, -1));
                var clamped = b.Vector(GpuOp.Max, b.Vector(GpuOp.Min, local, h), negative);
                var outside = b.Vector(GpuOp.Sub, local, clamped);
                var gap = b.Float(GpuOp.Length, outside);
                var isOutside = b.Less(b.Constant(GpuType.Float, Epsilon), gap);
                var unit = b.Vector(GpuOp.Div, outside, b.Float(GpuOp.Max, gap, b.Constant(GpuType.Float, Epsilon)));
                normal = b.Vector(GpuOp.Select, isOutside, unit, face);
                distance = b.Float(GpuOp.Select, isOutside, gap, b.Float(GpuOp.Mul, least, b.Constant(GpuType.Float, -1)));
            }
        }
        var particleRadius = b.Float(GpuOp.Max, b.Component(settings, 0), zero);
        var touching = b.Less(distance, particleRadius);
        if (selector == 2)
        {
            b.Add(GpuOp.Select, GpuType.Float, [touching, b.Constant(GpuType.Float, 1), zero], node.Id);
            return;
        }
        if (selector == 0)
        {
            var pushed = b.Vector(GpuOp.Add, position, b.Vector(GpuOp.Mul, normal, b.Float(GpuOp.Sub, particleRadius, distance)));
            b.Add(GpuOp.Select, GpuType.Float3, [touching, pushed, position], node.Id);
            return;
        }
        var bounce = b.Float(GpuOp.Max, b.Component(settings, 1), zero);
        var friction = b.Float(GpuOp.Saturate, b.Component(settings, 2));
        var normalSpeed = b.Float(GpuOp.Dot, velocity, normal);
        var tangent = b.Vector(GpuOp.Sub, velocity, b.Vector(GpuOp.Mul, normal, normalSpeed));
        var kept = b.Vector(GpuOp.Mul, tangent, b.Float(GpuOp.Sub, b.Constant(GpuType.Float, 1), friction));
        var bounced = b.Vector(GpuOp.Sub, kept, b.Vector(GpuOp.Mul, normal, b.Float(GpuOp.Mul, normalSpeed, bounce)));
        var into = b.Vector(GpuOp.Select, b.Less(normalSpeed, zero), bounced, velocity);
        b.Add(GpuOp.Select, GpuType.Float3, [touching, into, velocity], node.Id);
    }
}
