using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Services.Sprite;

namespace LiberaFx.Services.Bake;

public enum PictureOutput { Sheet, Files }
public enum PictureAlpha { Straight, Premultiplied }

/// <summary>What a sequence of pictures is written as (#400, docs/design/fluid-images.md).</summary>
public sealed record PictureSequenceSettings
{
    public const int MinimumSize = 16, MaximumSize = 2048, MaximumSheet = 8192, MaximumSheetFrames = 512, MaximumFiles = 4096;
    public const double MaximumSeconds = 30;
    /// <summary>All drawn pictures wait in memory as half floats until the brightness of the whole sequence is known.</summary>
    public const long MaximumMemory = 2L * 1024 * 1024 * 1024;

    public string Name { get; init; } = "Pictures";
    public PictureOutput Output { get; init; } = PictureOutput.Sheet;
    public int Width { get; init; } = 256;
    public int Height { get; init; } = 256;
    public int Frames { get; init; } = 64;
    public double Seconds { get; init; } = 2;
    public double Start { get; init; }
    public bool Loop { get; init; }
    public PictureAlpha Alpha { get; init; } = PictureAlpha.Straight;
    /// <summary>A sheet has at least one tile without a picture: a sprite shows it for a dark frame.</summary>
    public bool EmptyTile { get; init; }
    /// <summary>
    /// 0: the outermost pixel of each tile is made empty. 1: the picture fills its tile and lies one pixel inside it; whoever draws
    /// repeats the picture's outermost pixels there, and a sprite's cell is one pixel smaller on each side.
    /// </summary>
    [JsonIgnore] public int Gutter { get; init; }
    /// <summary>The size of the drawn view in metres, only passed on to the description; 0 when it is not known.</summary>
    [JsonIgnore] public double WidthMetres { get; init; }
    [JsonIgnore] public double HeightMetres { get; init; }

    [JsonIgnore] public double FramesPerSecond => Frames / Seconds;

    /// <summary>The frames after the last one that a soft loop blends over the first ones.</summary>
    [JsonIgnore] public int LoopFrames => Loop ? Math.Max(1, Frames / 4) : 0;

    /// <summary>The pictures that have to be drawn: more than are written when the sequence loops.</summary>
    [JsonIgnore] public int SourceFrames => Frames + LoopFrames;

    private int Tiles => Frames + (EmptyTile ? 1 : 0);

    /// <summary>The effect time of a drawn picture, in seconds.</summary>
    public double SourceTime(int index) => Start + index * Seconds / Frames;

    /// <summary>The tiles of the sheet: the smallest larger side, then the fewest empty tiles, then the wider sheet.</summary>
    public (int Columns, int Rows) Layout()
    {
        if (Output == PictureOutput.Files) return (1, 1);
        return Enumerable.Range(1, Tiles).Select(columns => (Columns: columns, Rows: (Tiles + columns - 1) / columns))
            .OrderBy(tiles => Math.Max((long)tiles.Columns * Width, (long)tiles.Rows * Height))
            .ThenBy(tiles => tiles.Columns * tiles.Rows).ThenByDescending(tiles => tiles.Columns).First();
    }

    public void Validate()
    {
        if (Width is < MinimumSize or > MaximumSize || Height is < MinimumSize or > MaximumSize)
            throw new ArgumentException($"A picture is {MinimumSize} to {MaximumSize} pixels wide and high.");
        var most = Output == PictureOutput.Sheet ? MaximumSheetFrames : MaximumFiles;
        if (Frames < 1 || Frames > most)
            throw new ArgumentException(Output == PictureOutput.Sheet ? $"A sheet holds 1 to {most} frames." : $"Write 1 to {most} files.");
        if (Output == PictureOutput.Sheet && Tiles > most) throw new ArgumentException($"A sheet holds {most} tiles: write one frame less, or no empty tile.");
        if (Loop && Frames < 2) throw new ArgumentException("A loop needs at least 2 frames.");
        if (!double.IsFinite(Seconds) || Seconds is <= 0 or > MaximumSeconds)
            throw new ArgumentException($"The length is more than 0 and at most {MaximumSeconds} seconds.");
        if (!double.IsFinite(Start) || Start is < 0 or > MaximumSeconds)
            throw new ArgumentException($"The start is 0 to {MaximumSeconds} seconds.");
        var (columns, rows) = Layout();
        if ((long)columns * Width > MaximumSheet || (long)rows * Height > MaximumSheet)
            throw new ArgumentException($"{Frames} frames of {Width} x {Height} do not fit on a sheet of {MaximumSheet} x {MaximumSheet}. " +
                "Use fewer or smaller frames, or one file for each frame.");
        var memory = (long)SourceFrames * Width * Height * 8;
        if (memory > MaximumMemory)
            throw new ArgumentException($"{SourceFrames} drawn frames of {Width} x {Height} need {memory / (1024.0 * 1024 * 1024):0.0} GiB of memory; " +
                $"at most {MaximumMemory / (1024 * 1024 * 1024)} GiB are used. Use fewer or smaller frames" + (Loop ? ", or no loop (it draws a quarter more)." : "."));
    }
}

