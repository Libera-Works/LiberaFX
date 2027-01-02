using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Procedural;

/// <summary>#357: the Noise card: its kinds, what tiles, scroll, seed, presets, and the card in Stack and in the Inspector of Nodes. A folder gets the pictures in both languages.</summary>
internal static class NoiseCardTests
{
    private static readonly string[] Names = ProceduralResourceSchema.PixelMode(ProceduralResourceSchema.NoiseKind)!.Value.Names;

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    public static void Run(string? captureDirectory)
    {
        TestEnvironment.NativeLibrary();
        Values();
        Tiling();
        ScrollAndSeed();
        BlueRanks();
        Presets();
        Screen();
        Canvas();
        NoiseDocumentationCapture.Check();
        if (captureDirectory is not null) Capture(captureDirectory);
        Console.WriteLine("Noise card checks passed.");
    }

    private static ProceduralPixelOperation Noise(int mode, float scale = 4, uint kind = ProceduralResourceSchema.NoiseKind)
    {
        var noise = ProceduralResourceSchema.CreatePixel(kind, 0) with { Mode = mode };
        noise.Values[0] = scale;
        return noise;
    }

    internal static ProceduralPixelOperation With(ProceduralPixelOperation op, params (int Index, float Value)[] set)
    {
        var values = (float[])op.Values.Clone();
        foreach (var (index, value) in set) values[index] = value;
        return op with { Values = values };
    }

