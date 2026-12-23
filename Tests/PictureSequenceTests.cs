using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Sprite;

/// <summary>#400: drawn pictures as PNG files or one sheet: layout, colour and alpha, the loop, the files. No engine, no window.</summary>
internal static class PictureSequenceTests
{
    public static void Run()
    {
        var root = Directory.CreateTempSubdirectory("liberafx-pictures-").FullName;
        try
        {
            VerifySettings();
            VerifySheet(Path.Combine(root, "sheet"));
            VerifyLight(Path.Combine(root, "light"));
            VerifyLoop(Path.Combine(root, "loop"));
            VerifyFiles(Path.Combine(root, "files"));
            VerifyCancel(Path.Combine(root, "cancel"));
        }
        finally { Directory.Delete(root, true); }
        Console.WriteLine("Picture sequence PASS: layout, sheet, light and alpha, loop, files, cancel.");
    }

    private static PictureSequenceSettings Small => new() { Name = "Smoke", Width = 16, Height = 16, Frames = 1, Seconds = 1 };

    private static void VerifySettings()
    {
        var start = new PictureSequenceSettings();
        start.Validate();
        Require(start.Layout() == (8, 8) && start.FramesPerSecond == 32 && start.SourceFrames == 64, "64 frames in 2 s are 8 x 8 at 32 a second.");
        Require((start with { Frames = 30 }).Layout() == (6, 5) && (start with { Frames = 5 }).Layout() == (3, 2) &&
            (start with { Frames = 8, Width = 512, Height = 128 }).Layout() == (2, 4), "The larger side is as small as it can be.");
        var loop = start with { Loop = true, Start = 1 };
        Require(loop.SourceFrames == 80 && loop.SourceTime(0) == 1 && loop.SourceTime(64) == 3, "A loop draws a quarter more, after the end.");
        Refused(start with { Width = 8 }, "16 to 2048");
        Refused(start with { Frames = 513 }, "1 to 512");
        (start with { Output = PictureOutput.Files, Frames = 4096 }).Validate();
        Refused(start with { Width = 2048, Height = 2048 }, "do not fit");
        Refused(start with { Output = PictureOutput.Files, Frames = 300, Width = 1024, Height = 1024 }, "Use fewer or smaller frames.");
        Refused(start with { Output = PictureOutput.Files, Frames = 4096, Loop = true }, "or no loop");
        Refused(start with { Output = PictureOutput.Files, Frames = 4096, Width = 2048, Height = 2048 }, "128.0 GiB");
        Refused(start with { Seconds = 0 }, "length");
        Refused(start with { Start = double.NaN }, "start");
        Refused(start with { Loop = true, Frames = 1 }, "at least 2");
    }

    private static void VerifySheet(string folder)
    {
        // Five frames, each full of its own grey, so that every tile and its border can be told apart.
        var settings = Small with { Name = "My Smoke/2", Frames = 5, Width = 20 };
        var writer = new PictureSequenceWriter(settings);
        for (var frame = 0; frame < 5; frame++) writer.Add(Filled(settings, (frame + 1) / 8f, (frame + 1) / 8f, (frame + 1) / 8f, 1));
        var steps = new List<double>();
        var result = writer.Write(folder, progress: new Steps(steps));
        Require(steps.Count == 6 && steps.SequenceEqual(steps.Order()) && steps[^1] == 1, "The progress rises to 1.");
        // 20 x 16 pixels: 3 x 2 tiles are 60 x 32, 2 x 3 tiles 40 x 48.
        Require(Path.GetFileName(result.Files.Single()) == "My_Smoke_2_2x3.png" && result.CutAtEdge, "One sheet, and the frames reach the border: " + result.Files[0]);
        var (width, height, pixels) = Decode(File.ReadAllBytes(result.Files[0]));
        Require((width, height) == (40, 48), "The sheet is 2 x 3 tiles.");
        for (var frame = 0; frame < 6; frame++)
        {
            int left = frame % 2 * 20, top = frame / 2 * 16;
            Require(pixels[(top * width + left) * 4 + 3] == 0 && pixels[((top + 15) * width + left + 19) * 4 + 3] == 0, "A tile's border is empty.");
            var inside = pixels.AsSpan(((top + 1) * width + left + 1) * 4, 4);
            Require(frame == 5 ? inside[3] == 0 : inside[3] == 255 && Math.Abs(Linear(inside[0]) - (frame + 1) / 8f) < 0.005, $"Tile {frame} holds frame {frame}.");
        }
        var read = PictureSequenceDescription.Read(File.ReadAllBytes(result.DescriptionFile));
        var animation = read.Animation();
        Require(read.Files.SequenceEqual(["My_Smoke_2_2x3.png"]) && read.Brightness == 1 && animation.TextureWidth == 40 && animation.TextureHeight == 48 &&
            animation.Fps == 5 && !animation.Loop && animation.FrameAt(-1, 0.5, true) == animation.Frames[2] &&
            animation.CellFor(animation.Frames[3]) is { X: 20, Y: 16, Width: 20, Height: 16 }, "The description plays the sheet on a sprite.");
        Require(ParticleSpriteAnimation.Compile(animation, null) is { PartCount: 1 }, "A Sprite renderer takes the animation.");
    }

