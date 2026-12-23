namespace LiberaFx.Services.Bake;

/// <param name="Files">The full paths of the pictures.</param>
/// <param name="CutAtEdge">The drawing reached the border of a picture: it is probably cut off there.</param>
public sealed record PictureSequenceResult(IReadOnlyList<string> Files, string DescriptionFile, PictureSequenceDescription Description, bool CutAtEdge);

/// <summary>
/// Writes drawn pictures as PNG files or as one sheet of tiles (#400, docs/design/fluid-images.md, sections 4 to 6). It takes
/// linear, premultiplied light and does not know who drew it.
/// </summary>
public sealed class PictureSequenceWriter
{
    // Light and cover below half a step of an 8-bit picture are nothing.
    private const float FaintLight = 0.5f / (255f * 12.92f), FaintCover = 0.5f / 255f;
    private const float MaximumLight = 65504; // the largest half float

    private readonly PictureSequenceSettings _settings;
    private readonly List<Half[]> _sources = [];

    public PictureSequenceWriter(PictureSequenceSettings settings)
    {
        settings.Validate();
        _settings = settings;
    }

    /// <summary>The next picture, <see cref="PictureSequenceSettings.SourceTime"/> after time: RGBA, rows from the top, light premultiplied and linear.</summary>
    public void Add(ReadOnlySpan<float> rgba)
    {
        if (_sources.Count == _settings.SourceFrames) throw new InvalidOperationException("All pictures are there already.");
        if (rgba.Length != _settings.Width * _settings.Height * 4) throw new ArgumentException("The picture has another size than the settings.");
        var source = new Half[rgba.Length];
        for (var index = 0; index < rgba.Length; index++)
        {
            if (!float.IsFinite(rgba[index])) throw new InvalidDataException("The picture has a value that is not a number.");
            source[index] = (Half)Math.Clamp(rgba[index], 0, index % 4 == 3 ? 1 : MaximumLight);
        }
        _sources.Add(source);
    }

    /// <summary>Refuses a folder that <see cref="Write"/> would refuse, before the long work of drawing. Leaves nothing there.</summary>
    public void CheckFolder(string folder, bool replace)
    {
        var (name, files) = Names();
        using var _ = new PictureSequenceFiles(folder, name, files, replace);
    }

    private (string Name, string[] Files) Names()
    {
        var name = PictureSequenceFiles.SafeName(_settings.Name);
        var (columns, rows) = _settings.Layout();
        return (name, _settings.Output == PictureOutput.Sheet ? [$"{name}_{columns}x{rows}.png"]
            : Enumerable.Range(0, _settings.Frames).Select(index => $"{name}_{index:0000}.png").ToArray());
    }

    /// <summary>
    /// Writes the files into <paramref name="folder"/>. An error or a cancel leaves the folder as it was. With
    /// <paramref name="replace"/> the files of the earlier sequence of the same name go away, and never another file.
    /// </summary>
    public PictureSequenceResult Write(string folder, bool replace = false, IProgress<double>? progress = null,
        CancellationToken cancellation = default)
    {
        if (_sources.Count != _settings.SourceFrames)
            throw new InvalidOperationException($"{_sources.Count} of {_settings.SourceFrames} pictures are there.");
        cancellation.ThrowIfCancellationRequested();
        var (columns, rows) = _settings.Layout();
        var sheet = _settings.Output == PictureOutput.Sheet;
        var (name, files) = Names();
        var brightness = Brightness();
        var description = new PictureSequenceDescription
        {
            Output = _settings.Output, Width = _settings.Width, Height = _settings.Height, Frames = _settings.Frames,
            Columns = columns, Rows = rows, FramesPerSecond = _settings.FramesPerSecond, Loop = _settings.Loop,
            Alpha = _settings.Alpha, Brightness = brightness, Files = files, Gutter = sheet ? _settings.Gutter : 0,
            WidthMetres = _settings.WidthMetres, HeightMetres = _settings.HeightMetres
        };
        using var output = new PictureSequenceFiles(folder, name, files, replace);

        int width = _settings.Width, height = _settings.Height;
        var sheetPixels = sheet ? new byte[columns * width * rows * height * 4] : [];
        var light = new float[width * height * 4];
        var cut = false;
        for (var frame = 0; frame < _settings.Frames; frame++)
        {
            cancellation.ThrowIfCancellationRequested();
            Blend(frame, light);
            if (_settings.Gutter == 0) cut |= ReachesBorder(light, brightness, clear: sheet);
            var pixels = Encode(light, brightness);
            if (sheet)
                for (var row = 0; row < height; row++)
                    pixels.AsSpan(row * width * 4, width * 4)
                        .CopyTo(sheetPixels.AsSpan(((frame / columns * height + row) * columns + frame % columns) * width * 4));
            else output.Add(files[frame], PngWriter.Rgba8(width, height, pixels));
            progress?.Report((frame + 1d) / (_settings.Frames + 1));
        }
        cancellation.ThrowIfCancellationRequested();
        if (sheet) output.Add(files[0], PngWriter.Rgba8(columns * width, rows * height, sheetPixels));
        cancellation.ThrowIfCancellationRequested();
        output.Commit(description);
        progress?.Report(1);
        return new(files.Select(file => Path.Combine(output.Folder, file)).ToArray(), output.DescriptionFile, description, cut);
    }

