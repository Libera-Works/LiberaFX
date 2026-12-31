using LiberaFx.Converter.Ir;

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
    public static GpuRememberedAttributes? Of(IrHead program)
    {
        if (!program.Has(IrUseKind.ReadsOthers)) return null;
        var result = new GpuRememberedAttributes();
        foreach (var read in program.Of(IrUseKind.ReadsAttributeOfOthers).DistinctBy(use => use.Name).OrderBy(use => use.Name, StringComparer.Ordinal))
        {
            result._words.Add(read.Name, result.Words);
            result.Words += ParticleAbi.FloatComponentCount(GpuIr.TypeOf(read.Type));
        }
        return result;
    }

    public static bool Reads(GpuNode node) => node.Op is GpuOp.ReadAttributeById or GpuOp.ReadParticleFound;
}
