using System.Buffers.Binary;
using System.Text;
using System.Text.Json;

namespace LiberaFx.Services.Preview;

public enum CompiledPreviewKind : ushort { Program = 1, Playback = 2, CompileError = 3, Control = 4, Scene = 5 }

public sealed record CompiledPreviewMessage(byte[] Bytes, CompiledPreviewKind Kind, PreviewPublication Publication);

public static class CompiledPreviewProtocol
{
    public const int HeaderSize = 48;
    public const int MaxProgramBytes = 128 * 1024 * 1024;
    /// <summary>The longest message that an engine's socket takes: LIBERA_LIVE_PREVIEW_MAXIMUM_MESSAGE.</summary>
    public const int MaxMessageBytes = 1024 * 1024;
    public const int MaxErrorBytes = 4096;
    public const int MaxControlBytes = 32 * 1024; // up to 64 preview owner matrices (#179)
    public const int MaxSceneBytes = 1024 * 1024;

    /// <summary>What is longer than one message goes out in full ones and a last one; the engine's library puts them together (#647).</summary>
    internal static IEnumerable<ReadOnlyMemory<byte>> Messages(byte[] bytes)
    {
        for (var from = 0; from < bytes.Length; from += MaxMessageBytes)
            yield return bytes.AsMemory(from, Math.Min(MaxMessageBytes, bytes.Length - from));
    }

