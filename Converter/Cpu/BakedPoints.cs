using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// A Point Set whose points travel in the package (table source 8, docs/design/bake.md §2.1): a Point Set LFBK and the user
/// columns it fills. <see cref="Columns"/> is known at once; the points are asked for only when they are written, because the
/// table is also read for lists of names.
/// </summary>
public sealed class BakedPoints(IReadOnlyList<PointAttributeColumns.Column> columns, Func<byte[]> make)
{
    private readonly Lazy<byte[]> _bytes = new(make);

    public IReadOnlyList<PointAttributeColumns.Column> Columns { get; } = columns;
    public byte[] Bytes => _bytes.Value;

    /// <summary>Points that are there already: a frozen Point Set.</summary>
    public static BakedPoints Of(byte[] bytes) =>
        new([.. BakeFile.Read(bytes).Columns.Select(column => new PointAttributeColumns.Column(column.Name, column.Width))], () => bytes);

    /// <summary>
    /// The source record: u8 8, u32 length and the LFBK, u8 count, then the scope's user column of each column of the LFBK.
    /// A column that nothing in <paramref name="reads"/> names is left out: it would cost 16 bytes a point in the game.
    /// </summary>
    internal void Write(BinaryWriter writer, string set, IReadOnlyList<PointAttributeColumns.Column> scope, IReadOnlySet<string> reads)
    {
        var bytes = Bytes;
        var kept = Columns.Where(column => reads.Contains(column.Name)).ToArray();
        if (kept.Length != Columns.Count)
        {
            var data = BakeFile.Read(bytes);
            bytes = BakeFile.WritePoints(data.Header.BoxMin, data.Header.BoxSize, data.Header.SourceHash, data.Values, data.PointPrimitive,
                data.Indices, [.. data.Columns.Where(column => reads.Contains(column.Name))]);
        }
        writer.Write((byte)8);
        writer.Write(bytes.Length);
        writer.Write(bytes);
        writer.Write((byte)kept.Length);
        foreach (var column in kept)
        {
            var index = 0;
            while (index < scope.Count && scope[index].Name != column.Name) index++;
            if (index == scope.Count) throw new InvalidDataException($"Point Set '{set}': attribute '{column.Name}' is not in the scope's list.");
            writer.Write((byte)index);
        }
    }
}

/// <summary>A source card of the Attribute Graph whose points the converter has or makes from the card's own settings.</summary>
public interface IBakedPointSource
{
    /// <summary>The node kind of the card.</summary>
    string Kind { get; }

    /// <summary>What Emit from Shape may pick: points, or also places along its lines or on its faces. Asked often: it must be quick.</summary>
    ShapeAbility Ability(GraphNodeSnapshot node);

    /// <summary>The points of the card. <paramref name="set"/> is the name of the Point Set, for messages.</summary>
    BakedPoints Points(GraphNodeSnapshot node, string set);

    /// <summary>The curves of the card when its settings ask for curves in place of points; null: it has <see cref="Points"/>.</summary>
    ProceduralCurve? Curve(GraphNodeSnapshot node, string set) => null;
}

/// <summary>All cards of that kind. A new one is a line here and its node definition; the table and the package need nothing else.</summary>
public static class BakedPointSources
{
    public static IReadOnlyList<IBakedPointSource> All { get; } =
    [
        new Services.PointSets.Files.PointFileCard(),
        TextPointSource.Instance
    ];

    public static IBakedPointSource? Find(string kind) => All.FirstOrDefault(source => source.Kind == kind);
}
