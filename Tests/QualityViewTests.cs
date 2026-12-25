using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Rendering.Composition;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Gpu;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;

namespace LiberaFx.Tests;

// #391 (docs/design/target-renderers.md §15): the quality levels checked in the Outliner, and what is half transparent because of them.
internal static class QualityViewTests
{
    private const int Low = 0, Medium = 1, High = 2, All = 31;

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Quality view: " + message);
    }

    private static GraphNodeKind Kind(string typeName) => GraphNodeDefinition.All.Single(definition => definition.TypeName == typeName).Kind;

    public static void Run(string? captureDirectory = null)
    {
        State();
        Judgement();
        Schemes();
        Drag();
        if (captureDirectory is not null) Cost();
        try { Interface(captureDirectory); }
        finally { TargetRenderers.Current = []; }
        Console.WriteLine("Quality view tests passed.");
    }

    // What the walk after an edit takes, for the largest bundled effects. Only printed: no limit, because other programs run beside it.
    private static void Cost()
    {
        var root = AppContext.BaseDirectory;
        while (!Directory.Exists(Path.Combine(root, "Assets", "Samples"))) root = Path.GetDirectoryName(root) ?? throw new DirectoryNotFoundException("Assets/Samples");
        static int Count(GraphSnapshot graph) => graph.Nodes.Sum(node => 1 + (node.ChildGraph is { } child ? Count(child) : 0));
        var samples = Directory.GetFiles(Path.Combine(root, "Assets", "Samples"), "*.lfxproj").Select(file =>
        {
            using var stream = new MemoryStream(File.ReadAllBytes(file));
            return (Name: Path.GetFileNameWithoutExtension(file), new ProjectFileService().LoadAsync(stream).GetAwaiter().GetResult().Graph);
        }).OrderByDescending(sample => Count(sample.Graph)).Take(3);
        foreach (var (name, graph) in samples)
        {
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(graph);
            var row = DrawLevelsTree.Build(graph)[0].Node.Id;
            var off = Enumerable.Range(0, QualityLevels.TierCount).Aggregate(graph, (now, tier) => DrawLevelsEdits.SetTierOn(now, row, tier, false));
            Console.WriteLine($"{name}, {Count(graph)} nodes: snapshot {Time(() => workspace.CreateSnapshot())}, nothing off {Time(() => QualityFade.Of(graph, All))}, one row off {Time(() => QualityFade.Of(off, All))}.");
        }

        static string Time(Action action)
        {
            action();
            var times = Enumerable.Range(0, 21).Select(_ =>
            {
                var start = System.Diagnostics.Stopwatch.GetTimestamp();
                action();
                return System.Diagnostics.Stopwatch.GetElapsedTime(start).TotalMilliseconds;
            }).Order().ToArray();
            return $"{times[10]:0.000} ms (most {times[^1]:0.000})";
        }
    }

    private static void State()
    {
        var before = QualityLevels.Tiers;
        try
        {
            QualityLevels.Tiers = QualityLevels.DefaultTiers;
            var state = new QualityViewState();
            var changes = 0;
            state.Changed += (_, _) => changes++;
            Require(state is { AllChecked: true, IsActive: false, Mask: All, Names.Count: 0 } && state.Levels.All(state.IsChecked), "not all levels are checked at first.");
            state.ShowOnly(Low);
            Require(state is { AllChecked: null, IsActive: true, Mask: 1 << Low } && state.Names.SequenceEqual(["Low"]) && changes == 1, "\"only this\" is wrong.");
            state.ShowOnly(Low);
            Require(changes == 1, "the same choice is told again.");
            state.SetChecked(Medium, true);
            Require(state.Mask == 3 && state.Names.SequenceEqual(["Low", "Medium"]), "two levels are wrong.");
            state.SetChecked(Low, false);
            state.SetChecked(Medium, false);
            Require(state is { AllChecked: false, IsActive: false, Mask: All }, "nothing checked must be like all.");
            state.SetAll(true);
            Require(state is { AllChecked: true, Mask: All }, "all is wrong.");
            // The project drops the only checked level: like nothing checked.
            state.ShowOnly(Low);
            changes = 0;
            state.RefreshLevels();
            Require(changes == 0, "unchanged levels are told.");
            QualityLevels.Tiers = [new("Low", false), .. QualityLevels.DefaultTiers.Skip(1)];
            state.RefreshLevels();
            Require(changes == 1 && !state.IsActive && state.Levels.Count == 4 && state.Mask == (All & ~(1 << Low)), "a level that the project dropped still counts.");
        }
        finally { QualityLevels.Tiers = before; }
    }

    private static void Judgement()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var cpu = graph.CreateNode(Kind("CpuParticle"), 0, 0).Id;
        var gpu = GpuParticleEditorService.Create(graph, 0, 200).Id;
        var number = graph.CreateNode(Kind("Float"), 0, 400).Id;
        var group = graph.CreateNode(GraphNodeKind.SpawnableGroup, 0, 600).Id;
        graph.EnterScopeGraph([group]);
        var inner = graph.CreateNode(Kind("CpuParticle"), 0, 0).Id;
        var value = graph.CreateNode(Kind("Float"), 0, 200).Id;
        graph.EnterScopeGraph([]);
        var root = graph.CreateSnapshot();
        GraphNodeSnapshot Node(GraphSnapshot from, Guid id) => from.Nodes.Single(node => node.Id == id);
        Guid[] Cards(GraphNodeSnapshot owner) => [.. DrawLevelsTree.Find(DrawLevelsTree.Build(root), owner.Id)!.Row.Children.Select(row => row.Node.Id)];
        GraphSnapshot Off(GraphSnapshot from, Guid id, params int[] tiers) => tiers.Aggregate(from, (now, tier) => DrawLevelsEdits.SetTierOn(now, id, tier, false));
        void Is(GraphSnapshot from, int levels, Guid id, bool faded, string what) => Require(QualityFade.Of(from, levels).Contains(id) == faded, what);

        Require(QualityFade.Of(root, 1).Count == 0, "nothing is off, but something fades.");
        var card = Cards(Node(root, cpu)).Single();
        var off = Off(root, cpu, Low);
        Require(QualityFade.Of(off, 0).Count == 0, "without a level something fades.");
        Is(off, All, cpu, false, "a draw that is off at Low only fades while every level is checked.");
        Is(off, 1 << Low, cpu, true, "a draw that is off at Low does not fade at Low.");
        Is(off, 1 << Low, card, true, "an owner that is off does not take its card with it.");
        Is(off, 1 << Low, Node(off, cpu).ChildGraph!.Nodes.First(node => node.Kind == Kind("CpuParticleUpdate")).Id, true, "an owner that is off does not take its stages with it.");
        Is(off, 1 << Medium, cpu, false, "a draw that is off at Low fades at Medium.");
        Is(off, 1 << Low | 1 << High, cpu, false, "a draw that is drawn at one checked level fades.");
        Is(off, 1 << Low, gpu, false, "another draw fades.");
        Is(off, 1 << Low, number, false, "a node that draws nothing fades.");
        Is(Off(root, cpu, Low, Medium), 1 << Low | 1 << Medium, cpu, true, "a draw that is off at both checked levels does not fade.");
        // The only card off: nothing of the owner is drawn. Its own stages still run.
        off = Off(root, card, Low);
        Is(off, 1 << Low, cpu, true, "an owner none of whose cards is drawn does not fade.");
        Is(off, 1 << Low, Node(off, cpu).ChildGraph!.Nodes.First(node => node.Kind == Kind("CpuParticleUpdate")).Id, false, "a stage that is not off fades.");
        // A group: some parts off stays normal, the whole row off takes everything.
        off = Off(root, group, Low);
        foreach (var id in new[] { group, inner, value }) Is(off, 1 << Low, id, true, "a group that is off does not take everything inside with it.");
        var two = root with { Nodes = [.. root.Nodes.Select(node => node.Id == group ? node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, Node(root, gpu) with { Id = Guid.NewGuid() }] } } : node)] };
        off = Off(two, inner, Low);
        Is(off, 1 << Low, inner, true, "a draw in a group does not fade.");
        Is(off, 1 << Low, group, false, "a group with one draw off fades.");
        // A Post Process Screen inside a group has no row, so it counts as drawn at every level. At the top it has one.
        var screen = new GraphNodeSnapshot(Guid.NewGuid(), Kind("PostProcessScreen"), "Screen", 0, 0, GraphNodeDefinition.Find(Kind("PostProcessScreen"))!.PortType,
            GraphNodeDefinition.Find(Kind("PostProcessScreen"))!.PortCategory);
        var with = root with { Nodes = [.. root.Nodes.Select(node => node.Id == group ? node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, screen] } } : node)] };
        Is(Off(with, inner, Low), 1 << Low, group, false, "a group with a screen effect that is drawn fades.");
        with = root with { Nodes = [.. root.Nodes, screen] };
        Is(Off(with, screen.Id, Low), 1 << Low, screen.Id, true, "a screen effect that is off does not fade.");
        Is(with, 1 << Low, screen.Id, false, "a screen effect that is on fades.");
        // A row that cannot be read is the converter's to report; the walk after an edit must not fail on it.
        var broken = root with { Nodes = [.. root.Nodes.Select(node => node.Id == cpu ? node with { Parameters = DrawOrderEdits.With(node.Parameters, DrawLevels.RendererParameterId, "string", System.Text.Json.JsonSerializer.SerializeToElement("[1")) } : node)] };
        Require(QualityFade.Of(broken, All).Count == 0, "a row that cannot be read fades something.");
        Is(Off(root, cpu, 0, 1, 2, 3, 4), All, cpu, true, "a draw that is off everywhere is drawn at a checked level.");
    }

    // The text on a half transparent card keeps 3 : 1 in every scheme, or the card is as strong as it may be.
    private static void Schemes()
    {
        Require(ThemeSettingsService.FadedOpacity(Colors.Black, Color.Parse("#202020"), Colors.White, Color.Parse("#464646")) == ThemeSettingsService.LeastFade, "a strong text needs no more than half.");
        Require(ThemeSettingsService.FadedOpacity(Colors.White, Colors.White, Color.Parse("#C0C0C0"), Color.Parse("#C0C0C0")) == ThemeSettingsService.MostFade, "the strongest fade is not kept.");
        var files = Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "ColorSchemes"), "*.json");
        Require(files.Length >= 20, "the colour schemes are missing.");
        foreach (var path in files)
        {
            using var file = System.Text.Json.JsonDocument.Parse(File.ReadAllText(path));
            var palette = file.RootElement.GetProperty("palette");
            if (palette.ValueKind == System.Text.Json.JsonValueKind.Null) continue;
            Color Of(string key) => Color.Parse(palette.GetProperty(key).GetString()!);
            var grey = Color.Parse(file.RootElement.GetProperty("editorColors").GetProperty("NodeNotDrawn").GetString()!);
            var opacity = ThemeSettingsService.FadedOpacity(Of("region"), Of("surface"), Of("foreground"), grey);
            Color Over(Color color) => Color.FromRgb(Mix(color.R, Of("region").R), Mix(color.G, Of("region").G), Mix(color.B, Of("region").B));
            byte Mix(byte top, byte below) => (byte)Math.Round(top * opacity + below * (1 - opacity));
            foreach (var (text, back) in new[] { (Of("foreground"), Of("surface")), (ThemeSettingsService.TextOn(grey, Of("foreground")), grey) })
                Require(ThemeSettingsService.Contrast(Over(text), Over(back)) >= 2.95, $"{Path.GetFileNameWithoutExtension(path)}: the text at {opacity} has a contrast of {ThemeSettingsService.Contrast(Over(text), Over(back)):0.00}.");
        }
    }

    // A dragged card gets its own look back.
    private static void Drag()
    {
        var plain = new Border();
        var faded = new Border { Styles = { new Avalonia.Styling.Style(_ => Avalonia.Styling.Selectors.OfType<Border>(null)) { Setters = { new Avalonia.Styling.Setter(Visual.OpacityProperty, .5) } } } };
        var window = new Window { Content = new StackPanel { Children = { plain, faded } }, Width = 100, Height = 100 };
        window.Show();
        try
        {
            Pump();
            Require(plain.Opacity == 1 && faded.Opacity == .5, "the cards are not ready.");
            foreach (var card in new[] { plain, faded })
            {
                var own = card.Opacity;
                CardDrag.Begin(card);
                CardDrag.Begin(card);
                Require(Math.Abs(card.Opacity - own * CardDrag.Dragged) < 1e-9, "a dragged card is not weaker than it was.");
                CardDrag.End(card);
                Require(card.Opacity == own, "the end of a drag does not restore the card.");
            }
        }
        finally { window.Close(); }
    }

    private static void Pump()
    {
        for (var i = 0; i < 6; i++) Dispatcher.UIThread.RunJobs();
    }

    private static void Interface(string? captureDirectory)
    {
        TargetRenderers.Current = [];
        var model = new MainViewModel();
        var graph = model.Graph!;
        graph.EnterScopeGraph([]);
        var smoke = graph.CreateNode(Kind("CpuParticle"), 20, 220);
        var sparks = GpuParticleEditorService.Create(graph, 500, 220);
        var group = graph.CreateNode(GraphNodeKind.SpawnableGroup, 20, 440);
        graph.EnterScopeGraph([group.Id]);
        var inside = graph.CreateNode(Kind("CpuParticle"), 0, 0);
        graph.EnterScopeGraph([]);
        GraphNodeViewModel Now(Guid id) => graph.Nodes.Single(node => node.Id == id);
        Require(graph.SetQualityOn(smoke.Id, Low, false) && graph.SetQualityOn(sparks.Id, Low, false), "the rows cannot be switched off.");
        var view = new GraphEditorView { DataContext = graph };
        var outlinerModel = new OutlinerViewModel(model.ActiveGraphProvider, model.PreviewVisibility, model.QualityView);
        var outliner = new OutlinerView { DataContext = outlinerModel };
        var layout = new Grid { ColumnDefinitions = new ColumnDefinitions("300,*"), Children = { outliner, view } };
        Grid.SetColumn(view, 1);
        var window = new Window { Content = layout, Width = 1240, Height = 760 };
        window.Show();
        var language = model.Localization.SelectedLanguage;
        var text = LocalizationService.Shared;
        try
        {
            Pump();
            var strength = (double)Application.Current!.FindResource("EffectFadedOpacity")!;
            Border Body(Guid id) => view.GetVisualDescendants().OfType<GraphNodeView>().Single(card => ((GraphNodeViewModel)card.DataContext!).Id == id)
                .GetVisualDescendants().OfType<Border>().Single(item => item.Name == "NodeBody");
            double Row(Guid id) => outliner.GetVisualDescendants().OfType<Grid>().First(row => row.DataContext is OutlinerNode node && node.Id == id && row.ColumnDefinitions.Count == 3).Opacity;
            var button = outliner.GetVisualDescendants().OfType<QualityViewButton>().Single();
            string Shown() => button.GetVisualDescendants().OfType<TextBlock>().First().Text!;
            Require(button is { IsVisible: true, IsChecked: false } && Shown() == text.Get("QualityView.Label", text.Get("QualityView.All")), "the button does not say All.");
            Require(new[] { smoke, sparks, group }.All(node => Body(node.Id).Opacity == 1), "a card is half transparent before anything is unchecked.");
            Shoot("quality-all");

            // The list: every level, "only this" in one click, and it stays open.
            var (step, revision) = (graph.History.CurrentNodeId, graph.History.TimelineRevisionId);
            var before = graph.CreateSnapshot();
            button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            button.Flyout!.ShowAt(button);
            Pump();
            Require(button.IsChecked == false, "opening the list presses the button.");
            var list = (StackPanel)((Flyout)button.Flyout).Content!;
            CheckBox Level(int level) => list.Children.OfType<Grid>().Select(row => (CheckBox)row.Children[0]).Single(check => check.Name == "QualityViewLevel" + level);
            Require(list.Children.Count == 1 + model.QualityView.Levels.Count, "the list has not one row per level.");
            var only = list.Children.OfType<Grid>().Select(row => (Button)row.Children[1]).Single(item => item.Name == "QualityViewOnly" + Low);
            Require(AutomationProperties.GetName(only) == text.Get("QualityView.OnlyName", "Low"), "\"only this\" has no name of its own.");
            only.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Pump();
            Require(button.Flyout.IsOpen, "the list closes while levels are checked.");
            Require(ReferenceEquals(only, list.Children.OfType<Grid>().Select(row => (Button)row.Children[1]).Single(item => item.Name == only.Name)), "the rows are built again, so the focus is lost.");
            Require(Level(Low).IsChecked == true && Level(Medium).IsChecked == false && ((CheckBox)list.Children[0]).IsChecked is null, "the checks do not follow.");
            Require(button.IsChecked == true && Shown() == text.Get("QualityView.Label", "Low") && AutomationProperties.GetName(button) == Shown(), "the button does not show that levels are left out: " + Shown());
            if (captureDirectory is not null) Save(TopLevel.GetTopLevel(list)!, "quality-list");
            Require(Body(smoke.Id).Opacity == strength && Body(sparks.Id).Opacity == strength && Body(group.Id).Opacity == 1, "the cards do not follow the checks.");
            Require(Row(smoke.Id) == strength && Row(group.Id) == 1, "the rows of the Outliner do not follow.");
            Require(Body(smoke.Id).GetVisualDescendants().OfType<TextBlock>().Where(item => item.IsEffectivelyVisible).All(item => item.Foreground is not ISolidColorBrush brush ||
                brush.Color != ((ISolidColorBrush)Application.Current!.FindResource("EffectMutedForegroundBrush")!).Color), "secondary text on a half transparent card is too weak.");
            Require(ReferenceEquals(before, graph.CreateSnapshot()) || GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "the view changes the effect.");
            Require(graph.History.CurrentNodeId == step && graph.History.TimelineRevisionId == revision, "the view makes an undo step.");
            button.Flyout.Hide();
            Pump();
            // On the screen every part of the card is weaker (its last line was written twice over itself, and strong).
            var (bright, all) = (Brightest(group.Id), Brightest(smoke.Id));
            Require(bright > 200 && all < bright * .75, $"a half transparent card has a part as strong as {all} of {bright}.");
            Shoot("quality-low");

            // One node that is both.
            var file = Path.Combine(AppDataDirectory.Root, "quality-view.lfxsettings");
            File.WriteAllText(file, """{ "version": 1 }""");
            Require(model.TeamProfiles.SetProjectSettingsFile(model.TeamProfiles.Active.Id, file), model.TeamProfiles.Status);
            Require(model.TeamProfiles.SaveTargetRenderers(model.TeamProfiles.Active.Id, _ => [new("Godot/compatibility")]), model.TeamProfiles.Status);
            Pump();
            var both = Body(sparks.Id);
            Require(both.Classes.Contains("not-drawn") && both.Opacity == strength && !Body(smoke.Id).Classes.Contains("not-drawn"), "a card cannot be grey and half transparent.");
            Shoot("quality-low-and-grey");

            // Edits, undo and the way into an owner while the view is on.
            Require(graph.SetQualityOn(group.Id, Low, false), "the group cannot be switched off.");
            Pump();
            Require(Now(group.Id).IsFaded && Body(group.Id).Opacity == strength, "an edit does not reach the card.");
            graph.EnterScopeGraph([group.Id]);
            Pump();
            Require(Now(inside.Id).IsFaded, "a node inside an owner that is off is not half transparent.");
            Require(graph.CreateSnapshot().Nodes.Count == before.Nodes.Count, "the walk damages the document.");
            graph.EnterScopeGraph([]);
            graph.History.Undo();
            Pump();
            Require(!Now(group.Id).IsFaded && Now(smoke.Id).IsFaded, "undo does not reach the cards.");

            // The cards of the particle's own pages and of the draw order.
            graph.EnterScopeGraph([smoke.Id]);
            Pump();
            Border[] Cards(Visual parent) => [.. parent.GetVisualDescendants().OfType<Border>().Where(card => card.Classes.Contains("flow-card") && card.IsEffectivelyVisible)];
            if (view.GetVisualDescendants().OfType<CpuParticleFlowView>().SingleOrDefault(item => item.IsEffectivelyVisible) is { } flow)
                Require(Cards(flow) is { Length: > 3 } stages && stages.All(card => card.Opacity == strength), "the stages of a particle that is off are not half transparent.");
            else Require(graph.Nodes.All(node => node.IsFaded), "the graph of a particle that is off is not half transparent.");
            graph.EnterScopeGraph([]);
            var gpuView = new GpuWorkspaceView();
            var gpuWindow = new Window { Content = gpuView, Width = 700, Height = 700 };
            gpuWindow.Show();
            gpuView.Open(graph, sparks.Id);
            Pump();
            Require(Cards(gpuView) is { Length: > 2 } cards && cards.All(card => card.Opacity == strength), "the cards of a GPU particle that is off are not half transparent.");
            model.QualityView.SetAll(true);
            Pump();
            Require(Cards(gpuView).All(card => card.Opacity == 1), "the cards of a GPU particle do not come back.");
            gpuView.CloseWorkspace();
            gpuWindow.Close();
            model.QualityView.ShowOnly(Low);
            graph.ShowDrawOrderOverview();
            Pump();
            var stack = view.GetVisualDescendants().OfType<DrawStackView>().Single();
            Require(Cards(stack) is { Length: 3 } entries && entries.Count(card => card.Opacity == strength) == 2, "the draw order does not follow.");
            graph.EnterScopeGraph([]);

            // All languages, a narrow panel, and the way back.
            foreach (var other in model.Localization.Languages)
            {
                model.Localization.SelectedLanguage = other;
                Pump();
                Require(Shown() == text.Get("QualityView.Label", "Low"), $"the button does not follow the language {other.Id}.");
                if (captureDirectory is not null && other.Id.StartsWith("ja")) Shoot("quality-low-and-grey-ja");
            }
            model.QualityView.SetChecked(Medium, true);
            model.QualityView.SetChecked(High, true);
            layout.ColumnDefinitions[0].Width = new GridLength(190);
            Pump();
            var place = button.TranslatePoint(new Point(button.Bounds.Width, 0), outliner)!.Value;
            Require(place.X <= 190 && place.Y > outliner.GetVisualDescendants().OfType<TextBox>().First().Bounds.Bottom, $"the button leaves a narrow panel ({place}).");
            Require(((string)ToolTip.GetTip(button)!).Contains("Low", StringComparison.Ordinal) && ((string)ToolTip.GetTip(button)!).Contains("High", StringComparison.Ordinal), "the tooltip does not have the whole text.");
            Shoot("quality-narrow");
            foreach (var level in model.QualityView.Levels) model.QualityView.SetChecked(level, false);
            Pump();
            Require(button.IsChecked == false && new[] { smoke, sparks, group }.All(node => Body(node.Id).Opacity == 1), "with nothing checked the graph is half transparent.");

            // Off at every level: no checked level draws it, so it is half transparent with all and with nothing checked too, and it says why.
            foreach (var allChecked in new[] { false, true })
            {
                model.QualityView.SetAll(allChecked);
                foreach (var level in model.QualityView.Levels) graph.SetQualityOn(smoke.Id, level, false); // Low was off before.
                Pump();
                Require(button.IsChecked == false && Body(smoke.Id).Opacity == strength && Row(smoke.Id) == strength && Body(sparks.Id).Opacity == 1, "what is off at every level is not half transparent.");
                var why = text.Get("QualityView.OffEverywhere");
                Require(Now(smoke.Id) is { IsNeverDrawn: true } never && never.NeverDrawnText == why && never.HeaderHelp.Contains(why, StringComparison.Ordinal) &&
                    never.DiagnosticToolTip!.Contains(why, StringComparison.Ordinal) && Now(sparks.Id) is { IsNeverDrawn: false, NeverDrawnText: "" }, "the card does not say that it is off at every level.");
                Require(graph.SetQualityOn(smoke.Id, High, true), "the row cannot be switched on.");
                Pump();
                Require(Body(smoke.Id).Opacity == 1 && Now(smoke.Id) is { IsNeverDrawn: false, NeverDrawnText: "" }, "one level that draws it does not bring the card back.");
            }
            model.QualityView.ShowOnly(Low);
            Pump();
            Require(Body(smoke.Id).Opacity == strength && !Now(smoke.Id).IsNeverDrawn, "a card that is off at the checked level only says that it is never drawn.");
        }
        finally
        {
            model.Localization.SelectedLanguage = language;
            window.Close();
            model.DisposeStorageFiles();
        }

        void Shoot(string name)
        {
            if (captureDirectory is null) return;
            Directory.CreateDirectory(captureDirectory);
            window.UpdateLayout();
            Save(window, name);
        }

        int Brightest(Guid id) => Bright(view.GetVisualDescendants().OfType<GraphNodeView>().Single(card => ((GraphNodeViewModel)card.DataContext!).Id == id)
            .GetVisualDescendants().OfType<Border>().Single(item => item.Name == "NodeBody"));

        // The brightest value inside a card, on the dark scheme this runs with.
        unsafe int Bright(Control body)
        {
            var corner = body.TranslatePoint(default, window)!.Value;
            using var picture = Taken(window);
            var area = new PixelRect((int)corner.X + 1, (int)corner.Y + 1, Math.Max(1, (int)body.Bounds.Width - 2), Math.Max(1, (int)body.Bounds.Height - 2));
            // The picture itself cannot be read; its PNG can.
            using var file = new MemoryStream();
            picture.Save(file, PngBitmapEncoderOptions.Default);
            file.Position = 0;
            using var pixels = WriteableBitmap.Decode(file);
            using var locked = pixels.Lock();
            var brightest = 0;
            for (var y = area.Y; y < area.Bottom; ++y)
            {
                var row = new ReadOnlySpan<byte>((byte*)locked.Address + y * locked.RowBytes, pixels.PixelSize.Width * 4);
                for (var at = area.X * 4; at < area.Right * 4; ++at)
                    if (at % 4 != 3) brightest = Math.Max(brightest, row[at]);
            }
            return brightest;
        }

        void Save(Visual visual, string name)
        {
            using var picture = Taken(visual);
            picture.Save(Path.Combine(captureDirectory!, name + ".png"), PngBitmapEncoderOptions.Default);
        }

        // What the screen shows, not how a RenderTargetBitmap draws it.
        static Bitmap Taken(Visual visual)
        {
            var shown = ElementComposition.GetElementVisual(visual)!;
            var taken = shown.Compositor.CreateCompositionVisualSnapshot(shown, 1);
            var end = DateTime.UtcNow.AddSeconds(20);
            while (!taken.IsCompleted && DateTime.UtcNow < end)
            {
                Dispatcher.UIThread.RunJobs();
                Thread.Sleep(5);
            }
            Require(taken.IsCompleted, "no picture was taken.");
            return taken.Result;
        }
    }
}
