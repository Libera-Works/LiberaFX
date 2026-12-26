namespace LiberaFx.Converter.Gpu;

/// <summary>#465: the held Age of GPU particles that stay until the effect ends, in one program (docs/design/particle-stay.md).</summary>
public static class GpuStayLowering
{
    /// <summary>The Age never reaches the Lifetime while a particle stays (Core's kLbLongestStay), so nothing takes it for dead.</summary>
    public const double LongestStay = 1 - 1.0 / (1 << 22);
    private const string Prefix = "__gpuStay_";

    public static GpuProgram Lower(GpuProgram program, double stopsAt, bool instance = false)
    {
        var id = program.Flow.FirstOrDefault(step => step.Kind == FlowKind.Update)?.Kernel;
        var index = program.Kernels.FindIndex(kernel => kernel.Id == id);
        if (index < 0) return program; // nothing ages
        var kernel = program.Kernels[index];
        static bool ReadsAge(GpuNode node) => node is { Op: GpuOp.ReadAttribute, Attribute: "Age" };
        var own = kernel.Writes.LastOrDefault(write => write.Attribute == "Age");
        // Without an own Age every reader gets the held one.
        var replaced = own is null ? kernel.Nodes.Where(ReadsAge).ToArray() : [];
        var b = new GpuKernelBuilder(kernel, Prefix, kernel.Nodes.Except(replaced));
        string Attribute(string name) => b.Add(new GpuNode { Id = b.Id(), Op = GpuOp.ReadAttribute, Type = GpuType.Float, Attribute = name });
        var finishing = instance ? null : b.Less(b.Constant(0.5), b.Uniform(GpuFinishUniforms.Finishing, GpuType.Float));
        var part = b.Constant(Math.Min(stopsAt, LongestStay));
        string Held(string age, string life)
        {
            var held = b.Float(GpuOp.Min, age, b.Float(GpuOp.Mul, life, part));
            return finishing is null ? held : b.Float(GpuOp.Select, finishing, age, held);
        }

        var life = kernel.Writes.LastOrDefault(write => write.Attribute == "Lifetime")?.Value;
        string age;
        if (own is not null) age = Held(own.Value, life ?? Attribute("Lifetime"));
        else
        {
            age = Held(b.Float(GpuOp.Add, Attribute("Age"), b.Uniform("deltaTime", GpuType.Float)), Attribute("Lifetime"));
            foreach (var node in replaced) b.Replace(node.Id, age);
            if (life is not null) age = Held(age, replaced.Any(node => node.Id == life) ? age : life);
        }
        var write = new AttributeWrite(own?.Id ?? b.Id(), "Age", age);
        var built = b.Build(replaced);
        var kernels = program.Kernels.ToList();
        kernels[index] = built with { HoldsAge = true, Writes = [.. built.Writes.Where(item => item.Attribute != "Age"), write] };
        return program with { Kernels = kernels };
    }
}