    internal static GraphNodeSnapshot Material(params ProceduralPixelOperation[] operations)
    {
        var definition = GraphNodeDefinition.Find(new("ProceduralMaterial"))!;
        return ProceduralGraph.WithRecipe(new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory),
            new ProceduralRecipe { Operations = operations, OutputRegister = (uint)operations.Length });
    }

    internal static GraphNodeSnapshot Material(ProceduralPixelOperation[] operations, uint output) =>
        ProceduralGraph.WithRecipe(Material(operations), new ProceduralRecipe { Operations = operations, OutputRegister = output });

    internal static float[] At(GraphNodeSnapshot material, float u, float v, double time = 0) => ProceduralTexturePreview.SampleParticle(material, u, v, [1, 1, 1, 1], time);

    private static void Values()
    {
        Require(NoiseCard.Kinds.Count == 14 && NoiseCard.Kinds.Order().SequenceEqual(Names.Order()), "the list has every kind that the compiler knows");
        var definition = ProceduralPixelGraph.Definition(ProceduralResourceSchema.NoiseKind)!;
        // The conditions of the node file and the rule that the stack and the pins use are one.
        for (var mode = 0; mode < Names.Length; ++mode)
            foreach (var stretch in new[] { false, true })
                for (var index = 0; index < 12; ++index)
                {
                    if (ProceduralResourceSchema.PixelParameterName((int)ProceduralResourceSchema.NoiseKind, index) is not { } name) continue;
                    var parameter = definition.Parameters.Single(item => item.Id == ProceduralGraph.ParameterId(name));
                    var met = parameter.EnabledWhen is not { } when || when.IsMet(when.Parameter == NoiseCard.StretchParameter
                        ? JsonSerializer.SerializeToElement(stretch) : JsonSerializer.SerializeToElement(Names[mode]));
                    Require(met == NoiseCard.Uses(Noise(mode) with { Stretch = stretch }, index), $"{Names[mode]} and {name}");
                }
        // A graph keeps everything, also what the kind does not use.
        var saved = With(Noise(NoiseCard.Gabor), (1, 7), (4, 6), (6, 2), (8, 30), (11, 5)) with { Stretch = true, Seed = 9 };
        var read = ProceduralResourceSchema.ReadEffective(Material(saved)).Operations[0];
        Require(read.Mode == NoiseCard.Gabor && read is { Stretch: true, Seed: 9 } && read.Values.SequenceEqual(saved.Values), "a noise comes back as it was saved");
        // Off: Scale up is kept, but does nothing.
        var one = Material(With(Noise(2, 3), (1, 9)));
        Require(At(one, .3f, .7f).SequenceEqual(At(Material(With(Noise(2, 3), (1, 3)) with { Stretch = true }), .3f, .7f)), "one Scale is for both directions");
        Require(!ProceduralResourceSchema.IsOuterPin(Noise(2) with { Exposed = 1u << 4 }, 4) && ProceduralResourceSchema.IsOuterPin(Noise(9) with { Exposed = 1u << 4 }, 4) &&
            !ProceduralResourceSchema.CanExpose(ProceduralResourceSchema.NoiseKind, 6), "only a value that the kind uses is a pin");

        string[] Notes(ProceduralPixelOperation op, int? size = 256) => NoiseCard.Notes(op, size).Select(note => note.Key + ":" + note.Numbers[0]).ToArray();
        Require(Notes(Noise(NoiseCard.Simplex, 5)).SequenceEqual(["NoiseNote.Simplex:6"]) && Notes(Noise(NoiseCard.Simplex, 6)).Length == 0, "an odd Simplex is told");
        Require(Notes(With(Noise(NoiseCard.Simplex, 4), (1, 3)) with { Stretch = true }).SequenceEqual(["NoiseNote.Simplex:4"]) &&
            Notes(With(Noise(NoiseCard.Simplex, 5), (1, 4)) with { Stretch = true }).Length == 0, "only the rows of Simplex must be even");
        Require(Notes(Noise(NoiseCard.Blue, 65)).SequenceEqual(["NoiseNote.Blue:128"]) && Notes(Noise(NoiseCard.Blue, 64)).Length == 0, "blue noise has 64 grains");
        Require(Notes(With(Noise(NoiseCard.Fbm), (4, 12))).SequenceEqual(["NoiseNote.Octaves:6"]) && Notes(With(Noise(NoiseCard.Fbm), (4, 12)), null).Length == 0 &&
            Notes(With(Noise(NoiseCard.Fbm), (4, 6))).Length == 0, "too many octaves are told");
    }

    private static void Tiling()
    {
        for (var mode = 0; mode < Names.Length; ++mode)
            foreach (var (scale, up) in new[] { (1f, 1f), (3, 3), (4, 4), (5, 2) })
            {
                var material = Material(With(Noise(mode, scale), (1, up), (4, 3)) with { Stretch = up != scale });
                var (least, most) = (1f, 0f);
                for (var i = 0; i < 24; ++i)
                {
                    var along = (i + .5f) / 32; // a short binary fraction, so the last bit of the UV is not the difference
                    var (left, right, low, high) = (At(material, 0, along), At(material, 1, along), At(material, along, 0), At(material, along, 1));
                    Require(left.SequenceEqual(right) && low.SequenceEqual(high), $"{Names[mode]} at {scale} x {up} has a seam at {along}");
                    var inside = At(material, along, (i * 7 % 24 + .5f) / 24);
                    Require(inside[0] == inside[1] && inside[1] == inside[2] && inside[2] == inside[3] && inside[0] is >= 0 and <= 1, $"{Names[mode]} has the same number, 0 to 1, in the colours and in alpha: {string.Join(", ", inside)}");
                    (least, most) = (Math.Min(least, inside[0]), Math.Max(most, inside[0]));
                }
                Require(scale == 1 || most - least > .1f, $"{Names[mode]} shows something");
            }
        var curl = Material(Noise(0, 4, ProceduralResourceSchema.CurlNoiseKind));
        var (across, upward, beyond) = (0d, 0d, 0);
        for (var i = 0; i < 1024; ++i)
        {
            var flow = At(curl, (i % 32 + .5f) / 32, (i / 32 + .5f) / 32);
            (across, upward) = (across + flow[0], upward + flow[1]);
            if (flow[0] is < 0 or > 1 || flow[1] is < 0 or > 1) ++beyond;
        }
        Console.WriteLine($"curl noise: mean {across / 1024:0.000} {upward / 1024:0.000}, outside 0 to 1: {beyond} of 1024");
        Require(Math.Abs(across / 1024 - .5) < .02 && Math.Abs(upward / 1024 - .5) < .02 && beyond < 32, "Curl Noise stands still at 0.5, where Displace does not move");
        for (var mode = 0; mode < Names.Length; ++mode)
        {
            // Cell value, Center and Cell UV: a cellular noise has them for each cell, another one is a single cell.
            var cells = mode is >= NoiseCard.WorleyF1 and <= NoiseCard.VoronoiBorders or NoiseCard.VoronoiCells;
            GraphNodeSnapshot Shows(int output) => Material([Noise(mode)], PixelSource.Of(1, output));
            var (value, center, place) = (Shows(1), Shows(2), Shows(3));
            for (var i = 0; i < 24; ++i)
            {
                var along = (i + .5f) / 32;
                Require(At(value, 0, along).SequenceEqual(At(value, 1, along)) && At(value, along, 0).SequenceEqual(At(value, along, 1)), Names[mode] + " has a cell cut at the border");
                var (middle, inside) = (At(center, along, .4f), At(place, along, .4f));
                Require(Math.Abs((along - middle[0]) * (cells ? 4 : 1) + .5f - inside[0]) < 1e-4f && Math.Abs((.4f - middle[1]) * (cells ? 4 : 1) + .5f - inside[1]) < 1e-4f, $"{Names[mode]}: Cell UV counts from the Center");
            }
            Require(!cells || At(value, .1f, .1f)[0] != At(value, .6f, .6f)[0], Names[mode] + " has a value for each cell");
        }
        Require(At(curl, 0, .3125f).SequenceEqual(At(curl, 1, .3125f)), "Curl Noise tiles");
    }

    private static void ScrollAndSeed()
    {
        for (var mode = 0; mode < Names.Length; ++mode)
        {
            var moving = Material(With(Noise(mode), (2, 1), (3, -2), (11, 8)));
            Require(At(moving, .3f, .6f).SequenceEqual(At(moving, .3f, .6f, 8)) && At(moving, .3f, .6f).SequenceEqual(At(Material(Noise(mode)), .3f, .6f)), Names[mode] + " ends as it began");
            Require(Enumerable.Range(1, 7).Any(second => !At(moving, .3f, .6f).SequenceEqual(At(moving, .3f, .6f, second))), Names[mode] + " moves");
            bool Differs(GraphNodeSnapshot other) => Enumerable.Range(0, 32).Any(i => !At(Material(Noise(mode)), i / 32f, .4f).SequenceEqual(At(other, i / 32f, .4f)));
            Require(Differs(Material(Noise(mode) with { Seed = 77 })), Names[mode] + " follows the seed");
            // The Seed input: 0 leaves the picture, another number changes it.
            ProceduralPixelOperation Number(float value) => With(ProceduralResourceSchema.CreatePixel(1, 0), (0, value), (1, 0), (2, 0), (3, 1));
            Require(!Differs(Material(Number(0), Noise(mode) with { InputB = 1 })) && Differs(Material(Number(.37f), Noise(mode) with { InputB = 1 })), Names[mode] + " follows the Seed input");
        }
    }

    private static void BlueRanks()
    {
        Require(BlueNoise.Ranks.Order().SequenceEqual(Enumerable.Range(0, BlueNoise.Count).Select(rank => (ushort)rank)), "each rank is there once");
        // The program has the picture's own numbers: its pixels are those of the file, moved by the seed.
        var picture = NoiseKindPictures.Render(Noise(NoiseCard.Blue, 64), 64);
        var values = Enumerable.Range(0, 4096).Select(i => picture.Pixels[i * 4]).ToArray();
        var expected = BlueNoise.Ranks.Select(rank => (byte)MathF.Round((rank + .5f) / 4096 * 255)).ToArray();
        Require(Enumerable.Range(0, 4096).Any(shift => Enumerable.Range(0, 4096).All(i =>
            values[i] == expected[(i / 64 + shift / 64) % 64 * 64 + (i % 64 + shift % 64) % 64])), "Blue shows the bundled picture");
        // No clumps: beside a dark grain there is hardly another one.
        var pairs = Enumerable.Range(0, 4096).Count(i => values[i] < 26 && values[i / 64 * 64 + (i + 1) % 64] < 26);
        Require(pairs < 8, $"dark grains stand apart: {pairs} pairs");
    }

    private static void Presets()
    {
        ProceduralPixelOperation[] around = [ProceduralResourceSchema.CreatePixel(5, 0), With(Noise(2), (2, 1)) with { Seed = 5, InputA = 0 },
            ProceduralResourceSchema.CreatePixel(18, 0) with { InputA = 2, InputB = 1 }, ProceduralResourceSchema.CreatePixel(41, 0) with { InputA = 2, InputB = 3, Values = [2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] }];
        var recipe = new ProceduralRecipe { Operations = around, OutputRegister = 4 };
        foreach (var kind in new[] { "ProceduralTexture", "ProceduralMaterial" })
            foreach (var preset in NoisePresets.Ids)
            {
                var next = NoisePresets.Apply(recipe, 1, preset);
                ProceduralResourceSchema.Validate(next, kind);
                var added = next.Operations.Length - around.Length;
                Require(added > 0 == NoisePresets.AddsNodes(preset), preset + " says whether it adds nodes");
                var noise = next.Operations.Single(op => op.Id == around[1].Id);
                Require(noise is { Seed: 5 } && noise.Values[2] == 1, preset + " keeps the seed and the scroll");
                var last = (uint)(1 + added + 1);
                Require(next.Operations[^2].InputA == last && next.Operations[^2].InputB == 1 && next.Operations[^1].Values[0] == last && next.OutputRegister == next.Operations.Length,
                    preset + " puts its last node where the noise was read");
                var frame = NoiseKindPictures.Render(NoisePresets.Apply(new ProceduralRecipe { Operations = [Noise(2)], OutputRegister = 1 }, 0, preset), 64);
                var greys = Enumerable.Range(0, 4096).Select(i => (int)frame.Pixels[i * 4]).ToArray();
                Require(greys.Max() - greys.Min() > 90, $"{preset} has contrast: {greys.Min()} to {greys.Max()}");
            }
    }

    internal static void Pump(Window window, Func<bool> done, string what)
    {
        var until = DateTime.UtcNow.AddSeconds(20);
        do { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); if (done()) return; Thread.Sleep(5); } while (DateTime.UtcNow < until);
        throw new InvalidOperationException("Timed out: " + what);
    }

    internal static T? Find<T>(Visual root, string name) where T : Control => root.GetVisualDescendants().OfType<T>().FirstOrDefault(item => item.Name == name && item.IsEffectivelyVisible);
    internal static string[] Labels(Visual root) => root.GetVisualDescendants().OfType<TextBlock>().Where(text => text.IsEffectivelyVisible).Select(text => text.Text ?? "").ToArray();
    internal static string T(string key, params object?[] args) => LocalizationService.Shared.Get("PictureNodes." + key, args);
    internal static void Choose(PictureChoiceView view, string id)
    {
        var model = (LiberaFx.ViewModels.Procedural.PictureChoiceViewModel)typeof(PictureChoiceView)
            .GetField("_model", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!.GetValue(view)!;
        model.Choose(model.Options.Single(option => option.Id == id));
    }

    private static void Screen()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = graph.CreateNode(new("ProceduralTexture"), 0, 0).Id;
        var noise = Noise(2, 5);
        graph.ApplyProceduralRecipe(graph.GetNode(id), new ProceduralRecipe { Operations = [noise], OutputRegister = 1 });
        ProceduralPixelOperation[] Now() => ProceduralResourceSchema.ReadEffective(graph.CreateSnapshot().Nodes.Single(node => node.Id == id)).Operations;
        var view = new ProceduralWorkspaceView();
        var window = new Window { Content = view, Width = 1100, Height = 1000, ShowActivated = false };
        window.Show();
        try
        {
            view.Open(graph, id);
            view.SelectStage(noise.Id);
            Pump(window, () => Find<Image>(view, "CardPicture")?.Source is not null, "the card shows its picture");
            var kinds = Find<PictureChoiceView>(view, "NoiseKind")!;
            Require(!Labels(view).Contains(T("Octaves")) && !Labels(view).Contains(T("ScaleUp")) && Labels(view).Contains(T("Scale")), "Perlin shows only its own values");
            Choose(kinds, "simplex");
            Pump(window, () => Find<TextBlock>(view, "NoiseNotes")?.Text == T("NoiseNote.Simplex", 6), "the card says what Simplex draws with");
            Choose(Find<PictureChoiceView>(view, "NoiseKind")!, "ridged");
            Pump(window, () => Labels(view).Contains(T("Octaves")), "Ridged has octaves");
            Require(Now()[0].Mode == NoiseCard.Ridged && Now()[0].Values[0] == 5, "changing the kind keeps the shared values");
            graph.History.Undo();
            graph.History.Undo();
            Pump(window, () => !Labels(view).Contains(T("Octaves")) && Now()[0].Mode == 2, "each choice is one undo step");
            Find<CheckBox>(view, "NoiseStretch")!.IsChecked = true;
            Pump(window, () => Labels(view).Contains(T("ScaleUp")) && Now()[0].Stretch, "Stretch brings the second Scale");
            // Every preset is in the menu, and its nodes go with one undo.
            var menu = (MenuFlyout)Find<Button>(view, "NoisePresets")!.Flyout!;
            Require(menu.Items.Count == NoisePresets.Ids.Count, "the menu has every preset");
            ((MenuItem)menu.Items[1]!).RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(MenuItem.ClickEvent));
            Pump(window, () => Now().Length == 3, "Warped clouds puts nodes around the noise");
            graph.History.Undo();
            Require(Now().Length == 1 && Now()[0].Stretch, "one undo takes a preset away");
        }
        finally { view.CloseWorkspace(); window.Close(); }
    }

    private static void Canvas()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = graph.CreateNode(new("ProceduralTexture"), 0, 0).Id;
        var noise = Noise(NoiseCard.Fbm);
        graph.ApplyProceduralRecipe(graph.GetNode(id), new ProceduralRecipe { Operations = [noise], OutputRegister = 1 });
        graph.OpenCardDisplay(graph.GetNode(id), nodes: true, [noise.Id]);
        var pane = new NodePropertiesPaneViewModel(new(graph));
        var view = new NodePropertiesView { DataContext = pane };
        var window = new Window { Content = view, Width = 440, Height = 900, ShowActivated = false };
        window.Show();
        try
        {
            string[] Shown() => pane.VisibleParameters.Select(parameter => parameter.Id).ToArray();
            Pump(window, () => Find<PictureChoiceView>(view, "NoiseKind") is not null, "the Inspector has the list of pictures");
            Require(Shown().Contains("octaves") && !Shown().Contains("angle") && !Shown().Contains("scaleV"), "the Inspector shows what belongs to fBm: " + string.Join(", ", Shown()));
            Choose(Find<PictureChoiceView>(view, "NoiseKind")!, "gabor");
            Pump(window, () => Shown().Contains("angle") && !Shown().Contains("octaves"), "the values follow the kind");
            Require(graph.GetNode(noise.Id).VisibleInlineParameters.Any(parameter => parameter.Id == "angle") &&
                graph.GetNode(noise.Id).VisibleInlineParameters.All(parameter => parameter.Id != "octaves"), "and so do those on the node");
            // A pin whose value the new kind does not use goes, and undo brings it back.
            graph.History.Undo();
            graph.SetPinExposed(graph.GetNode(noise.Id), "octaves", true);
            graph.SetParameter(graph.GetNode(noise.Id), "noise", JsonSerializer.SerializeToElement("simplex"));
            graph.SetParameter(graph.GetNode(noise.Id), "scaleU", JsonSerializer.SerializeToElement(3));
            Pump(window, () => Find<TextBlock>(view, "NoiseNotes")?.Text == T("NoiseNote.Simplex", 4), "the note follows the values");
            var before = graph.Nodes.Count;
            graph.ApplyNoisePreset(graph.GetNode(noise.Id), "stone");
            Require(graph.Nodes.Count == before + 5 && graph.IsCardGraph, "a preset puts its nodes on the canvas");
            graph.History.Undo();
            Require(graph.Nodes.Count == before, "one undo takes them away");
        }
        finally { window.Close(); }
    }

    private static void Capture(string directory)
    {
        Directory.CreateDirectory(directory);
        void Save(Control visual, string name)
        {
            using var bitmap = new RenderTargetBitmap(new PixelSize((int)visual.Bounds.Width * 2, (int)visual.Bounds.Height * 2), new Vector(192, 192));
            bitmap.Render(visual);
            bitmap.Save(Path.Combine(directory, name + ".png"), PngBitmapEncoderOptions.Default);
        }
        foreach (var id in NoiseCard.Kinds) File.WriteAllBytes(Path.Combine(directory, $"kind-{id}.png"), ProceduralPictureFile.ToPng(ProceduralPictureFile.Tile(NoiseKindPictures.Render(ProceduralResourceSchema.NoiseKind, id, 192))));
        foreach (var id in NoisePresets.Ids)
            File.WriteAllBytes(Path.Combine(directory, $"preset-{id}.png"), ProceduralPictureFile.ToPng(ProceduralPictureFile.Tile(NoiseKindPictures.Render(
                NoisePresets.Apply(new ProceduralRecipe { Operations = [Noise(2)], OutputRegister = 1 }, 0, id), 192))));
        var appearance = new ThemeSettingsService();
        appearance.Apply(appearance.Current with { ColorScheme = ThemeSettingsService.SmokyQuartz });
        var text = LocalizationService.Shared;
        var (language, nodeLanguage) = (text.SelectedLanguage, text.SelectedNodeLanguage);
        try
        {
            foreach (var shown in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.Languages.Single(item => item.Id == shown);
                text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == shown);
                var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
                var id = graph.CreateNode(new("ProceduralTexture"), 0, 0).Id;
                var noise = With(Noise(NoiseCard.Fbm, 3), (4, 9));
                graph.ApplyProceduralRecipe(graph.GetNode(id), new ProceduralRecipe { Operations = [noise], OutputRegister = 1 });
                var view = new ProceduralWorkspaceView();
                var window = new Window { Content = view, Width = 1000, Height = 1620, ShowActivated = false };
                window.Show();
                try
                {
                    view.Open(graph, id);
                    view.SelectStage(noise.Id);
                    Pump(window, () => Find<Image>(view, "CardPicture")?.Source is not null, "picture");
                    Find<ToggleButton>(view, "CardPictureTiles")!.IsChecked = true;
                    var settled = DateTime.UtcNow.AddSeconds(1);
                    Pump(window, () => DateTime.UtcNow > settled, "settle");
                    Save(view, "card-" + shown);
                    var kinds = Find<PictureChoiceView>(view, "NoiseKind")!;
                    kinds.Flyout!.ShowAt(kinds);
                    settled = DateTime.UtcNow.AddSeconds(1);
                    Pump(window, () => DateTime.UtcNow > settled, "settle");
                    Save((Control)kinds.List.GetVisualAncestors().OfType<FlyoutPresenter>().Single(), "kinds-" + shown);
                    kinds.Flyout!.Hide();
                }
                finally { view.CloseWorkspace(); window.Close(); }
            }
        }
        finally { (text.SelectedLanguage, text.SelectedNodeLanguage) = (language, nodeLanguage); }
    }
}
