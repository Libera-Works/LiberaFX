using System.Text.Json;

namespace LiberaFx.Services.Preview;

/// <summary>What a set of preview pictures shows; two sets with equal settings can be compared (#354).</summary>
public sealed record PreviewPictureSettings(int[] Frames, int Size, uint Seed, double[] Background, double[] Camera, double[] Target)
{
    public const double FramesPerSecond = 60;

    public bool SameView(PreviewPictureSettings other) => Size == other.Size && Seed == other.Seed &&
        Frames.SequenceEqual(other.Frames) && Background.SequenceEqual(other.Background) &&
        Camera.SequenceEqual(other.Camera) && Target.SequenceEqual(other.Target);
}

public sealed record PreviewPictures(PreviewPictureSettings Settings, long ProgramSequence, byte[][] Images, bool[] Ended);

// #354 (docs/design/preview-pictures.md): pictures of the open effect at given times, drawn by a connected engine in a
// world of their own.
public sealed partial class PreviewAssetStore
{
    public const string PicturesCapability = "previewPictures";
    private const string PicturesResult = "preview_pictures_result";
    private const int PicturesTimeoutSeconds = 90;

    /// <summary>The peers that draw pictures, so a caller can tell "nothing connected" from "this engine cannot".</summary>
    public bool AnyDrawsPictures => telemetry.Clients().Any(peer => Supports(peer.ClientId, PicturesCapability));

    public async Task<PreviewPictures> PicturesAsync(PreviewPictureSettings settings, Guid? clientId = null,
        CancellationToken cancellation = default)
    {
        Validate(settings);
        var peer = SelectPeer(clientId, PicturesCapability);
        await WaitForProgramAsync(peer, cancellation);
        var response = await RequestAsync("pictures", peer, PicturesCapability, PicturesResult, request => new
        {
            type = "preview_pictures", requestId = request,
            times = settings.Frames.Select(frame => frame / PreviewPictureSettings.FramesPerSecond).ToArray(),
            size = settings.Size, seed = settings.Seed, background = settings.Background,
            camera = settings.Camera, target = settings.Target
        }, cancellation, PicturesTimeoutSeconds);
        var images = response.GetProperty("images").EnumerateArray()
            .Select(image => Convert.FromBase64String(image.GetString() ?? "")).ToArray();
        var ended = response.GetProperty("ended").EnumerateArray().Select(value => value.GetBoolean()).ToArray();
        if (images.Length != settings.Frames.Length || ended.Length != images.Length ||
            response.GetProperty("mime").GetString() != "image/jpeg" || response.GetProperty("size").GetInt32() != settings.Size ||
            images.Any(image => image.Length < 4 || image[0] != 0xFF || image[1] != 0xD8))
            throw new InvalidDataException("The engine sent invalid preview pictures.");
        var sequence = response.GetProperty("programSequence").GetInt64();
        if (telemetry.Clients(peer).SingleOrDefault()?.SentProgramSequence is { } sent && sent > sequence)
            throw new InvalidOperationException("The effect changed while the pictures were drawn. Ask again.");
        return new(settings, sequence, images, ended);
    }

    // An edit made just before the call is still on its way: the pictures must show it.
    private async Task WaitForProgramAsync(Guid peer, CancellationToken cancellation)
    {
        var deadline = DateTime.UtcNow + TimeSpan.FromSeconds(20);
        do
        {
            await Task.Delay(250, cancellation);
            var client = telemetry.Clients(peer).SingleOrDefault() ??
                throw new InvalidOperationException("The engine disconnected.");
            if (client.SentProgramSequence is not null && client.SentProgramSequence == client.AcknowledgedProgramSequence) return;
        } while (DateTime.UtcNow < deadline);
        throw new InvalidOperationException("The engine has not taken the effect yet. Check that it compiles (libera_graph_compile_spawnable) and that the engine shows it.");
    }

    private static void Validate(PreviewPictureSettings settings)
    {
        static bool Numbers(double[] values, double limit) => values is { Length: 3 } &&
            values.All(value => double.IsFinite(value) && Math.Abs(value) <= limit);
        if (settings.Frames is not { Length: >= 1 and <= 16 } || settings.Frames[0] < 0 || settings.Frames[^1] > 1800 ||
            settings.Frames.Zip(settings.Frames.Skip(1)).Any(pair => pair.First >= pair.Second))
            throw new ArgumentException("Give 1 to 16 different times, rising, from 0 to 30 seconds (steps of 1/60 s).");
        if (settings.Size is < 64 or > 512) throw new ArgumentException("Picture size must be 64..512.");
        if (!Numbers(settings.Background, 1) || settings.Background.Any(value => value < 0))
            throw new ArgumentException("The background is three numbers from 0 to 1.");
        if (!Numbers(settings.Camera, 100_000) || !Numbers(settings.Target, 100_000) ||
            settings.Camera.Zip(settings.Target).Sum(pair => Math.Abs(pair.First - pair.Second)) < 0.01)
            throw new ArgumentException("Camera and target are three numbers each, in metres, at different places.");
    }
}
