namespace LiberaFx.Models.Graph;

/// <summary>
/// The bundled picture of the Noise card's Blue: 64 x 64 pixels, each with its own rank from 0 to 4095
/// (Assets/Textures/BlueNoise.pgm, written by Tools/Write-BlueNoise.py). The compiler puts the ranks into the program, so
/// no engine needs an imported texture for it.
/// </summary>
public static class BlueNoise
{
    public const int Side = 64, Count = Side * Side;
    private static readonly Lazy<ushort[]> Loaded = new(Load);

    /// <summary>Row by row.</summary>
    public static IReadOnlyList<ushort> Ranks => Loaded.Value;

    /// <summary>Whole pictures only tile: the next multiple of 64.</summary>
    public static int Grains(int scale) => Math.Max(1, (scale + Side - 1) / Side) * Side;

    private static ushort[] Load() => BuiltInAssets.Read("Textures", "BlueNoise", Read, ".pgm");

    private static ushort[] Read(Stream stream)
    {
        using var memory = new MemoryStream();
        stream.CopyTo(memory);
        var bytes = memory.ToArray();
        var header = "P5\n64 64\n4095\n"u8;
        if (bytes.Length != header.Length + Count * 2 || !bytes.AsSpan().StartsWith(header)) throw new InvalidDataException("The bundled blue noise is damaged.");
        var ranks = new ushort[Count];
        for (var index = 0; index < Count; ++index) ranks[index] = (ushort)(bytes[header.Length + index * 2] << 8 | bytes[header.Length + index * 2 + 1]);
        return ranks;
    }
}
