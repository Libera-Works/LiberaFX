using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

/// <summary>#519: a card shows only the inputs in use, on demand.</summary>
internal static class FoldedInputsTests
{
    public static void Run()
    {
        var pictures = Environment.GetEnvironmentVariable("LIBERAFX_FOLDED_PICTURES");
        Card(pictures);
        DrawnWire(pictures);
        OwnValues();
        Formulas(pictures);
        EveryKind();
        Groups();
        SavedAndOpened();
        SamePackages();
        Console.WriteLine("Folded inputs: the card, a drawn wire, groups, the saved project and the packages of the samples passed.");
    }

    /// <summary>#621: an input with a formula is in use, also while the formula has a mistake.</summary>
    private static void Formulas(string? pictures)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = graph.CreateNode(new("Fbm"), 80, 80);
        var all = node.VisibleInputPorts.Count;
        var numbers = node.RowParameters.Where(item => item.Type == "float" && node.VisibleInputPorts.Any(port => port.Id == item.Id)).Select(item => item.Id).ToArray();
        var (first, second) = (numbers[0], numbers[^1]);
        NodeParameterEditorViewModel Row(string id) => new(graph, graph.GetNode(node.Id), graph.GetNode(node.Id).RowParameters.First(item => item.Id == id));
        using var shown = new Shown(graph, 700, 700);
        node.FoldInputs(true);
        shown.Pump();
        Require(Rows(node).SequenceEqual(["+" + all]) && all >= 4, "The card is folded: " + string.Join(" ", Rows(node)));
        using (var row = Row(first)) row.ValueText = "=time * 2";
        shown.Pump();
        node = graph.GetNode(node.Id);
        Require(graph.GetExpressionText(node, first) is not null && node.AreInputsFolded && Rows(node).SequenceEqual([first, "+" + (all - 1)]), "An input with a formula is in use: " + string.Join(" ", Rows(node)));
        if (pictures is not null) shown.Save(pictures, "folded-formula");
        Require(shown.Card(node).GetVisualDescendants().OfType<Control>().Any(field => field.Name == "FormulaInput" && field.IsEffectivelyVisible), "The folded card shows the field of the formula.");
        node.FoldInputs(false);
        node.FoldInputs(true);
        Require(Rows(node).SequenceEqual([first, "+" + (all - 1)]), "A new fold leaves the formula in sight: " + string.Join(" ", Rows(node)));
        using (var row = Row(second))
        {
            row.ValueText = "=tmie";
            Require(row.FormulaMistake is not null, "'tmie' is no mistake.");
        }
        node = graph.GetNode(node.Id);
        node.FoldInputs(false);
        node.FoldInputs(true);
        shown.Pump();
        Require(Rows(node).SequenceEqual([first, second, "+" + (all - 2)]), "A formula with a mistake stays in sight: " + string.Join(" ", Rows(node)));
        graph.RemoveFormula(node, graph.GetNode(node.Id).RowParameters.First(item => item.Id == first), JsonSerializer.SerializeToElement(0));
        node = graph.GetNode(node.Id);
        node.FoldInputs(false);
        node.FoldInputs(true);
        Require(Rows(node).SequenceEqual([second, "+" + (all - 1)]), "Without its formula the input folds away: " + string.Join(" ", Rows(node)));
    }

    /// <summary>A group with 17 inputs, as a designer publishes them.</summary>
    private static GraphNodeViewModel Many(GraphWorkspaceViewModel graph, double x, double y, params string[] names)
    {
        var node = graph.CreateNode(GraphNodeKind.GraphGroup, x, y);
        var inner = graph.OpenInlineGraph(node);
        if (names.Length == 0) names = ["Rate", "Speed", "Size", "Life", "Spread", "Gravity", "Drag", "Spin", "Glow", "Fade In", "Fade Out", "Noise", "Noise Speed", "Red", "Green", "Blue", "Opacity"];
        foreach (var name in names)
            inner.RenameNode(inner.CreateNode(new("GroupInputFloat"), 80, 80 + 90 * inner.Nodes.Count), name);
        return graph.GetNode(node.Id);
    }

    private static string[] Rows(GraphNodeViewModel node) => [.. node.CardInputs.Select(row => row is GraphInputPortItem item ? item.Port.Id : "+" + ((GraphFoldedInputs)row).Count)];

    private static void Card(string? pictures)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = Many(graph, 80, 80);
        var small = graph.CreateNode(GraphNodeKind.Add, 80, 900);
        var number = graph.CreateNode(GraphNodeKind.Float, 80, 1200);
        var all = node.VisibleInputPorts.Count;
        Console.WriteLine($"  the card with many inputs: {all}");
        Require(node.CanFoldInputs && !small.CanFoldInputs && Rows(node).Length == all, "A card with many unused inputs can be folded, and shows them all until then.");
        using var shown = new Shown(graph, 700, 1000);
        if (pictures is not null) shown.Save(pictures, "all");
        var height = shown.Card(node).Bounds.Height;
        Require(shown.Card(small).GetVisualDescendants().OfType<Control>().All(control => control.Name != "FoldInputsToggle"), "A card with few inputs has no button.");
        shown.Press(node, "FoldInputsToggle");
        Require(node.AreInputsFolded && Rows(node) is [var only] && only == "+" + all, "Without a use all inputs fold away: " + string.Join(" ", Rows(node)));
        var folded = shown.Card(node).Bounds.Height;
        Require(folded < height - 24 * (all - 2), $"The card becomes shorter: {height} to {folded}.");
        if (pictures is not null) shown.Save(pictures, "folded");

        shown.Press(node, "FoldInputsToggle");
        Require(Rows(node).Length == all, "The button shows all inputs again.");
        shown.Press(node, "FoldInputsToggle");
        Require(Rows(node).Length == 1, "A new fold leaves out what is not in use.");
        var wired = node.VisibleInputPorts.Last(item => graph.CanConnectNodes(number, node, out _, item.Id)).Id;
        Require(graph.TryConnectNodes(number, node, out var error, wired), "The wire: " + error);
        shown.Pump();
        Require(Rows(node).SequenceEqual([wired, "+" + (all - 1)]) && shown.Pin(node, wired) is { } pin &&
            pin.TranslatePoint(new Rect(pin.Bounds.Size).Center, shown.Card(node)) == node.InputAnchor(wired), "A wired input stays in sight: " + string.Join(" ", Rows(node)));
        if (pictures is not null) shown.Save(pictures, "folded-wired");
        Require(graph.History.Undo() && graph.GetNode(node.Id).AreInputsFolded, "Undo of the wire leaves the card folded.");
        shown.Pump();
        shown.Press(graph.GetNode(node.Id), "FoldedInputs");
        Require(!graph.GetNode(node.Id).AreInputsFolded && Rows(graph.GetNode(node.Id)).Length == all, "The line with the number shows all inputs.");
        Require(graph.History.Undo() && graph.GetNode(node.Id).AreInputsFolded, "Folding is a step of the history.");
    }

    /// <summary>What has a value of its own stays, also in the kinds of nodes that take no other parameters than their own.</summary>
    private static void OwnValues()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = graph.CreateNode(new("LoopClock"), 80, 80);
        var all = Rows(node).Length;
        node.FoldInputs(true);
        Require(Rows(node) is [var only] && only == "+" + all, "Without a use all inputs fold away: " + string.Join(" ", Rows(node)));
        graph.SetParameter(node, "length", JsonSerializer.SerializeToElement(3.5));
        Require(Rows(node).SequenceEqual(["length", "+" + (all - 1)]), "A changed value stays in sight: " + string.Join(" ", Rows(node)));
        graph.SetParameter(node, "length", node.Definition.Parameters.First(parameter => parameter.Id == "length").DefaultValue);
        Require(Rows(node).Length == 2, "A value that comes back to its default keeps its field until the next fold.");
        node.FoldInputs(false);
        node.FoldInputs(true);
        Require(Rows(node).Length == 1, "A new fold leaves it out.");
    }

    /// <summary>Every kind of node takes what the editor keeps for its card.</summary>
    private static void EveryKind()
    {
        var (folded, graph) = (0, new GraphWorkspaceViewModel(new UndoRedoManager()));
        foreach (var definition in GraphNodeDefinition.All.Where(item => item.InputPorts is { Count: >= 4 } && graph.CanCreateNode(item.Kind, out _)))
        {
            GraphNodeViewModel node;
            try { node = graph.CreateNode(definition.Kind); }
            catch (ArgumentException) { continue; } // not in the library of this project
            node.FoldInputs(true);
            Require(graph.GetNode(node.Id).AreInputsFolded, definition.Kind.Value + " does not fold.");
            graph.SetNodeLocked(graph.GetNode(node.Id), true);
            Require(graph.GetNode(node.Id).IsLocked, definition.Kind.Value + " cannot be locked.");
            folded++;
        }
        Console.WriteLine($"  {folded} kinds of nodes with four or more inputs fold");
        Require(folded > 20, "Too few kinds were tried.");
    }

    private static void DrawnWire(string? pictures)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var number = graph.CreateNode(GraphNodeKind.Float, 80, 80);
        var node = Many(graph, 460, 80);
        node.FoldInputs(true);
        var all = node.VisibleInputPorts.Count;
        using var shown = new Shown(graph, 1000, 1000);
        var wanted = node.VisibleInputPorts.Last(item => graph.CanConnectNodes(number, node, out _, item.Id)).Id;
        Require(shown.Pin(node, wanted) is null, "The input is folded away.");
        var output = shown.Card(number).GetVisualDescendants().OfType<Control>().First(control => control.Tag is GraphOutputPortDefinition or "OutputPort");
        var start = output.TranslatePoint(new Rect(output.Bounds.Size).Center, shown.Window)!.Value;
        var pointer = new Pointer(519, PointerType.Mouse, true);
        output.RaiseEvent(new PointerPressedEventArgs(output, pointer, shown.Window, start, 0, new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
        Require(Rows(node).Length == all && shown.Pin(node, wanted) is not null, "While a wire is drawn all inputs are there.");
        var pin = shown.Pin(node, wanted)!;
        var end = pin.TranslatePoint(new Rect(pin.Bounds.Size).Center, shown.Window)!.Value + new Vector(-6, 0);
        output.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, output, pointer, shown.Window, end, 1, new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.Other), KeyModifiers.None));
        Dispatcher.UIThread.RunJobs();
        output.RaiseEvent(new PointerReleasedEventArgs(output, pointer, shown.Window, end, 2, new(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, MouseButton.Left));
        shown.Pump();
        Require(graph.Connections.SingleOrDefault()?.TargetPortId == wanted, "The wire ends at the folded input.");
        Require(Rows(graph.GetNode(node.Id)).SequenceEqual([wanted, "+" + (all - 1)]), "After that only it is in sight: " + string.Join(" ", Rows(graph.GetNode(node.Id))));
        graph.BeginConnection(graph.GetNode(number.Id));
        Require(Rows(graph.GetNode(node.Id)).Length == all, "A wire that began with a click offers them too.");
        if (pictures is not null)
        {
            graph.PreviewConnection(new Point(400, 420));
            shown.Save(pictures, "wire-drawn");
        }
        graph.CancelConnection();
        Require(Rows(graph.GetNode(node.Id)).Length == 2, "Without the wire they fold again.");
    }

    /// <summary>The name over a group of inputs goes to the first of them that is in sight.</summary>
    private static void Groups()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var number = graph.CreateNode(GraphNodeKind.Float);
        var node = Many(graph, 80, 80, "Rate", "Noise: Strength", "Noise: Speed", "Noise: Size", "Color: Red", "Color: Green");
        node.FoldInputs(true);
        foreach (var name in new[] { "Noise: Speed", "Color: Green" })
        {
            node = graph.GetNode(node.Id);
            Require(graph.TryConnectNodes(graph.GetNode(number.Id), node, out var error, node.InputPorts.Single(port => port.Name == name).Id), "The wire: " + error);
        }
        var rows = graph.GetNode(node.Id).CardInputs;
        Require(rows is [GraphInputPortItem { GroupHeader: "Noise", Label: "Speed" }, GraphInputPortItem { GroupHeader: "Color", Label: "Green" }, GraphFoldedInputs { Count: 4 }],
            "Each input in sight has the name of its group: " + string.Join(" | ", rows));
    }

    private static void SavedAndOpened()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = Many(graph, 80, 80);
        node.FoldInputs(true);
        using var stream = new MemoryStream();
        GodotPackagePreviewTests.RunWithDispatcher(new ProjectFileService().SaveAsync(stream, graph));
        stream.Position = 0;
        var opened = new GraphWorkspaceViewModel(new UndoRedoManager());
        opened.InitializeFromSnapshot(Task.Run(() => ProjectDocumentReader.LoadAsync(stream)).GetAwaiter().GetResult().Graph);
        opened.EnterLayer(GraphLayer.Effect);
        Require(opened.GetNode(node.Id).AreInputsFolded && Rows(opened.GetNode(node.Id)).SequenceEqual(Rows(node)), "The card is folded again when the project is opened.");
    }

    /// <summary>Folding every card of a sample does not change one byte of its package.</summary>
    private static void SamePackages()
    {
        var cards = 0;
        var files = Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj").Order(StringComparer.Ordinal).ToArray();
        foreach (var file in files.Where((_, index) => index % 6 == 0))
        {
            using var stream = File.OpenRead(file);
            var plain = Task.Run(() => ProjectDocumentReader.LoadAsync(stream)).GetAwaiter().GetResult().Graph;
            Require(Bytes(plain).AsSpan().SequenceEqual(Bytes(Fold(plain))), Path.GetFileName(file) + ": folding changes the package.");
        }
        Console.WriteLine($"  {cards} folded cards in {files.Where((_, index) => index % 6 == 0).Count()} samples");
        Require(cards > 100, "Too few cards were folded.");

        GraphSnapshot Fold(GraphSnapshot level) => level with
        {
            Nodes = [.. level.Nodes.Select(node =>
            {
                cards++;
                return node with
                {
                    Parameters = [.. node.Parameters ?? [], new(GraphNodeViewModel.InputsFoldedId, "bool", JsonSerializer.SerializeToElement(true))],
                    ChildGraph = node.ChildGraph is { } child ? Fold(child) : null
                };
            })]
        };
        static byte[] Bytes(GraphSnapshot graph) => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
    }

    private sealed class Shown : IDisposable
    {
        public readonly Window Window;
        private readonly GraphEditorView _view;

        public Shown(GraphWorkspaceViewModel graph, int width, int height)
        {
            _view = new GraphEditorView { DataContext = graph };
            Window = new Window { Width = width, Height = height, Content = _view };
            Window.Show();
            Pump();
        }

        public void Pump()
        {
            for (var pass = 0; pass < 3; pass++)
            {
                Dispatcher.UIThread.RunJobs();
                Window.UpdateLayout();
            }
        }

        public GraphNodeView Card(GraphNodeViewModel node) => _view.GetVisualDescendants().OfType<GraphNodeView>().Single(card => card.DataContext is GraphNodeViewModel shown && shown.Id == node.Id);
        public Button? Pin(GraphNodeViewModel node, string id) => Card(node).GetVisualDescendants().OfType<Button>()
            .SingleOrDefault(button => button.IsEffectivelyVisible && button.Tag is GraphInputPortDefinition port && port.Id == id);

        public void Press(GraphNodeViewModel node, string name)
        {
            var button = Card(node).GetVisualDescendants().OfType<Button>().Single(control => control.Name == name && control.IsEffectivelyVisible);
            button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Pump();
        }

        public void Save(string folder, string name)
        {
            Directory.CreateDirectory(folder);
            var text = LocalizationService.Shared;
            var themes = new ThemeSettingsService();
            var (language, nodes, theme) = (text.SelectedLanguage, text.SelectedNodeLanguage, themes.Current);
            try
            {
                foreach (var (scheme, look) in new[] { (ThemeSettingsService.Moonstone, "moonstone"), (ThemeSettingsService.SmokyQuartz, "smokyquartz") })
                    foreach (var id in new[] { "en", "ja" })
                    {
                        themes.Apply(theme with { ColorScheme = scheme });
                        text.SelectedLanguage = text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == id);
                        Pump();
                        using var bitmap = new Avalonia.Media.Imaging.RenderTargetBitmap(new PixelSize((int)Window.Width, (int)Window.Height));
                        bitmap.Render(Window);
                        bitmap.Save(Path.Combine(folder, $"{name}-{look}-{id}.png"), Avalonia.Media.Imaging.PngBitmapEncoderOptions.Default);
                    }
            }
            finally
            {
                themes.Apply(theme);
                (text.SelectedLanguage, text.SelectedNodeLanguage) = (language, nodes);
                Pump();
            }
        }

        public void Dispose() => Window.Close();
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