    public static byte[] CreateScene(ReadOnlySpan<byte> utf8Json, ulong sequence = 0)
    {
        if (utf8Json.Length is 0 or > MaxSceneBytes) throw new ArgumentException("Invalid scene payload size.");
        try
        {
            _ = new UTF8Encoding(false, true).GetString(utf8Json);
            using var json = JsonDocument.Parse(utf8Json.ToArray(), new JsonDocumentOptions { MaxDepth = 32 });
            if (json.RootElement.ValueKind != JsonValueKind.Object ||
                !json.RootElement.TryGetProperty("type", out var type) || type.ValueKind != JsonValueKind.String ||
                type.GetString() is not ("asset_catalog" or "asset_details" or "asset_thumbnail" or "asset_mesh" or
                    "preview_pictures" or "preview_pictures_cancel" or
                    "resource_identity_project" or "resource_identity_probe" or "resource_identity_schema" or
                    "resource_identity_deliver" or
                    "reconnect" or "parameter_delta"))
                throw new ArgumentException("Unknown scene command.");
            ValidateUniqueProperties(json.RootElement);
            if (type.GetString() == "parameter_delta" &&
                (sequence == 0 || !json.RootElement.TryGetProperty("sequence", out var payloadSequence) ||
                 !payloadSequence.TryGetUInt64(out var value) || value != sequence))
            {
                throw new ArgumentException("Parameter delta sequence must match its frame.");
            }
        }
        catch (Exception ex) when (ex is JsonException or InvalidOperationException or DecoderFallbackException)
        { throw new ArgumentException("Invalid scene command JSON.", nameof(utf8Json), ex); }
        var bytes = new byte[HeaderSize + utf8Json.Length];
        "LFXP"u8.CopyTo(bytes);
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(4), 1);
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(6), (ushort)CompiledPreviewKind.Scene);
        BinaryPrimitives.WriteUInt64LittleEndian(bytes.AsSpan(8), sequence);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(44), (uint)utf8Json.Length);
        utf8Json.CopyTo(bytes.AsSpan(HeaderSize));
        return bytes;
    }

    internal static void ValidateUniqueProperties(JsonElement value)
    {
        if (value.ValueKind == JsonValueKind.Object)
        {
            var names = new HashSet<string>(StringComparer.Ordinal);
            foreach (var property in value.EnumerateObject())
            {
                if (!names.Add(property.Name)) throw new JsonException("Duplicate object property.");
                ValidateUniqueProperties(property.Value);
            }
        }
        else if (value.ValueKind == JsonValueKind.Array)
            foreach (var item in value.EnumerateArray()) ValidateUniqueProperties(item);
    }

    public static byte[] CreateControl(ReadOnlySpan<byte> utf8Json)
    {
        if (utf8Json.Length is 0 or > MaxControlBytes) throw new ArgumentException("Invalid control payload size.");
        try
        {
            _ = new UTF8Encoding(false, true).GetString(utf8Json);
            using var json = JsonDocument.Parse(utf8Json.ToArray(), new JsonDocumentOptions { MaxDepth = 8 });
            PreviewTelemetryStore.ValidateControl(json.RootElement);
        }
        catch (Exception ex) when (ex is JsonException or InvalidOperationException or FormatException or
            KeyNotFoundException or DecoderFallbackException or OverflowException)
        {
            throw new ArgumentException("Invalid preview control JSON.", nameof(utf8Json), ex);
        }
        var bytes = new byte[HeaderSize + utf8Json.Length];
        "LFXP"u8.CopyTo(bytes);
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(4), 1);
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(6), (ushort)CompiledPreviewKind.Control);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(44), (uint)utf8Json.Length);
        utf8Json.CopyTo(bytes.AsSpan(HeaderSize));
        return bytes;
    }

    internal static bool SamePlayback(PreviewPublication previous, PreviewPublication current)
    {
        var left = previous.Playback;
        var right = current.Playback;
        return left is null && right is null || left is not null && right is not null &&
            left.Playing == right.Playing && left.Loop == right.Loop &&
            left.Frame == right.Frame && left.FramesPerSecond == right.FramesPerSecond &&
            left.DebugDrawStopped == right.DebugDrawStopped;
    }

    // The engines start over with the last package when the time goes back: a value that was changed after it is not in there (#138).
    internal static bool GoesBack(PreviewPublication previous, PreviewPublication current) =>
        Seconds(current) < Seconds(previous);

    private static double Seconds(PreviewPublication publication) =>
        publication.Playback is { FramesPerSecond: > 0 } playback ? playback.Frame / playback.FramesPerSecond : 0;

    internal static CompiledPreviewMessage CreatePayload(PreviewPublication publication, CompiledPreviewKind kind,
        byte[] payload, ulong baseSequence)
    {
        var playback = kind == CompiledPreviewKind.Playback;
        var bytes = new byte[checked(HeaderSize + payload.Length)];
        "LFXP"u8.CopyTo(bytes);
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(4), 1);
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(6), (ushort)kind);
        BinaryPrimitives.WriteUInt64LittleEndian(bytes.AsSpan(8), checked((ulong)publication.Sequence));
        BinaryPrimitives.WriteUInt64LittleEndian(bytes.AsSpan(16), playback ? baseSequence : 0);
        var state = publication.Playback;
        var time = state is null ? 0 : state.Frame / state.FramesPerSecond;
        if (!double.IsFinite(time))
        {
            if (kind != CompiledPreviewKind.CompileError) throw new InvalidDataException("Invalid preview playback time.");
            time = 0;
        }
        BinaryPrimitives.WriteInt64LittleEndian(bytes.AsSpan(24), BitConverter.DoubleToInt64Bits(time));
        BinaryPrimitives.WriteInt64LittleEndian(bytes.AsSpan(32), BitConverter.DoubleToInt64Bits(1));
        var flags = (state?.Playing == true ? 1u : 0u) | (state?.Loop == true ? 2u : 0u);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(40), flags);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(44), (uint)payload.Length);
        payload.CopyTo(bytes, HeaderSize);
        return new(bytes, kind, publication);
    }

    internal static CompiledPreviewMessage CreateError(PreviewPublication publication, string diagnostic)
    {
        var error = new byte[MaxErrorBytes];
        Encoding.UTF8.GetEncoder().Convert(diagnostic.AsSpan(), error, true, out _, out var written, out _);
        return CreatePayload(publication, CompiledPreviewKind.CompileError, error[..written], 0);
    }
}
