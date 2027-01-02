using System.Buffers.Binary;
using System.IO.Compression;
using System.Text.Json;

namespace LiberaFx.Services.Preview;

/// <summary>An orthographic box in effect space (X right, Y up, Z forward), in metres: a picture shows its width and height.</summary>
public sealed record PreviewPictureBox(double[] Center, double[] Forward, double[] Up, double Width, double Height, double Depth);

/// <summary>Pictures of an effect that is not the one on show. <paramref name="Steps"/> counts 1/60 s from the start, rising.</summary>
public sealed record PreviewPictureSequence(byte[] Package, int[] Steps, int Width, int Height, uint Seed, PreviewPictureBox Box);

// #400 (docs/design/fluid-images.md section 3): many pictures in linear light with their cover, one message after another.
public sealed partial class PreviewAssetStore
{
    public const string PictureSequenceCapability = "previewPictureSequence";
    public const int MaximumSequenceSteps = 4200;
    private const string PicturesPart = "preview_pictures_part";

    public bool AnyDrawsPictureSequences => telemetry.Clients().Any(peer => Supports(peer.ClientId, PictureSequenceCapability));

    // An engine can have one without the other: Unity draws sequences, and no pictures of the open effect.
    private bool DrawsPictures(Guid peer) => Supports(peer, PicturesCapability) || Supports(peer, PictureSequenceCapability);

    public string? EngineOf(Guid peer) => telemetry.Clients(peer).SingleOrDefault()?.Engine;

    /// <summary>
    /// Gives each picture to <paramref name="picture"/> in order: RGBA, rows from the top, light linear and premultiplied. The
    /// array is used again for the next picture. A cancel also stops the engine.
    /// </summary>
    public async Task PictureSequenceAsync(PreviewPictureSequence sequence, Action<int, float[]> picture, Guid? clientId = null,
        CancellationToken cancellation = default)
    {
        if (sequence.Steps.Length == 0 || sequence.Steps[0] < 0 || sequence.Steps[^1] > MaximumSequenceSteps ||
            sequence.Steps.Zip(sequence.Steps.Skip(1)).Any(pair => pair.First >= pair.Second))
            throw new ArgumentException("The times of the pictures must rise by at least 1/60 s.");
        var reader = new SequenceReader(sequence, picture);
        var box = sequence.Box;
        var package = Convert.ToBase64String(Compress(sequence.Package));
        if (package.Length > CompiledPreviewProtocol.MaxSceneBytes - 64 * 1024)
            throw new InvalidDataException("This effect is too large to send for pictures (1 MiB compressed). Copy the fluid into an effect of its own.");
        var response = await RequestAsync("pictureSequence", clientId, PictureSequenceCapability, PicturesResult, request => new
        {
            type = "preview_pictures", requestId = request, format = "rgb16f", package, packageBytes = sequence.Package.Length,
            steps = sequence.Steps, width = sequence.Width, height = sequence.Height, seed = sequence.Seed,
            view = new { center = box.Center, forward = box.Forward, up = box.Up, width = box.Width, height = box.Height, depth = box.Depth }
        }, cancellation, PicturesTimeoutSeconds, reader.Take);
        if (response.GetProperty("pictures").GetInt32() != sequence.Steps.Length || !reader.Complete)
            throw new InvalidDataException("The engine did not send all pictures.");
    }

    // Best effort: an engine that has gone has stopped anyway.
    private async Task StopSequenceAsync(Guid request, Guid peer)
    {
        try
        {
            await telemetry.SceneControlAsync(JsonSerializer.SerializeToUtf8Bytes(
                new { type = "preview_pictures_cancel", requestId = request }), peer, PictureSequenceCapability);
        }
        catch (Exception ex) when (ex is not OutOfMemoryException) { }
    }

    private static byte[] Compress(byte[] bytes)
    {
        using var output = new MemoryStream();
        using (var zlib = new ZLibStream(output, CompressionLevel.Optimal, leaveOpen: true)) zlib.Write(bytes);
        return output.ToArray();
    }

    // One part is some rows of one picture, drawn once before black and once before white: three half floats a pixel.
    private sealed class SequenceReader(PreviewPictureSequence sequence, Action<int, float[]> picture)
    {
        private readonly float[] _light = new float[sequence.Width * sequence.Height * 4];
        private int _index, _row;

        public bool Complete => _index == sequence.Steps.Length && _row == 0;

        public void Take(JsonElement part)
        {
            var rows = part.GetProperty("rows").GetInt32();
            if (_index >= sequence.Steps.Length || part.GetProperty("index").GetInt32() != _index ||
                part.GetProperty("row").GetInt32() != _row || rows < 1 || rows > sequence.Height - _row)
                throw new InvalidDataException("A part of the pictures is missing or came twice.");
            var pixels = rows * sequence.Width;
            var black = Expand(part.GetProperty("black"), pixels * 6);
            var white = Expand(part.GetProperty("white"), pixels * 6);
            var target = _light.AsSpan(_row * sequence.Width * 4, pixels * 4);
            for (var pixel = 0; pixel < pixels; pixel++)
            {
                var behind = 0f;
                for (var channel = 0; channel < 3; channel++)
                {
                    var at = (pixel * 3 + channel) * 2;
                    var light = (float)BinaryPrimitives.ReadHalfLittleEndian(black.AsSpan(at));
                    behind += (float)BinaryPrimitives.ReadHalfLittleEndian(white.AsSpan(at)) - light;
                    target[pixel * 4 + channel] = Math.Max(light, 0);
                }
                // What is left of the white behind it is what the drawing does not cover, for every way of blending.
                target[pixel * 4 + 3] = Math.Clamp(1 - behind / 3, 0, 1);
            }
            _row += rows;
            if (_row < sequence.Height) return;
            _row = 0;
            picture(_index++, _light);
        }

        private static byte[] Expand(JsonElement value, int length)
        {
            var bytes = new byte[length];
            using var zlib = new ZLibStream(new MemoryStream(value.GetBytesFromBase64()), CompressionMode.Decompress);
            zlib.ReadExactly(bytes);
            return zlib.ReadByte() < 0 ? bytes : throw new InvalidDataException("A part of a picture is too long.");
        }
    }
}
