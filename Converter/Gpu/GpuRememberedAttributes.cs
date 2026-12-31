namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #562 Read Particle By ID: the register words in which a step keeps every particle as it was before the step (LiberaGpuRemember in
/// GpuParticle.lsl). Spawn and Update share them, and neither uses them for its own values. Word 0 is the Particle ID.
/// </summary>
internal sealed class GpuRememberedAttributes
{
    private readonly Dictionary<string, int> _words = new(StringComparer.Ordinal);

    public int Words { get; private set; } = 1;
    public int this[string attribute] => _words[attribute];

    /// <summary>Null when no kernel reads another particle.</summary>
    public static GpuRememberedAttributes? Of(GpuProgram program)
    {
        var reads = program.Kernels.SelectMany(kernel => kernel.Nodes).Where(Reads).ToArray();
        if (reads.Length == 0) return null;
        var result = new GpuRememberedAttributes();
        foreach (var read in reads.Where(node => node.Op == GpuOp.ReadAttributeById).DistinctBy(node => node.Attribute).OrderBy(node => node.Attribute, StringComparer.Ordinal))
        {
            result._words.Add(read.Attribute!, result.Words);
            result.Words += ParticleAbi.FloatComponentCount(read.Type);
        }
        return result;
    }

    public static bool Reads(GpuNode node) => node.Op is GpuOp.ReadAttributeById or GpuOp.ReadParticleFound;
}
