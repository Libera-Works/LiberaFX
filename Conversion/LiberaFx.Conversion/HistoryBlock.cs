using System.Buffers.Binary;
using System.IO.Compression;
using System.Security.Cryptography;

namespace LiberaFx.Conversion;

/// <summary>The bytes of a block of the Undo history (#417): for each state a header (whole or change, length, check value over the
/// header, the check value before it and the data) and its JSON, all compressed. The same form as the editor's UndoHistoryArchive.</summary>
internal static class HistoryBlock
{
    private const int MaximumBytes = 64 * 1024 * 1024;
    private const int CheckBytes = 8;
    private const int HeaderBytes = 1 + sizeof(int) + CheckBytes;

    /// <summary>A state as it stands in a block. <paramref name="Data"/> is null where the block is damaged.</summary>
    public readonly record struct Entry(bool Whole, byte[]? Data);

    /// <summary>As far as the block can be read; where the next state starts is not known after a wrong length.</summary>
    public static List<Entry> Read(byte[] data, int uncompressedBytes)
    {
        var result = new List<Entry>();
        if (data.Length is < 1 or > MaximumBytes || uncompressedBytes is < 1 or > MaximumBytes) return result;
        var bytes = Decompress(data, uncompressedBytes);
        Span<byte> header = stackalloc byte[HeaderBytes];
        for (var place = 0; place + HeaderBytes <= bytes.Length;)
        {
            var written = bytes.AsSpan(place, HeaderBytes);
            var whole = written[0] == 1;
            var length = BinaryPrimitives.ReadInt32LittleEndian(written[1..]);
            place += HeaderBytes;
            if (length < 0 || length > bytes.Length - place) break;
            var state = bytes.AsSpan(place, length).ToArray();
            place += length;
            if (whole) header.Clear();
            written[..(1 + sizeof(int))].CopyTo(header);
            var good = Check(header, state).AsSpan().SequenceEqual(written[^CheckBytes..]);
            written[^CheckBytes..].CopyTo(header[^CheckBytes..]);
            result.Add(new(whole, good ? state : null));
        }
        return result;
    }

    private static byte[] Decompress(byte[] data, int uncompressedBytes)
    {
        var output = new byte[uncompressedBytes];
        var length = 0;
        try
        {
            using var decompressor = new BrotliStream(new MemoryStream(data, writable: false), CompressionMode.Decompress);
            for (int read; length < output.Length && (read = decompressor.Read(output, length, output.Length - length)) != 0;) length += read;
        }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or IOException) { } // the states that came out are used
        return length == output.Length ? output : output[..length];
    }

    private static byte[] Check(ReadOnlySpan<byte> header, ReadOnlySpan<byte> data)
    {
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData(header);
        hash.AppendData(data);
        return hash.GetHashAndReset()[..CheckBytes];
    }
}
