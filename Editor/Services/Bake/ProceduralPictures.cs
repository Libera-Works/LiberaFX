using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;

namespace LiberaFx.Services.Bake;

/// <param name="NoAlpha">The texture has colours and no alpha anywhere: the pictures are empty.</param>
/// <param name="CutValues">Values below 0 became 0: a picture file holds none.</param>
public sealed record ProceduralPictureResult(PictureSequenceResult Pictures, bool NoAlpha, bool CutValues);

/// <summary>#425: a Procedural Texture written as pictures. The editor draws them itself, with the evaluator of its previews.</summary>
public static class ProceduralPictures
{
    /// <summary>What the window starts with: with the empty tile, 4 x 4 tiles.</summary>
    public static PictureSequenceSettings Start { get; } = new() { Name = "Texture", Frames = 15, Seconds = 1, EmptyTile = true };

    public static bool UsesTime(GraphNodeSnapshot texture)
    {
        using var program = Program(texture);
        return program.UsesTime;
    }

    /// <summary>What is really written: a picture that does not change with time is one frame, and one frame needs no empty tile.</summary>
    public static PictureSequenceSettings Effective(PictureSequenceSettings settings, bool usesTime) =>
        usesTime ? settings : settings with { Frames = 1, Loop = false, EmptyTile = false };

    public static ProceduralPictureResult Write(GraphNodeSnapshot texture, PictureSequenceSettings settings, string folder, bool replace,
        IProgress<double>? progress = null, CancellationToken cancellation = default)
    {
        using var program = Program(texture);
        settings = Effective(settings, program.UsesTime);
        settings.Validate();
        var (columns, rows) = settings.Layout();
        // A picture that reaches the edge of its tile would lose its outermost pixels, or show those of its neighbour.
        if (columns * rows > 1 && Enumerable.Range(0, settings.SourceFrames).Any(frame => ReachesEdge(program, settings, settings.SourceTime(frame), cancellation)))
            settings = settings with { Gutter = 1 };
        var writer = new PictureSequenceWriter(settings);
        writer.CheckFolder(folder, replace);
        bool colour = false, noAlpha = true, cut = false;
        for (var frame = 0; frame < settings.SourceFrames; frame++)
        {
            var light = new float[settings.Width * settings.Height * 4];
            var time = settings.SourceTime(frame);
            Draw(program, settings, time, light, cancellation);
            for (var pixel = 0; pixel < light.Length; pixel += 4)
            {
                var alpha = Math.Clamp(light[pixel + 3], 0, 1);
                noAlpha &= alpha == 0;
                for (var channel = 0; channel < 3; channel++)
                {
                    ref var value = ref light[pixel + channel];
                    colour |= value != 0;
                    cut |= value < -0.001f && alpha > 0;
                    value *= alpha;
                }
                light[pixel + 3] = alpha;
            }
            writer.Add(light);
            progress?.Report((frame + 1) * 0.9 / settings.SourceFrames);
        }
        var written = writer.Write(folder, replace, progress is null ? null : new Rest(progress), cancellation);
        return new(written, colour && noAlpha, cut);
    }

    private static ProceduralPixelEvaluator Program(GraphNodeSnapshot texture)
    {
        if (ProceduralResourceSchema.Name(texture.Kind) != "ProceduralTexture") throw new ArgumentException("Select a Procedural Texture.");
        // No node of a texture reads the particle: Core refuses the program otherwise.
        return new(Convert.FromBase64String(ProceduralTexturePreview.Key(texture)), new float[ProceduralPixelEvaluator.ParticleValues]);
    }

    private static void Draw(ProceduralPixelEvaluator program, PictureSequenceSettings settings, double time, float[] light, CancellationToken cancellation)
    {
        int gutter = settings.Gutter, width = settings.Width - 2 * gutter, height = settings.Height - 2 * gutter;
        var options = new ParallelOptions { CancellationToken = cancellation };
        if (width != height)
        {
            Parallel.For(0, settings.Height, options, y =>
            {
                var rgba = new float[4];
                for (var x = 0; x < settings.Width; x++)
                {
                    Sample(program, settings, x, y, time, rgba);
                    rgba.CopyTo(light, (y * settings.Width + x) * 4);
                }
            });
            return;
        }
        const int band = 16;
        Parallel.For(0, (height + band - 1) / band, options, part =>
        {
            int first = part * band, lines = Math.Min(band, height - first);
            var rgba = new float[width * lines * 4];
            program.Draw(width, first, lines, time, rgba);
            for (var line = 0; line < lines; line++)
                rgba.AsSpan(line * width * 4, width * 4).CopyTo(light.AsSpan(((first + line + gutter) * settings.Width + gutter) * 4));
        });
        if (gutter == 0) return;
        // The gutter repeats the nearest pixel of the picture.
        for (var y = 0; y < settings.Height; y++)
            for (var x = 0; x < settings.Width; x++)
            {
                var from = (Math.Clamp(y, gutter, gutter + height - 1) * settings.Width + Math.Clamp(x, gutter, gutter + width - 1)) * 4;
                light.AsSpan(from, 4).CopyTo(light.AsSpan((y * settings.Width + x) * 4));
            }
    }

    // The middle of a pixel, as the engines draw the texture. In the gutter it is the nearest pixel of the picture.
    private static void Sample(ProceduralPixelEvaluator program, PictureSequenceSettings settings, int x, int y, double time, float[] rgba)
    {
        int gutter = settings.Gutter, width = settings.Width - 2 * gutter, height = settings.Height - 2 * gutter;
        program.Sample((Math.Clamp(x - gutter, 0, width - 1) + .5f) / width, (Math.Clamp(y - gutter, 0, height - 1) + .5f) / height, time, rgba);
    }

    private static bool ReachesEdge(ProceduralPixelEvaluator program, PictureSequenceSettings settings, double time, CancellationToken cancellation)
    {
        cancellation.ThrowIfCancellationRequested();
        int width = settings.Width, height = settings.Height;
        var rgba = new float[4];
        for (var y = 0; y < height; y++)
            for (var x = 0; x < width; x += y == 0 || y == height - 1 ? 1 : width - 1)
            {
                Sample(program, settings, x, y, time, rgba);
                var alpha = Math.Clamp(rgba[3], 0, 1);
                for (var channel = 0; channel < 3; channel++) rgba[channel] *= alpha;
                if (!PictureSequenceWriter.Empty(rgba, 1)) return true;
            }
        return false;
    }

    private sealed class Rest(IProgress<double> progress) : IProgress<double>
    {
        public void Report(double value) => progress.Report(0.9 + value * 0.1);
    }
}
