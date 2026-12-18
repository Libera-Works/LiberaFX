namespace LiberaFx.Converter.Gpu;

/// <summary>
/// Particle Orientation on GPU particles (#127, docs/design/camera-views.md "Facing and orientation"). The built-in
/// Rotation (Float, the roll in radians) is part of the fixed particle record. Orientation is a quaternion (x, y, z, w)
/// that takes storage only when the program declares the custom Float4 attribute "Orientation"; Render Graphs read it
/// through Render Particle Orientation (normalized; a zero quaternion and an undeclared attribute read the identity).
/// A new particle starts at the identity: Spawn writes (0, 0, 0, 1) unless it writes Orientation itself.
/// </summary>
public static class GpuOrientation
{
    public const string Attribute = "Orientation";

    /// <summary>Orientation, when declared, is a Float4.</summary>
    internal static void Validate(IReadOnlyDictionary<string, GpuType> attributes, List<GpuDiagnostic> diagnostics)
    {
        if (attributes.TryGetValue(Attribute, out var type) && type != GpuType.Float4)
            diagnostics.Add(new("AttributeAbi", $"The attribute '{Attribute}' is the particle's quaternion: declare it as Float4."));
    }

    /// <summary>Adds the identity write to Spawn when Orientation is declared and Spawn does not write it.</summary>
    public static GpuProgram Lower(GpuProgram program)
    {
        if (!program.Attributes.Any(a => a.Id == Attribute && a.Type == GpuType.Float4)) return program;
        var spawn = program.Flow.FirstOrDefault(flow => flow.Kind == FlowKind.Spawn);
        var kernels = program.Kernels.ToList();
        var index = spawn is null ? -1 : kernels.FindIndex(kernel => kernel.Id == spawn.Kernel);
        if (index < 0 || kernels[index].Writes.Any(write => write.Attribute == Attribute)) return program;
        var kernel = kernels[index];
        var used = kernel.Nodes.Select(n => n.Id).Concat(kernel.Writes.Select(w => w.Id)).ToHashSet(StringComparer.Ordinal);
        string Fresh(string stem)
        {
            var id = stem;
            for (var n = 1; used.Contains(id); n++) id = stem + "_" + n;
            used.Add(id);
            return id;
        }
        var identity = new GpuNode { Id = Fresh("__orientationIdentity"), Op = GpuOp.Constant, Type = GpuType.Float4, Value = [0, 0, 0, 1] };
        kernels[index] = kernel with
        {
            Nodes = [.. kernel.Nodes, identity],
            Writes = [.. kernel.Writes, new AttributeWrite(Fresh("__orientationIdentityWrite"), Attribute, identity.Id)]
        };
        return program with { Kernels = kernels };
    }
}
