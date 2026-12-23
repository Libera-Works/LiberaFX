using System.Globalization;

namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #208 (docs/design/collide-shapes.md, "Radius from the size"): a Collide or Collide Shape node whose
/// <see cref="GpuNode.RadiusFromSize"/> is set gets settings.x = min(Size.x, Size.y) × factor / 2, as existing math before
/// any other lowering. The size is the one the kernel writes, so a growing particle rests on the surface in the same step;
/// when that size depends on such a collision itself, it is the size before the step. The CPU form is
/// LiberaFx.Converter.Cpu CpuParticleCompilation.CollideRadius.cs.
/// </summary>
public static class GpuCollideRadius
{
    private const string SizeAttribute = "Size";
    private const string Word = "size";

    private static bool Applies(GpuNode node) => node is { RadiusFromSize: not null, Op: GpuOp.SceneCollide or GpuOp.CollideShape };

    public static GpuProgram Lower(GpuProgram program) => program.Kernels.Any(kernel => kernel.Nodes.Any(Applies))
        ? program with { Kernels = program.Kernels.Select(Lower).ToList() } : program;

    public static KernelGraph Lower(KernelGraph kernel)
    {
        if (!kernel.Nodes.Any(Applies)) return kernel;
        kernel = GpuCompiler.MaterializeUnconnectedDefaults(kernel); // this runs first, and reads the inputs
        var collides = kernel.Nodes.Where(Applies).ToArray();
        var builder = new GpuKernelBuilder(kernel, "__gpuCollideRadius_", kernel.Nodes.Where(node => !Applies(node)));
        var written = kernel.Writes.FirstOrDefault(write => write.Attribute == SizeAttribute)?.Value;
        var size = written is not null && !DependsOn(kernel, written, collides.Select(node => node.Id).ToHashSet(StringComparer.Ordinal))
            ? written
            : builder.Add(new GpuNode { Id = builder.Id(), Op = GpuOp.ReadAttribute, Type = GpuType.Float2, Attribute = SizeAttribute });
        var smaller = builder.Float(GpuOp.Min, builder.Component(size, 0), builder.Component(size, 1));
        foreach (var node in collides)
        {
            var radius = builder.Float(GpuOp.Mul, smaller, builder.Constant(GpuType.Float, node.RadiusFromSize!.Value / 2));
            var settings = builder.Add(GpuOp.Compose, GpuType.Float3, [radius, builder.Component(node.Inputs[2], 1), builder.Component(node.Inputs[2], 2)]);
            builder.Add(node with { Inputs = [.. node.Inputs.Take(2), settings, .. node.Inputs.Skip(3)], RadiusFromSize = null });
        }
        return builder.Build();
    }

    private static bool DependsOn(KernelGraph kernel, string start, HashSet<string> collides)
    {
        var nodes = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        var seen = new HashSet<string>(StringComparer.Ordinal);
        var open = new Stack<string>([start]);
        while (open.TryPop(out var id))
        {
            if (collides.Contains(id)) return true;
            if (!seen.Add(id) || !nodes.TryGetValue(id, out var node)) continue;
            foreach (var input in node.Inputs) open.Push(input);
        }
        return false;
    }

    /// <summary>The text after the output in a DSL parameter and a node label: "", ":size" or ":size 1.5".</summary>
    public static string Suffix(double? factor) => factor is not { } value ? "" : value == 1 ? ":" + Word : $":{Word} {value.ToString("R", CultureInfo.InvariantCulture)}";

    /// <summary>Takes <see cref="Suffix"/> off the end of a parameter ("plane:position:size 1.5" is "plane:position" and 1.5).</summary>
    public static string TakeSuffix(string text, out double? factor)
    {
        factor = null;
        var colon = text.LastIndexOf(':');
        if (colon < 0 || !text[..colon].Contains(':')) return text;
        var words = text[(colon + 1)..].Split(' ', StringSplitOptions.RemoveEmptyEntries);
        if (words.Length is not (1 or 2) || words[0] != Word) return text;
        var value = 1d;
        if (words.Length == 2 && !(double.TryParse(words[1], NumberStyles.Float, CultureInfo.InvariantCulture, out value) && double.IsFinite(value))) return text;
        factor = value;
        return text[..colon];
    }
}