    // One number for the whole sequence: one for each frame would flicker.
    private float Brightness()
    {
        var most = 1f;
        foreach (var source in _sources)
            for (var index = 0; index < source.Length; index++)
                if (index % 4 != 3) most = Math.Max(most, (float)source[index]);
        return most;
    }

    // Frame 0 of a soft loop is the picture after the last frame, and the blend ends in an untouched frame: no jump anywhere.
    private void Blend(int frame, float[] light)
    {
        var source = _sources[frame];
        if (frame >= _settings.LoopFrames)
        {
            for (var index = 0; index < light.Length; index++) light[index] = (float)source[index];
            return;
        }
        var after = _sources[_settings.Frames + frame];
        var weight = (float)frame / _settings.LoopFrames;
        for (var index = 0; index < light.Length; index++)
            light[index] = (float)after[index] + ((float)source[index] - (float)after[index]) * weight;
    }

    internal static bool Empty(ReadOnlySpan<float> pixel, float brightness) =>
        pixel[3] < FaintCover && Math.Max(pixel[0], Math.Max(pixel[1], pixel[2])) / brightness < FaintLight;

    // On a sheet the border is made empty: filtering reads half a pixel of the neighbouring tile.
    private bool ReachesBorder(float[] light, float brightness, bool clear)
    {
        int width = _settings.Width, height = _settings.Height;
        var reached = false;
        for (var y = 0; y < height; y++)
            for (var x = 0; x < width; x += y == 0 || y == height - 1 ? 1 : width - 1)
            {
                var pixel = light.AsSpan((y * width + x) * 4, 4);
                reached |= !Empty(pixel, brightness);
                if (clear) pixel.Clear();
            }
        return reached;
    }

    private byte[] Encode(float[] light, float brightness)
    {
        var straight = _settings.Alpha == PictureAlpha.Straight;
        var pixels = new byte[light.Length];
        var covered = new bool[light.Length / 4];
        for (var index = 0; index < covered.Length; index++)
        {
            var pixel = light.AsSpan(index * 4, 4);
            if (Empty(pixel, brightness)) continue;
            covered[index] = true;
            var cover = (byte)MathF.Round(pixel[3] * 255);
            var scale = brightness;
            if (straight)
            {
                // The colour can not be above 1, so light that is stronger than its cover needs more cover.
                var needed = MathF.Ceiling(Math.Max(pixel[0], Math.Max(pixel[1], pixel[2])) / brightness * 255 - 0.0001f);
                cover = (byte)Math.Clamp(Math.Max(needed, cover), 1, 255);
                scale *= cover / 255f;
            }
            for (var channel = 0; channel < 3; channel++) pixels[index * 4 + channel] = Srgb(pixel[channel] / scale);
            pixels[index * 4 + 3] = cover;
        }
        if (straight) SpreadColour(pixels, covered, _settings.Width, _settings.Height);
        return pixels;
    }

    private static byte Srgb(float linear)
    {
        linear = Math.Clamp(linear, 0, 1);
        var encoded = linear <= 0.0031308f ? 12.92f * linear : 1.055f * MathF.Pow(linear, 1 / 2.4f) - 0.055f;
        return (byte)MathF.Round(encoded * 255);
    }

    // Empty pixels take the colour of the nearest covered ones, or filtering gives the drawing a dark rim.
    private static void SpreadColour(byte[] pixels, bool[] covered, int width, int height)
    {
        var queue = new Queue<int>();
        for (var index = 0; index < covered.Length; index++)
            if (covered[index]) queue.Enqueue(index);
        while (queue.TryDequeue(out var from))
        {
            int x = from % width, y = from / width;
            Spread(x - 1, y);
            Spread(x + 1, y);
            Spread(x, y - 1);
            Spread(x, y + 1);

            void Spread(int toX, int toY)
            {
                var to = toY * width + toX;
                if (toX < 0 || toY < 0 || toX >= width || toY >= height || covered[to]) return;
                covered[to] = true;
                pixels.AsSpan(from * 4, 3).CopyTo(pixels.AsSpan(to * 4));
                queue.Enqueue(to);
            }
        }
    }
}
