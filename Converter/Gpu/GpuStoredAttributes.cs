namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #225 stage 3a (docs/design/particle-layout.md): a named attribute that nothing writes takes no space in a particle. Every
/// reader gets 0, the value Spawn clears a named attribute to. This is the last step of <see cref="GpuCompiler.Lower"/>, so
/// the stored attributes are those of the lowered program, and every reader of the layout asks for that one.
/// </summary>
public static class GpuStoredAttributes
{
    /// <summary>The attributes the compiled program stores, in the program's order. A program that does not lower fails its own
    /// compile with a better message; here it keeps its declarations.</summary>
    public static IReadOnlyList<AttributeDeclaration> Of(GpuProgram program)
    {
        try { return GpuCompiler.Lower(program).Attributes; }
        catch (Exception exception) when (exception is InvalidOperationException or InvalidDataException or GpuValidationException
            or ArgumentException or NullReferenceException)
        { return program.Attributes; }
    }

    /// <summary>The authored attributes that <paramref name="stored"/> does not hold: nothing writes them.</summary>
    public static IReadOnlyList<AttributeDeclaration> Unwritten(GpuProgram program, IReadOnlyList<AttributeDeclaration> stored) =>
        program.Attributes.Where(attribute => stored.All(item => item.Id != attribute.Id)).ToArray();

    /// <summary>The layout word of the particle: the rows of what Spawn, Update or the solver (Velocity) writes. Nobody can read another row.</summary>
    internal static uint ParticleLayout(GpuProgram lowered)
    {
        var stored = lowered.Kernels.SelectMany(kernel => kernel.Writes).Select(write => write.Attribute).ToHashSet(StringComparer.Ordinal);
        if (lowered.Constraints is { Count: > 0 }) stored.Add(nameof(GpuAttributeSlot.Velocity));
        return GpuParticleLayout.Of(stored);
    }

    internal static GpuProgram Lower(GpuProgram program)
    {
        var used = program.Kernels.SelectMany(kernel => kernel.Writes).Select(write => write.Attribute).ToHashSet(StringComparer.Ordinal);
        // The solver is the only writer outside the program. It also treats a missing Rest Scale as 1 and not as 0, so a
        // declared one stays.
        if (program.Constraints is { Count: > 0 } constraints)
            used.UnionWith([.. GpuConstraints.HiddenAttributes(constraints.Count).Select(attribute => attribute.Id), GpuConstraints.InvMassAttribute,
                GpuConstraints.TensionAttribute, GpuConstraints.RestScaleAttribute]);
        var unwritten = program.Attributes.Where(attribute => !ParticleAbi.IsBuiltinAttribute(attribute.Id) && !used.Contains(attribute.Id))
            .Select(attribute => attribute.Id).ToHashSet(StringComparer.Ordinal);
        if (unwritten.Count == 0) return program;
        GpuNode Zero(GpuNode node) => node.Op is (GpuOp.ReadAttribute or GpuOp.ReadAttributeById) && unwritten.Contains(node.Attribute!)
            ? new GpuNode
            {
                Id = node.Id, Op = GpuOp.Constant, Type = node.Type, SourceSpan = node.SourceSpan,
                Value = [.. Enumerable.Repeat(0d, ParticleAbi.FloatComponentCount(node.Type))]
            }
            : node;
        return program with
        {
            Attributes = program.Attributes.Where(attribute => !unwritten.Contains(attribute.Id)).ToList(),
            Kernels = program.Kernels.Select(kernel => kernel with { Nodes = kernel.Nodes.Select(Zero).ToList() }).ToList()
        };
    }
}