    private static void VerifyLight(string folder)
    {
        // Smoke, half covered smoke with more light than cover, dim fire, fire of 6 times white, and a very faint pixel.
        float[][] pixels = [[0.2f, 0.25f, 0.3f, 0.5f], [0.4f, 0.4f, 0.4f, 0.2f], [0.05f, 0.01f, 0, 0], [6, 2, 0.5f, 0.1f], [0.0001f, 0, 0, 0]];
        var settings = Small with { Output = PictureOutput.Files };
        var picture = new float[16 * 16 * 4];
        for (var index = 0; index < pixels.Length; index++) pixels[index].CopyTo(picture, ((5 + index * 2) * 16 + 5) * 4);
        foreach (var alpha in new[] { PictureAlpha.Straight, PictureAlpha.Premultiplied })
        {
            var writer = new PictureSequenceWriter(settings with { Name = alpha.ToString(), Alpha = alpha });
            writer.Add(picture);
            var result = writer.Write(folder);
            Require(result.Description.Brightness == 6 && result.Description.Alpha == alpha && !result.CutAtEdge, "The brightest light is the brightness.");
            var (_, _, stored) = Decode(File.ReadAllBytes(result.Files[0]));
            for (var index = 0; index < 4; index++)
            {
                var at = ((5 + index * 2) * 16 + 5) * 4;
                var cover = stored[at + 3] / 255.0;
                for (var channel = 0; channel < 3; channel++)
                {
                    // What a sprite adds to the picture: the stored colour, times the cover for straight alpha, times the brightness.
                    var light = Linear(stored[at + channel]) * (alpha == PictureAlpha.Straight ? cover : 1) * 6;
                    var wanted = pixels[index][channel];
                    Require(Math.Abs(light - wanted) < 0.002 + wanted * 0.03, $"{alpha} pixel {index}.{channel}: light {light}, wanted {wanted}.");
                }
                Require(cover >= pixels[index][3] - 0.002 && (alpha == PictureAlpha.Straight || cover <= pixels[index][3] + 0.002), "The cover is never less.");
                Require(index != 0 || Math.Abs(cover - 0.5) < 0.002, "Smoke keeps its cover.");
            }
            Require(stored[(13 * 16 + 5) * 4 + 3] == 0, "Light that nobody can see is empty.");
            var beside = stored.AsSpan((5 * 16 + 4) * 4, 4);
            Require(beside[3] == 0 && (alpha == PictureAlpha.Straight ? beside[..3].SequenceEqual(stored.AsSpan((5 * 16 + 5) * 4, 3)) : beside[2] == 0),
                "Beside a covered pixel straight alpha has its colour, premultiplied alpha nothing.");
        }
        var broken = new PictureSequenceWriter(settings);
        Throws<InvalidDataException>(() => broken.Add(Filled(settings, float.NaN, 0, 0, 0)), "not a number");
        Throws<ArgumentException>(() => broken.Add(new float[4]), "another size");
        Throws<InvalidOperationException>(() => broken.Write(folder), "0 of 1");
    }

    private static void VerifyLoop(string folder)
    {
        // Light that rises by the same step from picture to picture. Eight frames, two of them blended.
        var settings = Small with { Name = "Loop", Output = PictureOutput.Files, Frames = 8, Loop = true };
        var writer = new PictureSequenceWriter(settings);
        for (var index = 0; index < 10; index++) writer.Add(Filled(settings, index / 10f, 0, 0, 1));
        var result = writer.Write(folder);
        var light = result.Files.Select(file => Linear(Decode(File.ReadAllBytes(file)).Pixels[(8 * 16 + 8) * 4])).ToArray();
        double[] wanted = [0.8, 0.5, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7];
        Require(light.Zip(wanted).All(pair => Math.Abs(pair.First - pair.Second) < 0.006), "The loop goes on after its end: " + string.Join(", ", light));
        Require(result.Description.Loop && result.Description.Brightness == 1, "The description says that it loops.");
    }

