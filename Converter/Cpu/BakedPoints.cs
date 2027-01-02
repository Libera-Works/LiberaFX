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
    /// The source record: u8 8, u32 length and the LFBK, u16 count, then u16 the scope's user column of each column of the LFBK.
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
        writer.Write((ushort)kept.Length);
        foreach (var column in kept) writer.Write(Place(column, scope, set));
    }

    /// <summary>The value of the count that says: the LFBK names its columns, and the reader's table places them.</summary>
    private const ushort ByName = ushort.MaxValue;

    /// <summary>The source record of a Point Set library, the same for all its readers: all columns, by the names in the LFBK.</summary>
    internal void WriteLibrary(BinaryWriter writer)
    {
        writer.Write((byte)8);
        writer.Write(Bytes.Length);
        writer.Write(Bytes);
        writer.Write(ByName);
    }

    /// <summary>
    /// What a reader's table says about a library's columns: u16 count, then for each one that it reads u8 length, the name in
    /// ASCII and u16 the user column of the scope.
    /// </summary>
    internal static void WritePlaces(BinaryWriter writer, IReadOnlyList<PointAttributeColumns.Column> columns,
        IReadOnlyList<PointAttributeColumns.Column> scope, IReadOnlySet<string> reads, string set)
    {
        var kept = columns.Where(column => reads.Contains(column.Name)).ToArray();
        writer.Write((ushort)kept.Length);
        foreach (var column in kept)
        {
            var name = System.Text.Encoding.ASCII.GetBytes(column.Name);
            writer.Write((byte)name.Length);
            writer.Write(name);
            writer.Write(Place(column, scope, set));
        }
    }

    internal static ushort Place(PointAttributeColumns.Column column, IReadOnlyList<PointAttributeColumns.Column> scope, string set)
    {
        for (var index = 0; index < scope.Count; index++)
            if (scope[index].Name == column.Name) return (ushort)index;
        throw new InvalidDataException($"Point Set '{set}': attribute '{column.Name}' is not in the scope's list.");
    }
}

/// <summary>A source card of the Attribute Graph whose points the converter has or makes from the card's own settings.</summary>
public interface IBakedPointSource
{
    /// <summary>The node kind of the card.</summary>
    string Kind { get; }

    /// <summary>The card takes another card: <see cref="PointSetTable.Alone"/> puts it into its child graph, where the other members find it.</summary>
    bool TakesSource => false;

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
        TextPointSource.Instance,
        BranchPointSource.Instance,
        JoinedLines.Instance,
        GridPointSource.Instance
    ];

    /// <summary>The lines of a card that another card takes, as <see cref="PointSetTable.Alone"/> gives it.</summary>
    internal static ProceduralCurve CurveOf(GraphNodeSnapshot card, string set, string reader) =>
        (card.Kind.Value == PointSetTable.ProceduralSplineKind ? ProceduralSplineKnots.Read(card, set) : Find(card.Kind.Value)?.Curve(card, set)) ??
        throw new InvalidDataException($"Point Set '{set}': '{reader}' takes lines, and '{card.Name}' has none that are known before the game runs. " +
            "Connect a Procedural Spline, a Text with Points set to Curves, a Branches card or a Join Lines card directly.");

    public static IBakedPointSource? Find(string kind) => All.FirstOrDefault(source => source.Kind == kind);
}
