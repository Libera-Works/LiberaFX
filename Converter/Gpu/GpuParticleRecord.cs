namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #225 (docs/design/particle-layout.md): a stored particle: the rows of its fixed attributes, then those of its named ones. This is the one
/// place that gives a named attribute its word; Core works the same layout out again (layoutWithNamed in LbGpuNamedRows.h) and
/// refuses a package with another one.
/// </summary>
public sealed class GpuParticleRecord
{
    private readonly uint fixedLayout;
    private readonly int rows;

    /// <summary>What the kernels may read: the fixed attributes and the stored named ones.</summary>
    public IReadOnlyList<AttributeDeclaration> Attributes { get; }
    /// <summary>The first word of each named attribute, counted from the start of the particle.</summary>
    public IReadOnlyDictionary<string, (int Word, GpuType Type)> Named { get; }
    /// <summary>The numbers of the named attributes together, without the lanes that stay free.</summary>
    public int NamedNumbers => Named.Values.Sum(place => ParticleAbi.FloatComponentCount(place.Type));
    /// <summary>The word behind the particle: an attribute that nothing writes has this place, and every reader gets 0 there.</summary>
    public int Words => rows * WordsPerRow;

    /// <summary>The layout word of the packets.</summary>
    public uint Layout => fixedLayout + (uint)(rows - GpuParticleLayout.Rows(fixedLayout));

    /// <summary>A particle with every fixed row and no named attribute.</summary>
    public static GpuParticleRecord Fixed { get; } = Of(ParticleAbi.Attributes, GpuParticleLayout.Of(ParticleAbi.Attributes.Select(item => item.Id)));

    private const int WordsPerRow = GpuParticleLayout.RowBytes / sizeof(float);

    private GpuParticleRecord(IReadOnlyList<AttributeDeclaration> attributes, uint fixedLayout, IReadOnlyDictionary<string, (int, GpuType)> named, int rows) =>
        (Attributes, this.fixedLayout, Named, this.rows) = (attributes, fixedLayout, named, rows);

    /// <summary>
    /// Largest first, then by id. A value goes into the first row with room for it; none crosses a row. The free lanes of a fixed row are not
    /// used: a store of the fixed attributes writes the whole row. A particle with more rows than the limit is refused here.
    /// </summary>
    /// <param name="fixedLayout">The rows of the stored fixed attributes (<see cref="GpuParticleLayout.Of"/>).</param>
    public static GpuParticleRecord Of(IReadOnlyList<AttributeDeclaration> attributes, uint fixedLayout)
    {
        var named = new Dictionary<string, (int, GpuType)>(StringComparer.Ordinal);
        var used = new List<int>(); // lanes of each named row
        var first = GpuParticleLayout.Rows(fixedLayout);
        foreach (var attribute in attributes.Where(item => !ParticleAbi.IsBuiltinAttribute(item.Id))
                     .OrderByDescending(item => ParticleAbi.FloatComponentCount(item.Type)).ThenBy(item => item.Id, StringComparer.Ordinal))
        {
            var width = ParticleAbi.FloatComponentCount(attribute.Type);
            var row = used.FindIndex(lanes => lanes + width <= WordsPerRow);
            if (row < 0)
            {
                row = used.Count;
                used.Add(0);
            }
            named.Add(attribute.Id, ((first + row) * WordsPerRow + used[row], attribute.Type));
            used[row] += width;
        }
        var rows = first + used.Count;
        return rows <= GpuParticleLayout.MaxRows
            ? new(attributes, fixedLayout, named, rows)
            : throw new GpuValidationException([new GpuDiagnostic("ParticleStride", $"A particle needs {rows * GpuParticleLayout.RowBytes} bytes with its named attributes; " +
                $"the limit is {GpuParticleLayout.MaxRows * GpuParticleLayout.RowBytes}. Remove attributes, or use smaller types.")]);
    }

    /// <summary>A packet that reads no particle but a ribbon's points: value n of a point is the named attribute with word n.</summary>
    internal static GpuParticleRecord OfPoints(IReadOnlyList<AttributeDeclaration> values) => new([.. ParticleAbi.Attributes, .. values], 0,
        values.Select((value, word) => (value, word)).ToDictionary(item => item.value.Id, item => (item.word, item.value.Type), StringComparer.Ordinal), 0);
}
