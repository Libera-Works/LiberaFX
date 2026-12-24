using Avalonia;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;

/// <summary>
/// #357: the pictures of docs/site/noises.md (docs/site/images/editor/noise-*.png): every kind of the Noise card, what its values do, Curl Noise and
/// the presets, drawn by the runtime as the card draws them. <see cref="Check"/> keeps page, pictures and card together.
/// </summary>
internal static class NoiseDocumentationCapture
{
    private const int Size = 192;

    public static void Capture(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute, new documentation capture directory.");
        TestEnvironment.NativeLibrary();
        Directory.CreateDirectory(directory);
        foreach (var (name, picture) in Pictures())
        {
            var frame = picture();
            File.WriteAllBytes(Path.Combine(directory, name + ".png"), ProceduralPictureFile.ToPng(frame));
            var reds = Enumerable.Range(0, Size * Size).Select(i => frame.Pixels[i * 4 + 2] / 255f).Order().ToArray();
            Console.WriteLine($"{name}: middle {reds.Average():0.00}, nearly all from {reds[reds.Length / 50]:0.00} to {reds[^(reds.Length / 50)]:0.00}");
        }
    }

    /// <summary>Both pages show every picture, and each stored picture is the one that the runtime draws today.</summary>
    public static void Check()
    {
        var site = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "docs", "site");
        foreach (var page in new[] { "noises.md", Path.Combine("ja", "noises.md") })
        {
            var text = File.ReadAllText(Path.Combine(site, page));
            foreach (var (name, _) in Pictures())
                Require(text.Contains($"images/editor/{name}.png", StringComparison.Ordinal), $"{page} shows {name}.");
        }
        foreach (var (name, picture) in Pictures())
        {
            var file = Path.Combine(site, "images", "editor", name + ".png");
            Require(File.Exists(file), $"There is a picture {name}. Run Tools/Update-DocumentationScreenshots.py.");
            var (drawn, frame) = (picture(), Pixels(file));
            // One step of 255 of room: a compiler may round the last bit the other way.
            Require(drawn.Pixels.Length == frame.Length && drawn.Pixels.Zip(frame).All(pair => Math.Abs(pair.First - pair.Second) <= 1),
                $"{name}.png is what the noise draws today. Run Tools/Update-DocumentationScreenshots.py.");
        }
    }

    private static IEnumerable<(string Name, Func<ProceduralTexturePreviewFrame> Picture)> Pictures()
    {
        foreach (var kind in NoiseCard.Kinds)
            yield return ("noise-kind-" + kind, () => NoiseKindPictures.Render(ProceduralResourceSchema.NoiseKind, kind, Size));
        // What the values do, each on one kind.
        yield return ("noise-value-manhattan", () => Render(Noise(NoiseCard.WorleyF1, 4, distance: 1)));
        yield return ("noise-value-chebyshev", () => Render(Noise(NoiseCard.WorleyF1, 4, distance: 2)));
        foreach (var octaves in new[] { 1, 3, 7 })
            yield return ("noise-value-octaves-" + octaves, () => Render(Noise(NoiseCard.Fbm, 3, octaves)));
        yield return ("noise-value-stretch", () => Render(Noise(NoiseCard.Fbm, 2, up: 12) with { Stretch = true }));
        yield return ("noise-curl", () => Render(Curl()));
        foreach (var preset in NoisePresets.Ids)
            yield return ("noise-preset-" + preset, () => NoiseKindPictures.Render(
                NoisePresets.Apply(new ProceduralRecipe { Operations = [Noise(2, 4)], OutputRegister = 1 }, 0, preset), Size));
    }

    private static ProceduralPixelOperation Noise(int kind, float scale, float octaves = 5, float up = 0, float distance = 0)
    {
        var noise = ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.NoiseKind, 0) with { Mode = kind, Seed = 3 };
        (noise.Values[0], noise.Values[1], noise.Values[4], noise.Values[6]) = (scale, up == 0 ? scale : up, octaves, distance);
        return noise;
    }

    // One layer and few cells, so that the directions can be seen.
    private static ProceduralPixelOperation Curl()
    {
        var curl = ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.CurlNoiseKind, 0) with { Seed = 3 };
        (curl.Values[0], curl.Values[1], curl.Values[4]) = (3, 3, 1);
        return curl;
    }

    private static ProceduralTexturePreviewFrame Render(ProceduralPixelOperation noise) => NoiseKindPictures.Render(noise, Size);

    private static byte[] Pixels(string file)
    {
        using var stream = File.OpenRead(file);
        using var bitmap = WriteableBitmap.Decode(stream);
        using var locked = bitmap.Lock();
        var pixels = new byte[locked.Size.Width * locked.Size.Height * 4];
        for (var row = 0; row < locked.Size.Height; row++)
            System.Runtime.InteropServices.Marshal.Copy(locked.Address + row * locked.RowBytes, pixels, row * locked.Size.Width * 4, locked.Size.Width * 4);
        if (locked.Format != PixelFormat.Bgra8888) // the drawn pictures are
            for (var at = 0; at < pixels.Length; at += 4) (pixels[at], pixels[at + 2]) = (pixels[at + 2], pixels[at]);
        return pixels;
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
