using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Gpu;

/// <summary>
/// #111: Collide on an SDF Field (docs/design/sdf.md §5). A Collide node whose Field is an SDF Field, not a Scene
/// Depth Field, lowers to World Field reads of its signed distance and normal and the Scene Collide math: touching
/// when the distance is under the radius (any depth inside counts), the position pushed out to the radius, the
/// velocity's inward part reflected by bounce and the tangential part slowed by friction.
/// </summary>
public static class GpuSdfCollide
{
    public static bool Applies(GpuNode node, WorldFieldTable table) =>
        node.Op == GpuOp.SceneCollide && node.Resource is { } name && table.SceneDepth(name) is null &&
        table.Find(name) is var index && index >= 0 && table.Fields[index].Kind == WorldFieldKind.Sdf;

    /// <summary>The nodes replacing <paramref name="collide"/>; the last keeps its id, so its consumers stay wired.</summary>
    public static IReadOnlyList<GpuNode> Expand(GpuNode collide)
    {
        if (collide.Inputs.Count != 3) throw new InvalidDataException($"Collide '{collide.Id}' needs a position, a velocity and settings.");
        var (position, velocity, settings) = (collide.Inputs[0], collide.Inputs[1], collide.Inputs[2]);
        var nodes = new List<GpuNode>();
        var serial = 0;
        string Add(GpuOp op, GpuType type, IEnumerable<string>? inputs = null, double[]? value = null, int? component = null, string? resource = null)
        {
            var id = $"{collide.Id}.sdf{serial++}";
            nodes.Add(new GpuNode
            {
                Id = id, Op = op, Type = type, Inputs = inputs?.ToList() ?? [], Value = value?.ToList() ?? [], ComponentIndex = component,
                Resource = resource, SourceSpan = collide.SourceSpan, Search = op == GpuOp.WorldField ? collide.Id : null
            });
            return id;
        }
        string Constant(double value) => Add(GpuOp.Constant, GpuType.Float, value: [value]);
        var distance = Add(GpuOp.WorldField, GpuType.Float, [position], component: 2, resource: collide.Resource);
        var normal = Add(GpuOp.WorldField, GpuType.Float3, [position], component: 4, resource: collide.Resource);
        var radius = Add(GpuOp.Max, GpuType.Float, [Add(GpuOp.Component, GpuType.Float, [settings], component: 0), Constant(0)]);
        var touching = Add(GpuOp.LessThan, GpuType.Bool, [distance, radius]);
        string result;
        switch (collide.ComponentIndex ?? 0)
        {
            case 2:
                result = Add(GpuOp.Select, GpuType.Float, [touching, Constant(1), Constant(0)]);
                break;
            case 0:
            {
                // surface + normal × radius = position + normal × (radius − distance)
                var pushed = Add(GpuOp.Add, GpuType.Float3, [position, Add(GpuOp.Mul, GpuType.Float3, [normal, Add(GpuOp.Sub, GpuType.Float, [radius, distance])])]);
                result = Add(GpuOp.Select, GpuType.Float3, [touching, pushed, position]);
                break;
            }
            default:
            {
                var bounce = Add(GpuOp.Max, GpuType.Float, [Add(GpuOp.Component, GpuType.Float, [settings], component: 1), Constant(0)]);
                var friction = Add(GpuOp.Saturate, GpuType.Float, [Add(GpuOp.Component, GpuType.Float, [settings], component: 2)]);
                var normalSpeed = Add(GpuOp.Dot, GpuType.Float, [velocity, normal]);
                var tangent = Add(GpuOp.Sub, GpuType.Float3, [velocity, Add(GpuOp.Mul, GpuType.Float3, [normal, normalSpeed])]);
                var bounced = Add(GpuOp.Sub, GpuType.Float3, [
                    Add(GpuOp.Mul, GpuType.Float3, [tangent, Add(GpuOp.Sub, GpuType.Float, [Constant(1), friction])]),
                    Add(GpuOp.Mul, GpuType.Float3, [normal, Add(GpuOp.Mul, GpuType.Float, [normalSpeed, bounce])])]);
                var approaching = Add(GpuOp.LessThan, GpuType.Bool, [normalSpeed, Constant(0)]);
                result = Add(GpuOp.Select, GpuType.Float3, [touching, Add(GpuOp.Select, GpuType.Float3, [approaching, bounced, velocity]), velocity]);
                break;
            }
        }
        var last = nodes.Single(node => node.Id == result);
        nodes.Remove(last);
        nodes.Add(last with { Id = collide.Id });
        return nodes;
    }
}