/// <summary>What the written pictures are, kept beside them as &lt;name&gt;.pictures.json.</summary>
public sealed record PictureSequenceDescription
{
    public const string FileSuffix = ".pictures.json";
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web)
    {
        WriteIndented = true,
        UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
        Converters = { new JsonStringEnumConverter(JsonNamingPolicy.CamelCase, allowIntegerValues: false) }
    };

    public int Version { get; init; } = 1;
    public PictureOutput Output { get; init; }
    /// <summary>The size of one frame in pixels.</summary>
    public int Width { get; init; }
    public int Height { get; init; }
    public int Frames { get; init; }
    public int Columns { get; init; }
    public int Rows { get; init; }
    public double FramesPerSecond { get; init; }
    public bool Loop { get; init; }
    public PictureAlpha Alpha { get; init; }
    /// <summary>The pixels at each side of a tile that repeat the picture's edge and do not belong to it (0 or 1).</summary>
    public int Gutter { get; init; }
    /// <summary>Colours are sRGB. Their linear value times this is the light of the effect.</summary>
    public double Brightness { get; init; } = 1;
    /// <summary>A sprite of this size stands where the drawn thing was; 0 when it is not known.</summary>
    public double WidthMetres { get; init; }
    public double HeightMetres { get; init; }
    public IReadOnlyList<string> Files { get; init; } = [];

    public byte[] Serialize() => JsonSerializer.SerializeToUtf8Bytes(this, Json);

    public static PictureSequenceDescription Read(byte[] bytes)
    {
        PictureSequenceDescription? value;
        try { value = JsonSerializer.Deserialize<PictureSequenceDescription>(bytes, Json); }
        catch (JsonException ex) { throw new InvalidDataException("Not a description of written pictures.", ex); }
        return value is { Version: 1, Files: not null } ? value : throw new InvalidDataException("Not a description of written pictures.");
    }

    /// <summary>The name of the cell that shows nothing.</summary>
    public const string DarkCell = "Dark";

    /// <summary>The sheet as the Sprite renderer plays it. A sheet with an empty tile has a cell for it, which no frame uses yet.</summary>
    public SpriteAnimationData Animation()
    {
        if (Output != PictureOutput.Sheet) throw new InvalidOperationException("Only a sheet can be played by a sprite.");
        var cells = Enumerable.Range(0, Frames).Select(index => new SpriteAnimationCell(Guid.NewGuid(), $"Frame {index}",
            index % Columns * Width + Gutter, index / Columns * Height + Gutter, Width - 2 * Gutter, Height - 2 * Gutter)).ToList();
        var frames = cells.Select(cell => new SpriteAnimationFrame(Guid.NewGuid(), cell.Id, 1)).ToList();
        if (Columns * Rows > Frames && Frames < PictureSequenceSettings.MaximumSheetFrames)
            cells.Add(new(Guid.NewGuid(), DarkCell, Frames % Columns * Width + Gutter, Frames / Columns * Height + Gutter, Width - 2 * Gutter, Height - 2 * Gutter));
        var animation = new SpriteAnimationData
        {
            TextureWidth = Columns * Width, TextureHeight = Rows * Height, Cells = cells,
            Frames = frames,
            Fps = FramesPerSecond, StartFrame = 0, EndFrame = Frames - 1, Loop = Loop
        };
        animation.Validate();
        return animation;
    }
}
