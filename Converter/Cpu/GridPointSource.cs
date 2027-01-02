using System.Globalization;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The Point Grid card (#358): columns, rows and layers of points with one distance between them, around the origin. On a floor
/// the columns go along X, the rows along Z and the layers up; on a wall the rows go down and the layers away from the reader,
/// who looks along +Z as at a Text. The index counts the columns first, then the rows, then the layers.
/// </summary>
public sealed class GridPointSource : IBakedPointSource
{
    public const string GridKind = "PointSetGrid";
    public const int MaximumPoints = TextPointSource.MaximumPoints;

    public static GridPointSource Instance { get; } = new();

    public static IReadOnlyList<PointAttributeColumns.Column> Columns { get; } = [new("Column", 1), new("Row", 1), new("Layer", 1)];

    public string Kind => GridKind;

    public static bool IsGrid(GraphNodeSnapshot node) => node.Kind.Value == GridKind;

    public ShapeAbility Ability(GraphNodeSnapshot node) => ShapeAbility.Points;

    public BakedPoints Points(GraphNodeSnapshot node, string set) => new(Columns, () => Make(Read(node, set)));

    /// <summary>How many points the card makes, or null when its numbers are not possible.</summary>
    public static int? PointCount(GraphNodeSnapshot node)
    {
        try { return Read(node, node.Name).Count; }
        catch (InvalidDataException) { return null; }
    }

    private sealed record Settings(int Columns, int Rows, int Layers, double Spacing, bool Wall)
    {
        public int Count => Columns * Rows * Layers;
    }

    private static Settings Read(GraphNodeSnapshot node, string set)
    {
        var (columns, rows, layers) = (Whole("columns", "Columns"), Whole("rows", "Rows"), Whole("layers", "Layers"));
        var spacing = Number("spacing");
        if (!(spacing is >= 0.00001 and <= 1000)) throw new InvalidDataException($"Point Set '{set}': Spacing of its Point Grid is a number from 0.00001 to 1000.");
        var wall = TextPointSource.Choice(node, "stands") switch
        {
            "floor" => false,
            "wall" => true,
            var other => throw new InvalidDataException($"Point Set '{set}': Lies on of its Point Grid cannot be '{other}'.")
        };
        // Three numbers of at most 65536 each: the product fits a long.
        var count = (long)columns * rows * layers;
        if (count > MaximumPoints)
            throw new InvalidDataException($"Point Set '{set}': its Point Grid would have {count.ToString(CultureInfo.InvariantCulture)} points. The most is {MaximumPoints}; use fewer Columns, Rows or Layers.");
        return new(columns, rows, layers, spacing, wall);

        double Number(string id) => PointSetTable.EffectiveValue(node, id) is { ValueKind: JsonValueKind.Number } number ? number.GetDouble() : double.NaN;

        int Whole(string id, string name) => Number(id) is var value && value is >= 1 and <= MaximumPoints && value == Math.Floor(value) ? (int)value
            : throw new InvalidDataException($"Point Set '{set}': {name} of its Point Grid is a whole number from 1 to {MaximumPoints}.");
    }

    private static byte[] Make(Settings grid)
    {
        var points = new float[grid.Count * BakeFile.PointChannels];
        var numbers = Columns.Select(_ => new float[grid.Count]).ToArray();
        var at = 0;
        for (var layer = 0; layer < grid.Layers; layer++)
            for (var row = 0; row < grid.Rows; row++)
                for (var column = 0; column < grid.Columns; column++, at++)
                {
                    var (x, y, z) = Place(grid, column, row, layer);
                    ReadOnlySpan<float> values = [(float)x, (float)y, (float)z, 0, grid.Wall ? 0 : 1, grid.Wall ? -1 : 0, 1, 1, 1, 1,
                        Part(column, grid.Columns), Part(row, grid.Rows)];
                    values.CopyTo(points.AsSpan(at * BakeFile.PointChannels));
                    (numbers[0][at], numbers[1][at], numbers[2][at]) = (column, row, layer);
                }
        var (one, other) = (Place(grid, 0, 0, 0), Place(grid, grid.Columns - 1, grid.Rows - 1, grid.Layers - 1));
        return BakeFile.WritePoints([one.X, Math.Min(one.Y, other.Y), one.Z], [other.X - one.X, Math.Abs(other.Y - one.Y), other.Z - one.Z], new byte[32], points,
            BakeFile.Primitive.Points, [], [.. Columns.Select((column, index) => new BakeFile.PointColumn(column.Name, column.Width, numbers[index]))]);

        static float Part(int place, int count) => count > 1 ? (float)((double)place / (count - 1)) : 0;
    }

    private static (double X, double Y, double Z) Place(Settings grid, int column, int row, int layer)
    {
        var (across, along, deep) = (From(column, grid.Columns), From(row, grid.Rows), From(layer, grid.Layers));
        return grid.Wall ? (across, 0 - along, deep) : (across, deep, along);

        double From(int place, int count) => (place - (count - 1) / 2.0) * grid.Spacing;
    }
}
