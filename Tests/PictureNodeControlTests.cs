using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Procedural;
using LiberaFx.Views.Gpu;
using LiberaFx.Views.Procedural;

/// <summary>
/// #357, #356: the controls for picture nodes: the picture list, the colour ramp, the curve over 0 to 1, the 2 × 2 tiles
/// with the PNG file, and the cost marks (--picture-node-controls [capture folder]: pictures in English and Japanese).
/// </summary>
internal static class PictureNodeControlTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Picture node controls: " + message);
    }

    private static string T(string key, params object?[] args) => LocalizationService.Shared.Get("PictureNodes." + key, args);

    public static void Run(string? captureDirectory)
    {
        var text = LocalizationService.Shared;
        var original = text.SelectedLanguage;
        try
        {
            text.SelectedLanguage = text.Languages.Single(item => item.Id == "en");
            Translations();
            RampValues();
            RampEdits();
            RampView();
            Curve();
            Choice();
            Tiles();
            Costs();
            if (captureDirectory is not null)
            {
                var appearance = new ThemeSettingsService();
                foreach (var (language, scheme) in new[] { ("en", ThemeSettingsService.SmokyQuartz), ("ja", ThemeSettingsService.SmokyQuartz), ("en", ThemeSettingsService.Moonstone) })
                {
                    appearance.Apply(appearance.Current with { ColorScheme = scheme });
                    text.SelectedLanguage = text.Languages.Single(item => item.Id == language);
                    Capture(captureDirectory, scheme == ThemeSettingsService.Moonstone ? language + "-light" : language);
                }
            }
        }
        finally { text.SelectedLanguage = original; }
        Console.WriteLine("Picture node controls passed: picture list, colour ramp, curve over 0 to 1, tiles and PNG, cost marks.");
    }

    private static void With(Control control, Action<Window> check, int width = 420, int height = 420)
    {
        var window = new Window { Content = new Border { Padding = new Thickness(12), Child = control }, Width = width, Height = height, ShowActivated = false };
        window.Show();
        try
        {
            Pump(window);
            check(window);
        }
        finally { window.Close(); }
    }

    private static void Pump(Window window)
    {
        window.UpdateLayout();
        Dispatcher.UIThread.RunJobs();
        window.UpdateLayout();
    }

    private static T Named<T>(Control root, string name) where T : Control => root.GetVisualDescendants().OfType<T>().Single(item => item.Name == name);
    private static void Press(Control target, Key key, KeyModifiers modifiers = KeyModifiers.None) =>
        target.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = key, KeyModifiers = modifiers, Source = target });
    private static void Release(Control target, Key key) =>
        target.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyUpEvent, Key = key, Source = target });

    private static void Translations()
    {
        var text = LocalizationService.Shared;
        foreach (var option in new[] { ProceduralResourceSchema.NoiseKind, ProceduralResourceSchema.TilesKind, ProceduralResourceSchema.ShapeKind }.SelectMany(PictureKindOptions.Create))
        {
            Require(text.Get(option.NameKey) != option.NameKey, "a name for " + option.Id);
            Require(text.Get(option.HelpKey!) != option.HelpKey, "a help text for " + option.Id);
        }
        string[] Keys(string language)
        {
            using var stream = Avalonia.Platform.AssetLoader.Open(new Uri($"avares://LiberaFx/Assets/Translations/PictureNodes.{language}.json"));
            using var document = System.Text.Json.JsonDocument.Parse(stream);
            return document.RootElement.EnumerateObject().Select(item => item.Name).ToArray();
        }
        Require(Keys("en").SequenceEqual(Keys("ja")), "both languages have the same texts");
    }

    private static readonly RgbaColor Black = new(0, 0, 0, 1), White = new(1, 1, 1, 1), ClearRed = new(1, 0, 0, 0);
    private static ColorRampData ThreeKeys(ColorRampInterpolation interpolation = ColorRampInterpolation.Linear) =>
        new([new(0, Black), new(.5, ClearRed), new(1, White)], interpolation);
    private static bool Near(double a, double b) => Math.Abs(a - b) < 1e-9;

    private static void RampValues()
    {
        var linear = ThreeKeys();
        Require(linear.Evaluate(.25) is { R: .5, G: 0, A: .5 }, "Linear is half way, with its alpha");
        Require(linear.Evaluate(-1) == Black && linear.Evaluate(2) == White, "the end colours hold");
        Require(Near(ThreeKeys(ColorRampInterpolation.Smooth).Evaluate(.125).R, .15625), "Smooth is the curve of today's Color Ramp");
        var step = ThreeKeys(ColorRampInterpolation.Step);
        Require(step.Evaluate(.4999) == Black && step.Evaluate(.5) == ClearRed && step.Evaluate(1) == White, "Step changes at the key");
        var hard = new ColorRampData([new(0, Black), new(.5, Black), new(.5, White), new(1, White)], ColorRampInterpolation.Linear);
        Require(hard.Evaluate(.4999) == Black && hard.Evaluate(.5) == White, "two keys at one place make a hard edge");
        var many = new ColorRampData(Enumerable.Range(0, 1000).Select(i => new ColorRampKey(i / 999d, new(i, 0, 0, 1))), ColorRampInterpolation.Linear);
        Require(many.Keys.Count == 1000 && Math.Abs(many.Evaluate(.5).R - 499.5) < 1e-6, "a thousand keys work");
        Require(ColorRampData.Default is { Keys.Count: 2, Interpolation: ColorRampInterpolation.Smooth }, "a new ramp has two keys");
    }

    // The owner makes one undo step of each commit, as a node does.
    private sealed class Owner
    {
        private readonly Stack<ColorRampData> _before = [];
        public bool CanUndo => _before.Count > 0;
        public void Undo() => Set(_before.Pop());
        public ColorRampData Stored { get; private set; }
        public ColorRampViewModel Model { get; }
        public int Commits { get; private set; }
        public int Changes { get; private set; }

        public Owner(ColorRampData value)
        {
            Stored = value;
            Model = new(value);
            Model.Changed += _ => Changes++;
            Model.Committed += next =>
            {
                Commits++;
                _before.Push(Stored);
                Set(next);
            };
        }

        private void Set(ColorRampData value) => Model.Value = Stored = value;
    }

    private static void RampEdits()
    {
        var owner = new Owner(ThreeKeys());
        var model = owner.Model;
        model.SelectedIndex = 1;
        model.BeginDrag();
        foreach (var place in new[] { .6, .8, 1.4, .9 }) model.DragTo(place);
        Require(owner.Commits == 0 && owner.Changes == 4 && model.SelectedKey is { Position: .9 }, "a drag shows each move and commits nothing yet");
        model.EndDrag();
        Require(owner.Commits == 1 && owner.Stored.Keys[1].Position == .9, "a drag is one edit");
        owner.Undo();
        Require(model.Value.Equals(ThreeKeys()) && !owner.CanUndo, "one Undo takes the whole drag back");

        model.SelectedIndex = 0;
        model.BeginDrag();
        model.DragTo(.75);
        Require(model.SelectedIndex == 1 && model.SelectedKey.Color == Black, "a key can pass another one and stays selected");
        model.DragTo(.5);
        Require(model.SelectedIndex == 0, "at the place of another key it stays on the side it came from");
        model.CancelDrag();
        Require(model.Value.Equals(ThreeKeys()) && owner.Commits == 1, "a cancelled drag is no edit");
        model.BeginDrag();
        model.DragTo(.3);
        model.DragTo(0);
        model.EndDrag();
        Require(owner.Commits == 1, "a key that came back is no edit");
        model.BeginDrag();
        model.DragTo(.3);
        model.Value = ColorRampData.Default;
        model.DragTo(.6);
        model.EndDrag();
        Require(model.Value.Equals(ColorRampData.Default) && owner.Commits == 1, "a change from outside ends the drag");

        owner = new Owner(ThreeKeys());
        model = owner.Model;
        model.Add(.25);
        Require(model.Value.Keys.Count == 4 && model.SelectedIndex == 1 && model.SelectedKey.Color == new RgbaColor(.5, 0, 0, .5), "a new key takes the colour of its place");
        model.SetColor(new(4, 2, 0, .25));
        Require(model.SelectedKey.Color == new RgbaColor(4, 2, 0, .25), "a colour brighter than 1 and its alpha are kept");
        model.SetColor(new(double.NaN, 0, 0, 1));
        model.SetPosition(double.NaN);
        Require(owner.Commits == 2, "what is not a number is refused");
        model.Interpolation = ColorRampInterpolation.Step;
        model.RemoveSelected();
        Require(owner.Commits == 4 && model.Value.Equals(ThreeKeys(ColorRampInterpolation.Step)), "remove and the choice between keys are one edit each");
        while (model.CanRemove) model.RemoveSelected();
        model.RemoveSelected();
        Require(model.Value.Keys.Count == 1, "the last key stays");
        while (owner.CanUndo) owner.Undo();
        Require(model.Value.Equals(ThreeKeys()), "Undo goes back to the start");
    }

    private static void RampView()
    {
        var owner = new Owner(ThreeKeys());
        var view = new ColorRampView(owner.Model);
        var removedCard = false;
        var host = new Border { Child = view };
        host.KeyDown += (_, e) => removedCard |= e.Key == Key.Delete && e.Source is not TextBox;
        With(host, window =>
        {
            var strip = view.Strip;
            var from = strip.KeyPoint(1);
            var to = new Point(from.X + (strip.KeyPoint(2).X - from.X) / 2, from.Y);
            InProcessInput.Drag(strip, window, from, to, steps: 8);
            Require(owner.Commits == 1 && Math.Abs(owner.Stored.Keys[1].Position - .75) < .005, "dragging a key moves it: " + owner.Stored.Keys[1].Position);
            Require(Named<TextBox>(view, "RampPosition").Text == owner.Stored.Keys[1].Position.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture), "the box shows the place");
            owner.Undo();
            Pump(window);
            Require(Named<TextBox>(view, "RampPosition").Text == "0.5", "the box follows Undo");
            InProcessInput.Click(strip, window, strip.KeyPoint(2));
            Require(owner.Model.SelectedIndex == 2 && owner.Commits == 1, "a click selects and is no edit");

            strip.Focus();
            for (var i = 0; i < 5; i++) Press(strip, Key.Left);
            Release(strip, Key.Left);
            Require(owner.Commits == 2 && Near(owner.Stored.Keys[2].Position, .95), "an arrow key held down is one edit: " + owner.Commits);
            Press(strip, Key.Left, KeyModifiers.Shift);
            Press(strip, Key.Escape);
            Release(strip, Key.Left);
            Require(owner.Commits == 2 && Near(owner.Model.SelectedKey.Position, .95), "Escape takes the move back");
            Press(strip, Key.PageUp);
            Require(owner.Model.SelectedIndex == 1, "Page Up selects the key before");
            Require(AutomationProperties.GetName(strip) == T("Ramp.StripName", 2, 3, "0.5"), "a screen reader gets the key: " + AutomationProperties.GetName(strip));
            Press(strip, Key.Insert);
            Require(owner.Stored.Keys.Count == 4, "Insert adds a key");
            for (var i = 0; i < 6; i++) Press(strip, Key.Delete);
            Require(owner.Stored.Keys.Count == 1 && !removedCard, "Delete removes keys, never the card around them");
            Pump(window);
            Require(!Named<Button>(view, "RampRemove").IsEnabled, "the last key cannot be removed");

            view.PickColor = _ => Task.FromResult<RgbaColor?>(new(0, 1, 0, .5));
            Press(strip, Key.Enter);
            Require(owner.Stored.Keys[0].Color == new RgbaColor(0, 1, 0, .5), "Enter edits the colour with its alpha");
            view.PickColor = _ => Task.FromResult<RgbaColor?>(null);
            var commits = owner.Commits;
            Named<Button>(view, "RampColor").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(owner.Commits == commits, "a cancelled colour is no edit");
            Named<Button>(view, "RampAdd").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Named<ComboBox>(view, "RampInterpolation").SelectedIndex = 2;
            var box = Named<TextBox>(view, "RampPosition");
            box.Text = "0.125";
            Press(box, Key.Enter);
            Require(owner.Commits == commits + 3 && owner.Stored is { Interpolation: ColorRampInterpolation.Step } && owner.Model.SelectedKey.Position == .125,
                "the buttons, the list and the box edit");
            box.Text = "abc";
            Press(box, Key.Enter);
            Require(box.Text == "0.125" && owner.Commits == commits + 3, "what is not a number goes back");
        });
    }

    private static void Curve()
    {
        var start = new UnitCurveData(GpuCurveData.DefaultLinear());
        var model = new UnitCurveViewModel(start);
        var commits = new List<UnitCurveData>();
        model.Committed += commits.Add;
        var view = new UnitCurveView(model);
        var removedCard = false;
        var host = new Border { Child = view };
        host.KeyDown += (_, e) => removedCard |= e.Key == Key.Delete && e.Source is not TextBox;
        With(host, window =>
        {
            var canvas = view.GetVisualDescendants().OfType<GpuCurveCanvas>().Single();
            InProcessInput.Click(canvas, window, new Point(12, canvas.Bounds.Height - 21));
            Require(commits.Count == 0, "a click on the curve is no edit");
            canvas.SetPreset([new(0, 0), new(.5, 1), new(1, 0)]);
            Require(commits.Count == 1 && model.Value.Curve.Keys.Count == 3 && !model.Value.Repeat, "an edit of the curve comes out");
            Named<ComboBox>(view, "CurveOutside").SelectedIndex = 1;
            Require(commits.Count == 2 && model.Value is { Repeat: true, Curve.Keys.Count: 3 }, "Repeat comes out with the curve");
            model.Value = start;
            Pump(window);
            Require(commits.Count == 2 && canvas.Curve.Keys.Count == 2 && Named<ComboBox>(view, "CurveOutside").SelectedIndex == 0, "the view follows Undo");
            for (var i = 0; i < 3; i++) Press(canvas, Key.Delete);
            Require(model.Value.Curve.Keys.Count == 1 && !removedCard, "Delete removes keys, never the card around them");
            Require(view.GetVisualDescendants().OfType<TextBlock>().Any(label => label.Text == T("Curve.In")), "the axis is named for the input, not for time");
        });
    }

    private static void Choice()
    {
        var model = new PictureChoiceViewModel(PictureKindOptions.Create(ProceduralResourceSchema.NoiseKind), "perlin");
        var chosen = new List<string>();
        model.Chosen += chosen.Add;
        var view = new PictureChoiceView(model);
        ((Flyout)view.Flyout!).OverlayDismissEventPassThrough = true;
        With(view, window =>
        {
            Require(AutomationProperties.GetName(view) == $"{T("NoiseKind")}: {T("Noise.Perlin")}", "the button says its value");
            void Open()
            {
                view.Flyout!.ShowAt(view);
                Pump(window);
                Require(ReferenceEquals(view.List.SelectedItem, model.Selected), "the list opens at the value");
            }
            Open();
            Require(view.List.GetRealizedContainers().Count() == PictureKindOptions.Create(ProceduralResourceSchema.NoiseKind).Count &&
                view.List.GetRealizedContainers().All(item => !string.IsNullOrEmpty(AutomationProperties.GetName(item))), "every picture has a name");
            Press(view.List, Key.Down);
            Press(view.List, Key.Left);
            Require(chosen.Count == 0 && view.List.SelectedIndex == 6, "the arrow keys only move: " + view.List.SelectedIndex);
            Press(view.List, Key.Escape);
            Require(chosen.Count == 0 && model.SelectedId == "perlin", "Escape chooses nothing");
            Open();
            Press(view.List, Key.End);
            Press(view.List, Key.Enter);
            Require(chosen.SequenceEqual(["blue"]) && !view.Flyout!.IsOpen, "Enter chooses and closes");
            Open();
            var item = view.List.ContainerFromIndex(1)!;
            // The list is in a popup of its own, which is not a Window, so the events are raised here.
            var pointer = new Pointer(Pointer.GetNextFreeId(), PointerType.Mouse, true);
            item.RaiseEvent(new PointerPressedEventArgs(item, pointer, item, new Point(9, 9), 1,
                new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
            item.RaiseEvent(new PointerReleasedEventArgs(item, pointer, item, new Point(9, 9), 2,
                new(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, MouseButton.Left));
            Require(chosen.SequenceEqual(["blue", "value"]), "a click chooses: " + string.Join(", ", chosen));
            model.Choose(model.Selected!);
            model.SelectedId = "white";
            Require(chosen.Count == 2 && AutomationProperties.GetName(view)!.EndsWith(T("Noise.White"), StringComparison.Ordinal), "the same value and Undo are no edits");
            model.SelectedId = "FromANewerEditor";
            Require(AutomationProperties.GetName(view)!.EndsWith("FromANewerEditor", StringComparison.Ordinal), "a kind that is not known is shown and kept");
        });
    }

    private static void Tiles()
    {
        ProceduralTexturePreviewFrame Numbered(int width, int height) =>
            new(width, height, Enumerable.Range(0, width * height).SelectMany(i => new byte[] { (byte)i, 0, 0, 255 }).ToArray(), false);
        var tiled = ProceduralPictureFile.Tile(Numbered(3, 2));
        Require(tiled is { Width: 6, Height: 4 } && Enumerable.Range(0, 24).All(i => tiled.Pixels[i * 4] == i / 6 % 2 * 3 + i % 6 % 3), "each tile is the same picture");

        var view = new CardPictureView { FileName = "Smoke" };
        var folder = Directory.CreateTempSubdirectory("libera-card-picture-");
        var path = Path.Combine(folder.FullName, "Smoke.png");
        try
        {
            With(view, window =>
            {
                var save = Named<Button>(view, "CardPictureSave");
                Require(!save.IsEnabled, "without a picture there is nothing to save");
                view.RenderForFile = (size, _) => Numbered(size, size);
                view.Show(Numbered(16, 16));
                var image = Named<Image>(view, "CardPicture");
                Require(save.IsEnabled && image.Source!.Size.Width == 16, "the picture is shown");
                Named<ToggleButton>(view, "CardPictureTiles").IsChecked = true;
                Require(image.Source!.Size.Width == 32, "2 × 2 shows four");

                void Save(int size)
                {
                    var task = view.SaveAsync(size);
                    var limit = DateTime.UtcNow.AddSeconds(30);
                    while (!task.IsCompleted && DateTime.UtcNow < limit) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
                    Require(task.IsCompletedSuccessfully, "saving ends");
                }
                string? suggested = null;
                view.PickTarget = name =>
                {
                    suggested = name;
                    return Task.FromResult<PictureTarget?>(new(name, () => Task.FromResult<Stream>(File.Create(path))));
                };
                Save(256);
                using (var saved = new Bitmap(path)) Require(saved.PixelSize == new PixelSize(256, 256), "the file has one tile at the chosen size");
                Require(suggested == "Smoke.png" && Named<TextBlock>(view, "CardPictureStatus").Text == T("Picture.Saved", "Smoke.png", 256), "it says what it saved");
                var before = File.ReadAllBytes(path);
                view.RenderForFile = (_, _) => throw new InvalidDataException("no program");
                Save(512);
                Require(Named<TextBlock>(view, "CardPictureStatus").Text!.Contains("no program") && File.ReadAllBytes(path).SequenceEqual(before),
                    "a failure is told and leaves the old file");
                view.PickTarget = _ => Task.FromResult<PictureTarget?>(null);
                Save(512);
                Require(save.IsEnabled, "a cancelled save can be tried again");
            });
        }
        finally { folder.Delete(true); }
    }

    private sealed class FakeCosts : IPictureCostSource
    {
        private PictureCost? _cost;
        private PictureRefusal? _refusal;
        public PictureCost? Cost { get => _cost; set { (_cost, _refusal) = (value, null); CostChanged?.Invoke(); } }
        public PictureRefusal? Refusal { get => _refusal; set { (_cost, _refusal) = (null, value); CostChanged?.Invoke(); } }
        public event Action? CostChanged;
        public bool Followed => CostChanged is not null;
    }

    private static readonly Guid Card = Guid.NewGuid(), Once = Guid.NewGuid();
    private static PictureCost Cost(double times, long runs = 4, bool texture = true, PictureCalculated calculated = PictureCalculated.ForEachPixel) => new(times * 3, times, 2, 1, calculated, texture,
        new Dictionary<Guid, CardCost> { [Card] = new(runs, 4, ["Displace", "Normal Map"]), [Once] = new(1, 1, []) }, [new(Card, "Clouds", .8, runs), new(Once, "Colour", .2, 1)]);

    private static void Costs()
    {
        var source = new FakeCosts();
        var model = new PictureCostViewModel(source);
        var (asked, jumped) = (0, Guid.Empty);
        model.TextureRequested += () => asked++;
        model.NodeRequested += node => jumped = node;
        var total = new PictureCostView(model);
        var mark = new CardRunsMark(model, Card);
        var once = new CardRunsMark(model, Once);
        With(new StackPanel { Children = { total, mark, once } }, window =>
        {
            T[] Shown<T>(string name) where T : Control => [.. total.Children.OfType<T>().Where(item => item.Name == name)];
            string Facts() => string.Join("\n", Shown<TextBlock>("CostFact").Select(line => line.Text));
            bool Offers() => Shown<Button>("MakeTexture").Length == 1;
            string Number(string name) { Shown<Expander>("CostDetails").Single().IsExpanded = true; return ((Grid)Shown<Expander>("CostDetails").Single().Content!).Children.OfType<TextBlock>().Single(item => item.Name == "Cost" + name).Text!; }
            Require(!total.IsVisible && mark.Text is null, "without a program there is no mark");
            source.Cost = Cost(5);
            Pump(window);
            Require(total.IsVisible && total.Headline == "About 5 times the calculations of a material that only shows a texture", "the ratio: " + total.Headline);
            Require(mark.Text == "runs 4 times" && once.Text is null, "only a card that runs more than once has a mark: " + mark.Text);
            Require(((string)ToolTip.GetTip(mark)!).Contains("Displace, Normal Map"), "the tooltip names who asks");
            Require(Offers() && Facts().Contains(T("Cost.FactTextureStill")), "a picture without particle values can be a texture: " + Facts());
            var shares = Shown<Button>("CostShare");
            Require(shares.Length == 2 && AutomationProperties.GetName(shares[0]) == "Clouds 80 %", "the largest parts: " + string.Join(", ", shares.Select(AutomationProperties.GetName)));
            shares[1].RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(jumped == Once, "a click asks for the node");
            Shown<Button>("MakeTexture").Single().RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(asked == 1, "Make this a texture is asked for");
            Require(!Shown<Expander>("CostDetails").Single().IsExpanded && Number("Calculations") == "15" && Number("Simple") == "3" && Number("Noises") == "2" && Number("TextureReads") == "1", "the numbers are under Details");

            // No cost has a colour or a word of its own, however large it is: fast hardware of one year is slow in another.
            (string?, string?)[] Look() => [.. total.GetVisualDescendants().OfType<TextBlock>().Select(line => (line.Name, line.Foreground?.ToString())), ("mark", mark.Background?.ToString())];
            source.Cost = Cost(5, texture: false);
            Pump(window);
            var look = Look();
            source.Cost = Cost(5000, texture: false);
            Pump(window);
            Require(total.Headline == "About 5,000 times the calculations of a material that only shows a texture" && Look().SequenceEqual(look) && total.IsEnabled, "a large cost looks like a small one: " + total.Headline);
            foreach (var language in new[] { "en", "ja" })
                foreach (var (key, text) in Words(language))
                    Require(!System.Text.RegularExpressions.Regex.IsMatch(text, @"\b(heavy|slow|expensive|fast)\b|重い|重く|遅い|遅く|速い", System.Text.RegularExpressions.RegexOptions.IgnoreCase), $"{language} {key} says how fast a machine is: {text}");
            Require(!Offers(), "particle values: no offer");
            model.RequestTexture();
            Require(asked == 1, "nor by code");

            foreach (var (times, said) in new[] { (1 / 3d, "Cost.Fewer"), (1, "Cost.Same"), (1.49, "Cost.Same") })
            {
                source.Cost = Cost(times);
                Require(total.Headline == T(said), $"{times}: {total.Headline}");
            }
            source.Cost = Cost(1);
            Require(!Offers(), "a material that is as simple as the texture that it would show has no offer");
            source.Cost = Cost(5, texture: false, calculated: PictureCalculated.Once);
            Require(total.Headline == T("Cost.Once") && Facts() == T("Cost.FactOnce"), "a texture that stands still: " + total.Headline);
            source.Cost = Cost(5, texture: false, calculated: PictureCalculated.WhenAValueChanges);
            Require(total.Headline == T("Cost.WhenChanged") && Facts() == T("Cost.FactChanged"), "a texture with a wired value: " + total.Headline);
            source.Cost = Cost(5, texture: false, calculated: PictureCalculated.EveryFrame) with { Resolution = 512, Moves = true };
            Require(total.Headline!.StartsWith("About 5 times") && Facts().Contains("512 × 512") && Facts().Contains("a quarter"), "a texture that moves: " + Facts());
            source.Cost = Cost(5) with { Moves = true };
            Require(Facts().Contains(T("Cost.FactTextureMoving")), "a material that moves: " + Facts());

            source.Cost = Cost(5, runs: 1L << 40);
            Require(mark.Text!.Contains("1,099,511,627,776"), "a very large count is shown: " + mark.Text);
            source.Cost = Cost(5, texture: false) with { ComputedAgain = .24 };
            Require(!Facts().Contains(" % ") && Number("Again") == "24 %", "a small part is only a number: " + Facts());
            source.Cost = Cost(5, texture: false) with { ComputedAgain = .6, Texture = new("Clouds", .4) };
            Require(Facts().Contains("60 % of this") && Facts().Contains("\"Clouds\"") && Facts().Contains("40 %") && !Offers(), "a clear part is told with the node: " + Facts());
            source.Cost = Cost(5, texture: false) with { ComputedAgain = .6 };
            Require(Facts().Contains(T("Cost.AgainHelpParts")), "without such a node it is told too");
            source.Cost = Cost(5) with { ComputedAgain = .6 };
            Require(Offers() && Facts().Contains(T("Cost.AgainHelpWhole")), "the whole picture can be a texture");
            source.Cost = Cost(5) with { Textures = new(12, 12, []) };
            Require(Number("Textures") == "12 / 12" && Shown<TextBlock>("CostError").Length == 0, "the textures are counted");
            source.Cost = Cost(5) with { Textures = new(13, 12, [(13, "Last Picture")]) };
            Require(Number("Textures") == "13 / 12" && Shown<TextBlock>("CostError").Single().Text!.Contains("13: Last Picture") && total.IsEnabled, "above the limit the export stops, with the node, and nothing else is blocked");
            source.Refusal = new("Make 'Clouds' a texture.", true, Card, true);
            Require(total.IsVisible && total.Headline == "Does not fit" && Shown<TextBlock>("CostRefusal").Single().Text == "Make 'Clouds' a texture." && Offers() && mark.Text is null, "a refused picture is told, with the words of the compiler");
            source.Refusal = new("A Curve has no curve.", false, null, false);
            Require(total.IsVisible && total.Headline == T("Cost.Broken") && !Offers(), "so is one with a fault");
            source.Refusal = null;
            Require(!total.IsVisible, "no picture shows nothing");
        });
        model.Dispose();
        Require(!source.Followed, "the closed marks leave the source");
    }

    // The texts about the cost in one language.
    private static IEnumerable<(string Key, string Text)> Words(string language)
    {
        using var stream = Avalonia.Platform.AssetLoader.Open(new Uri($"avares://LiberaFx/Assets/Translations/PictureNodes.{language}.json"));
        using var texts = System.Text.Json.JsonDocument.Parse(stream);
        return [.. texts.RootElement.EnumerateObject().Where(item => item.Name.StartsWith("PictureNodes.Cost.", StringComparison.Ordinal)).Select(item => (item.Name, item.Value.GetString()!))];
    }

    private static void Capture(string directory, string language)
    {
        Directory.CreateDirectory(directory);
        void Save(Control visual, string name)
        {
            using var bitmap = new RenderTargetBitmap(new PixelSize((int)visual.Bounds.Width * 2, (int)visual.Bounds.Height * 2), new Vector(192, 192));
            bitmap.Render(visual);
            bitmap.Save(Path.Combine(directory, $"{name}-{language}.png"), PngBitmapEncoderOptions.Default);
        }
        var options = PictureKindOptions.Create(ProceduralResourceSchema.NoiseKind);
        foreach (var option in options) option.Picture = ProceduralPictureFile.ToBitmap(NoiseKindPictures.Render(ProceduralResourceSchema.NoiseKind, option.Id, 72));
        var choice = new PictureChoiceView(new(options, "fbm"));
        With(choice, window =>
        {
            Save(window, "picture-choice-closed");
            choice.Flyout!.ShowAt(choice);
            Pump(window);
            Save((Control)choice.List.GetVisualAncestors().OfType<FlyoutPresenter>().Single(), "picture-choice-open");
            choice.Flyout.Hide();
        }, 320, 80);

        var fire = new ColorRampViewModel(new([new(0, new(0, 0, 0, 0)), new(.3, new(.45, .05, .6, .6)), new(.55, new(1, .35, .05, 1)),
            new(.8, new(1, .85, .2, 1)), new(1, new(1, 1, 1, 1))])) { SelectedIndex = 2 };
        With(new ColorRampView(fire), window => Save(window, "color-ramp"), 380, 150);
        var step = new ColorRampViewModel(fire.Value.With(ColorRampInterpolation.Step));
        With(new ColorRampView(step), window => Save(window, "color-ramp-step"), 380, 150);

        var curve = new UnitCurveViewModel(new(new GpuCurveData { Keys = [new(0, 0, 0, 0), new(.35, .15, 1, 1), new(.6, .95), new(1, 1)] }));
        With(new UnitCurveView(curve), window => Save(window, "unit-curve"), 380, 330);

        var picture = new CardPictureView { RenderForFile = (size, _) => NoiseKindPictures.Render(ProceduralResourceSchema.NoiseKind, "perlin", size) };
        picture.Show(NoiseKindPictures.Render(ProceduralResourceSchema.NoiseKind, "perlin", 128));
        With(picture, window =>
        {
            Save(window, "card-picture");
            Named<ToggleButton>(picture, "CardPictureTiles").IsChecked = true;
            Pump(window);
            Save(window, "card-picture-tiles");
        }, 300, 260);

        var model = new PictureCostViewModel(new FakeCosts { Cost = Cost(18) });
        With(new StackPanel { Spacing = 10, Children = { new PictureCostView(model), new CardRunsMark(model, Card) } }, window => Save(window, "cost"), 360, 330);
    }
}