    private static void VerifyFiles(string folder)
    {
        PictureSequenceResult Write(int frames, bool replace = false, string name = "Smoke")
        {
            var settings = Small with { Name = name, Output = PictureOutput.Files, Frames = frames };
            var writer = new PictureSequenceWriter(settings);
            for (var index = 0; index < frames; index++) writer.Add(Filled(settings, 0.5f, 0.5f, 0.5f, 1));
            return writer.Write(folder, replace);
        }
        string[] Names() => Directory.GetFiles(folder).Select(file => Path.GetFileName(file)!).Order(StringComparer.Ordinal).ToArray();

        Write(3);
        Require(Names().SequenceEqual(["Smoke.pictures.json", "Smoke_0000.png", "Smoke_0001.png", "Smoke_0002.png"]), "Three files and the description: " + string.Join(", ", Names()));
        Throws<IOException>(() => Write(2), "there already");
        var mine = Path.Combine(folder, "Smoke_0005.png");
        File.WriteAllText(mine, "mine");
        Throws<IOException>(() => Write(6, true), "Smoke_0005.png");
        Require(Names().Length == 5 && File.ReadAllText(mine) == "mine", "A refusal changes nothing.");
        Write(2, true);
        Require(Names().SequenceEqual(["Smoke.pictures.json", "Smoke_0000.png", "Smoke_0001.png", "Smoke_0005.png"]) && File.ReadAllText(mine) == "mine",
            "A shorter sequence takes its old frames away and leaves the user's file: " + string.Join(", ", Names()));

        // A description that names other files does not make the writer touch them.
        var outside = Path.Combine(Path.GetDirectoryName(folder)!, "outside.png");
        File.WriteAllText(outside, "mine");
        var description = Path.Combine(folder, "Smoke.pictures.json");
        var changed = PictureSequenceDescription.Read(File.ReadAllBytes(description)) with
            { Files = ["Smoke_0000.png", "Smoke_0001.png", "../outside.png", "Smoke_/../../outside.png"] };
        File.WriteAllBytes(description, changed.Serialize());
        Write(1, true);
        Require(File.Exists(outside) && Names().SequenceEqual(["Smoke.pictures.json", "Smoke_0000.png", "Smoke_0005.png"]), "Only its own files are removed.");
        File.WriteAllText(description, "{}x");
        Throws<InvalidDataException>(() => Write(1, true), "Not a description");
    }

    private static void VerifyCancel(string folder)
    {
        var settings = Small with { Output = PictureOutput.Files, Frames = 4 };
        var writer = new PictureSequenceWriter(settings);
        for (var index = 0; index < 4; index++) writer.Add(Filled(settings, 0.5f, 0.5f, 0.5f, 1));
        using var cancellation = new CancellationTokenSource();
        Throws<OperationCanceledException>(() => writer.Write(folder, progress: new Steps([], () => cancellation.Cancel()), cancellation: cancellation.Token), "");
        Require(!Directory.Exists(folder), "A cancel leaves nothing, not even the folder.");
        var first = writer.Write(folder).Files;
        var before = File.ReadAllBytes(first[2]);
        using var second = new CancellationTokenSource();
        Throws<OperationCanceledException>(() => writer.Write(folder, true, new Steps([], () => second.Cancel()), second.Token), "");
        Require(Directory.GetFiles(folder).Length == 5 && File.ReadAllBytes(first[2]).SequenceEqual(before), "A cancel keeps the earlier sequence.");
    }

    private sealed class Steps(List<double> values, Action? then = null) : IProgress<double>
    {
        public void Report(double value)
        {
            values.Add(value);
            then?.Invoke();
        }
    }

    private static float[] Filled(PictureSequenceSettings settings, float r, float g, float b, float a) =>
        Enumerable.Range(0, settings.Width * settings.Height).SelectMany(_ => new[] { r, g, b, a }).ToArray();

    internal static double Linear(byte value)
    {
        var encoded = value / 255.0;
        return encoded <= 0.04045 ? encoded / 12.92 : Math.Pow((encoded + 0.055) / 1.055, 2.4);
    }

    // Read here and not with a bitmap: a bitmap multiplies by the alpha and loses the colour of empty pixels.
    internal static (int Width, int Height, byte[] Pixels) Decode(byte[] png)
    {
        Require(png.AsSpan(1, 3).SequenceEqual("PNG"u8), "A PNG file.");
        int width = 0, height = 0;
        using var data = new MemoryStream();
        for (var at = 8; at < png.Length;)
        {
            var length = BinaryPrimitives.ReadInt32BigEndian(png.AsSpan(at));
            var kind = Encoding.ASCII.GetString(png, at + 4, 4);
            if (kind == "IHDR") (width, height) = (BinaryPrimitives.ReadInt32BigEndian(png.AsSpan(at + 8)), BinaryPrimitives.ReadInt32BigEndian(png.AsSpan(at + 12)));
            if (kind == "IDAT") data.Write(png, at + 8, length);
            at += length + 12;
        }
        data.Position = 0;
        using var rows = new ZLibStream(data, CompressionMode.Decompress);
        var pixels = new byte[width * height * 4];
        for (var row = 0; row < height; row++)
        {
            Require(rows.ReadByte() == 0, "Rows without a filter.");
            rows.ReadExactly(pixels, row * width * 4, width * 4);
        }
        return (width, height, pixels);
    }

    private static void Refused(PictureSequenceSettings settings, string reason) => Throws<ArgumentException>(settings.Validate, reason);

    private static void Throws<T>(Action action, string reason) where T : Exception
    {
        try { action(); }
        catch (T ex) when (ex.Message.Contains(reason, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"Expected {typeof(T).Name} that says '{reason}'.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
