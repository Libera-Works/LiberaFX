using LiberaFx.Conversion;

namespace LiberaFx.Services.Project;

/// <summary>#564: brings files of earlier versions into today's form before the normal reader sees them. The rules: docs/design/file-conversion.md.</summary>
public static class FileConversion
{
    /// <summary>The steps of this version. The tests put in steps of their own.</summary>
    public static ConversionChain Chain { get; internal set; } = ConversionChain.Default;

    /// <summary>The bytes that came in when there is nothing to convert.</summary>
    public static ConvertedFile Convert(ReadOnlyMemory<byte> file) =>
        Chain.HasSteps ? Chain.Convert(file) : new(file, Chain.CurrentVersion, new(false, []));

    internal static async Task<ReadOnlyMemory<byte>> ReadAllAsync(Stream stream)
    {
        if (stream is MemoryStream memory && memory.TryGetBuffer(out var buffer)) return buffer.AsMemory((int)memory.Position);
        using var copy = new MemoryStream();
        await stream.CopyToAsync(copy);
        return copy.GetBuffer().AsMemory(0, (int)copy.Length);
    }
}
