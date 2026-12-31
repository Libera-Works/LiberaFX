namespace LiberaFx.Models.Graph;

/// <summary>
/// #348: which output of which row an input of a picture reads. It is one number, the row (counted from 1; 0 is no wire)
/// and above it the output's place in the node file, so a first output is the row alone.
/// </summary>
public static class PixelSource
{
    private const int Shift = 16;
    public static uint Of(uint row, int output) => row == 0 ? 0 : row | (uint)output << Shift;
    public static uint Row(uint source) => source & (1u << Shift) - 1;
    public static int Output(uint source) => (int)(source >> Shift);
    /// <summary>The same output of the row that <paramref name="map"/> gives.</summary>
    public static uint Map(uint source, Func<uint, uint> map) => Of(map(Row(source)), Output(source));

    /// <summary>The outputs of a kind of image node, as its node file has them.</summary>
    public static IReadOnlyList<GraphOutputPortDefinition> Outputs(uint kind) =>
        GraphNodeDefinition.Find(new("Image" + ProceduralResourceSchema.PixelNames[kind]))?.OutputPorts ?? [];

    /// <summary>Whether an input of row <paramref name="reader"/> (counted from 0) can read this.</summary>
    public static bool IsValid(uint source, ProceduralPixelOperation[] operations, int reader) => Row(source) <= reader &&
        (Output(source) == 0 || Row(source) > 0 && operations[Row(source) - 1].Kind < ProceduralResourceSchema.PixelNames.Length &&
            Output(source) < Outputs(operations[Row(source) - 1].Kind).Count);
}

/// <summary>
/// #348: what the Tiles and Shape cards know: their outputs, which values belong to a choice, and the repeats that tile
/// (docs/design/procedural-textures-2.md, section 5). The tiles are those of PixelTiles.lsl, by number.
/// </summary>
public static class TileCard
{
    public const string Kind = "ImageTiles", ShapeKind = "ImageShape";
    public const int Hexagons = 0, Bricks = 1, Triangles = 2, Rhombuses = 3, Sphere = 4;
    /// <summary>The angle between two neighbouring corners of an icosahedron, which has 5 edges around its middle.</summary>
    public const float SphereEdge = 1.10714872f;
    public const int Polygon = 0, Star = 1;
    /// <summary>The outputs in the order of the node files.</summary>
    public const int Line = 0, Distance = 1, CellValue = 2, Center = 3, CellUv = 4;
    public const int Fill = 0, Outline = 1, ShapeDistance = 2;

    /// <summary>
    /// How many rows make regular tiles for one tile across, whether the number of rows must be even to tile (every second
    /// one is shifted), and how much of a tile's height one row is.
    /// </summary>
    public static (float Rows, bool Even, float Height) Form(int tiles) => tiles switch
    {
        Hexagons => (1.1547005f, true, .75f),
        Bricks => (2, true, 1),
        Triangles => (1.1547005f, true, .75f),
        _ => (.57735027f, false, 1)
    };

    /// <summary>The tiles in a row and the rows that are drawn: whole, and even where every second row is shifted.</summary>
    public static (int InRow, int Rows) Drawn(int tiles, float inRow, float rows, bool stretch)
    {
        static float Round(float value) => MathF.Max(1, NoiseCard.Rounded(value));
        // Around the middle of a sphere, and the rings from pole to pole without the two cells at the poles.
        if (tiles == Sphere) return ((int)MathF.Min(5 * Round(inRow * .2f), 4095), (int)MathF.Min(3 * Round(inRow * .2f), 2457));
        var (form, across) = (Form(tiles), Round(inRow));
        var up = stretch ? rows : across * form.Rows;
        return ((int)MathF.Min(across, 4096), (int)MathF.Min(form.Even ? 2 * Round(up * .5f) : Round(up), 4096));
    }

    internal static bool Uses(ProceduralPixelOperation op, int value) => op.Kind switch
    {
        ProceduralResourceSchema.TilesKind => value switch { 1 => op.Stretch && op.Mode != Sphere, 2 => op.Mode == Bricks, 3 => op.Mode != Sphere, _ => true },
        ProceduralResourceSchema.ShapeKind => value != 5 || op.Mode == Star,
        _ => true
    };

    internal static IEnumerable<(string Key, object[] Numbers)> Notes(ProceduralPixelOperation op)
    {
        if (op.Kind != ProceduralResourceSchema.TilesKind) yield break;
        var (inRow, rows) = Drawn(op.Mode, op.Values[0], op.Values[1], op.Stretch);
        if (op.Mode == Sphere) yield return ("TileNote.Sphere", [inRow, inRow * inRow * 2 / 5 + 2]);
        else if (!op.Stretch || rows != op.Values[1]) yield return ("TileNote.Rows", [inRow, rows]);
    }
}

/// <summary>The image nodes whose card has a list of pictures, or shows only the values that its choices use.</summary>
public static class PictureCards
{
    public static bool Has(uint kind) => NoiseCard.Has(kind) || kind is ProceduralResourceSchema.TilesKind or ProceduralResourceSchema.ShapeKind;
    public static bool HasStretch(uint kind) => NoiseCard.Has(kind) || kind == ProceduralResourceSchema.TilesKind;
    /// <summary>Whether its second input is an extra seed, which means nothing without a wire.</summary>
    public static bool HasSeedInput(uint kind) => HasStretch(kind);
    /// <summary>Whether its second input does nothing without a wire; other kinds then read the UV.</summary>
    public static bool SecondInputMayBeEmpty(uint kind) => HasSeedInput(kind) || kind is ProceduralResourceSchema.PolarUvKind or ProceduralResourceSchema.LastPictureKind;

    /// <summary>Whether a value does something with the node's other choices. One that does not is not shown and is no pin.</summary>
    public static bool Uses(ProceduralPixelOperation op, int value) => NoiseCard.Uses(op, value) && TileCard.Uses(op, value) &&
        !Enumerable.Range(1, 2).Any(input => InputValue(op.Kind, input) == value && ProceduralResourceSchema.PixelWire(op, input) != 0);

    /// <summary>Which value of the node an input has while nothing is wired to it, as in every graph; -1: it reads the UV.</summary>
    public static int InputValue(uint kind, int input) => (kind, input) switch
    {
        (ProceduralResourceSchema.DivideKind or ProceduralResourceSchema.StepKind or ProceduralResourceSchema.ClampKind, 1) => 0,
        (ProceduralResourceSchema.ClampKind, 2) => 1,
        _ => -1
    };

    /// <summary>Texts of the card about this node: translation keys below "PictureNodes." with their numbers.</summary>
    public static IEnumerable<(string Key, object[] Numbers)> Notes(ProceduralPixelOperation op, int? resolution) =>
        NoiseCard.Notes(op, resolution).Concat(TileCard.Notes(op));

    /// <summary>The kinds in the order of a node's list of pictures, and where the texts of the list are; null for a node without one.</summary>
    public static (IReadOnlyList<string> Ids, string Texts)? Choices(uint kind) => kind switch
    {
        ProceduralResourceSchema.NoiseKind => (NoiseCard.Kinds, "Noise"),
        ProceduralResourceSchema.TilesKind => (ProceduralResourceSchema.PixelMode(kind)!.Value.Names, "Tiles"),
        ProceduralResourceSchema.ShapeKind => (ProceduralResourceSchema.PixelMode(kind)!.Value.Names, "Shape"),
        _ => null
    };
}
