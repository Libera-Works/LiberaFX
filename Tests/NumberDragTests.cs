using System.Globalization;
using System.Text.Json;
using System.Text.RegularExpressions;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Data;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Graph;
using Pointer = Avalonia.Input.Pointer;

namespace LiberaFx.Tests;

// #436: dragging left or right on a number box changes the value.
internal static class NumberDragTests
{
    // All of them at the end: one broken rule of the drag often shows in several places.
    private static readonly List<string> Failures = [];

    private static void Require(bool condition, string message)
    {
        if (!condition) Failures.Add(message);
    }

    private static void Equal(string? actual, string expected, string message) => Require(actual == expected, $"{message} Expected {expected}, got {actual ?? "nothing"}.");

    public static void Run()
    {
        Steps();
        var culture = CultureInfo.CurrentCulture;
        try
        {
            CultureInfo.CurrentCulture = CultureInfo.InvariantCulture;
            Boxes();
            NumberBoxes();
            Parameters();
            Cards();
            Tails();
            Points();
            CultureInfo.CurrentCulture = CultureInfo.GetCultureInfo("de-DE");
            Comma();
        }
        finally { CultureInfo.CurrentCulture = culture; }
        Preview();
        EveryBox();
        if (Failures.Count > 0) throw new InvalidOperationException("Number drag:\n" + string.Join('\n', Failures));
        Console.WriteLine("Number drag tests passed.");
    }

    private static void Steps()
    {
        void Step(decimal value, bool whole, decimal expected, double given = 0, decimal minimum = decimal.MinValue, decimal maximum = decimal.MaxValue)
        {
            var step = NumberDrag.StepFor(value, whole, given, minimum, maximum);
            Require(step == expected, $"the step of {value} is {step}, not {expected}.");
        }
        Step(.02m, false, .0002m);
        Step(2000, false, 20);
        Step(-2000, false, 20);
        Step(1, false, .01m);
        Step(7, false, .05m);
        Step(0, false, .01m);
        Step(0, false, .005m, minimum: 0, maximum: 1);
        Step(2000, true, 20);
        Step(8, true, .1m);
        Step(0, true, .1m);
        Step(5, false, .25m, given: .25);
        Step(4, true, .035m, given: 1, minimum: 1, maximum: 8);
    }

    private sealed class Mouse(Window window)
    {
        private readonly Pointer _pointer = new(436, PointerType.Mouse, true);
        private Interactive? _source;
        private Point _at;
        private ulong _time;

        public void Press(Control control)
        {
            window.UpdateLayout();
            _at = control.TranslatePoint(new Point(Math.Min(12, control.Bounds.Width / 2), control.Bounds.Height / 2), window)!.Value;
            _source = control is TextBox ? control.GetVisualDescendants().OfType<Avalonia.Controls.Presenters.TextPresenter>().Single() : control;
            _source.RaiseEvent(new PointerPressedEventArgs(_source, _pointer, window, _at, _time++,
                new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
        }

        public void Move(double by, KeyModifiers keys = KeyModifiers.None)
        {
            _at += new Vector(by, 0);
            var target = _pointer.Captured as Interactive ?? _source!;
            target.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, target, _pointer, window, _at, _time++,
                new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.Other), keys));
        }

        public void Release()
        {
            var target = _pointer.Captured as Interactive ?? _source!;
            target.RaiseEvent(new PointerReleasedEventArgs(target, _pointer, window, _at, _time++,
                new(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, MouseButton.Left));
            _pointer.Capture(null);
            Dispatcher.UIThread.RunJobs();
        }

        // The first pixels only tell a drag from a click.
        public void Drag(Control control, double by, KeyModifiers keys = KeyModifiers.None)
        {
            Press(control);
            Move(Math.Sign(by) * NumberDrag.Threshold, keys);
            Move(by, keys);
            Release();
        }
    }

    private static void With(Control content, Action<Window, Mouse> act)
    {
        var window = new Window { Content = content, Width = 700, Height = 500, ShowActivated = false };
        try
        {
            window.Show();
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
            act(window, new Mouse(window));
        }
        finally { window.Close(); }
    }

    private static void Boxes()
    {
        var sets = new List<string?>();
        var box = NumberDrag.Enable(new TextBox { Text = "1", Width = 100 }, minimum: 0, maximum: 2);
        box.LostFocus += (_, _) => sets.Add(box.Text);
        var other = new TextBox { Width = 100 };
        var whole = NumberDrag.Enable(new TextBox { Text = "8", Width = 100 }, whole: true, 1, 256);
        var words = NumberDrag.Enable(new TextBox { Text = "Auto", Width = 100 });
        var fixedBox = NumberDrag.Enable(new TextBox { Text = "5", Width = 100, IsReadOnly = true });
        var off = NumberDrag.Enable(new TextBox { Text = "5", Width = 100, IsEnabled = false });
        With(new StackPanel { Children = { box, other, whole, words, fixedBox, off } }, (window, mouse) =>
        {
            mouse.Drag(box, 20);
            Equal(box.Text, "1.2", "20 pixels to the right are 20 steps.");
            Require(sets.SequenceEqual(["1.2"]), "a drag sets the value once.");
            Require(!box.IsKeyboardFocusWithin, "a drag does not start an edit.");
            mouse.Drag(box, -20);
            Equal(box.Text, "1.0", "The way back, with the point that the box has.");
            mouse.Drag(box, 5, KeyModifiers.Shift);
            Equal(box.Text, "1.5", "Shift is 10 times as fast.");
            mouse.Drag(box, -5, KeyModifiers.Control);
            Equal(box.Text, "1.495", "Ctrl is a tenth.");
            sets.Clear();
            mouse.Press(box);
            mouse.Move(3);
            mouse.Move(500);
            Equal(box.Text, "2.0", "The maximum holds.");
            mouse.Move(-1);
            Require(box.Text != "2", "from the limit the way back starts at once.");
            Require(NumberDrag.IsDragging(box) && sets.Count == 0, "nothing is set before the end.");
            window.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = Key.Escape });
            Equal(box.Text, "1.495", "Esc gives the old value back.");
            mouse.Move(50);
            mouse.Release();
            Equal(box.Text, "1.495", "After Esc the drag is over.");
            Require(sets.Count == 0, "Esc sets nothing.");

            mouse.Press(box);
            mouse.Move(1);
            mouse.Release();
            Require(box.IsKeyboardFocusWithin && sets.Count == 0 && box.Text == "1.495", "a press without a move edits the text.");
            mouse.Press(box);
            mouse.Move(40);
            mouse.Release();
            Require(box.Text == "1.495" && box.IsKeyboardFocusWithin, "a box with the keyboard selects text.");

            other.Focus();
            sets.Clear();
            mouse.Drag(whole, 25);
            Require(int.TryParse(whole.Text, out var number) && number is 10 or 11, $"a small whole number changes slowly and stays whole: {whole.Text}.");
            mouse.Drag(whole, -500);
            Equal(whole.Text, "1", "The minimum of a whole number.");
            foreach (var (still, text) in new[] { (words, "Auto"), (fixedBox, "5") })
            {
                mouse.Drag(still, 30);
                Equal(still.Text, text, "A text or a read-only value does not react.");
            }
            window.UpdateLayout();
            off.RaiseEvent(new PointerPressedEventArgs(off, new Pointer(437, PointerType.Mouse, true), window, default, 0,
                new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
            Require(!NumberDrag.IsDragging(off) && off.Text == "5", "a disabled box does not react.");
        });
    }

    private static void Comma()
    {
        var box = new TextBox { Text = "1,5", Width = 100 };
        NumberDrag.SetKind(box, NumberKind.Real);
        var point = NumberDrag.Enable(new TextBox { Text = "1.5", Width = 100 });
        With(new StackPanel { Children = { box, point } }, (_, mouse) =>
        {
            mouse.Drag(box, 10);
            mouse.Drag(point, 10);
            Equal(box.Text, "1,6", "A box in the language of the system.");
            Equal(point.Text, "1.6", "A box with a point in every language.");
        });
    }

    private static void NumberBoxes()
    {
        var box = new NumericUpDown { Minimum = 0, Maximum = 1000, Increment = 1, FormatString = "0", Value = 200, Width = 160 };
        var changes = new List<decimal?>();
        NumberDrag.OnChanged(box, () => changes.Add(box.Value));
        With(new StackPanel { Children = { box } }, (window, mouse) =>
        {
            Require(NumberDrag.GetKind(box) != NumberKind.None, "every NumericUpDown can be dragged.");
            var text = box.GetVisualDescendants().OfType<TextBox>().Single();
            mouse.Drag(text, 10);
            Require(box.Value == 220 && changes.SequenceEqual([220m]), $"one change at the end of a drag: {box.Value}, {changes.Count}.");
            mouse.Press(text);
            mouse.Move(3);
            mouse.Move(30);
            window.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = Key.Escape });
            mouse.Release();
            Require(box.Value == 220 && changes.Count == 1, "Esc on a NumericUpDown.");
            var button = box.GetVisualDescendants().OfType<Button>().First(item => item.IsEffectivelyVisible);
            mouse.Press(button);
            mouse.Release();
            Require(!NumberDrag.IsDragging(box), "its buttons stay buttons.");
        });
    }

    private static (GraphWorkspaceViewModel Graph, GraphNodeViewModel Node, NodeParameterDefinition Parameter) Card(string type)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = graph.CreateNode(type == "float" ? GraphNodeKind.Float : GraphNodeKind.AddVector3, 60, 60);
        graph.SelectNode(node);
        return (graph, node, node.Definition.Parameters.First(item => item.Type == type));
    }

    private static void Parameters()
    {
        var (graph, node, parameter) = Card("float");
        graph.SetParameter(node, parameter.Id, JsonSerializer.SerializeToElement(2.0));
        var lives = new List<LiveParameter?>();
        graph.PreviewLiveParameter += lives.Add;
        var editor = new NodeParameterEditorViewModel(graph, node, parameter);
        double Value() => node.GetParameterValue(parameter).GetDouble();
        foreach (var compact in new[] { false, true })
        {
            graph.SetParameter(node, parameter.Id, JsonSerializer.SerializeToElement(2.0));
            editor.Refresh();
            var host = new ParameterEditorHost { DataContext = editor, Compact = compact, Width = 500 };
            With(new StackPanel { Children = { host } }, (window, mouse) =>
            {
                var box = host.GetVisualDescendants().OfType<TextBox>().Single();
                var revision = graph.History.CurrentNodeId;
                lives.Clear();
                mouse.Press(box);
                mouse.Move(3);
                mouse.Move(10);
                Require(Value() == 2 && graph.History.CurrentNodeId == revision, "a drag is no edit before it ends.");
                Require(lives is [{ } live] && live.NodeId == node.Id && live.Value.Value.GetDouble() == 2.2, "the preview is told the value.");
                if (compact) Require(host.GetVisualDescendants().OfType<TextBlock>().Any(text => text.Text == "2.2"), "the card shows the value while it is dragged.");
                mouse.Release();
                Require(Value() == 2.2 && lives[^1] is null, $"the drag sets the value: {Value()}.");
                Require(graph.History.Undo() && graph.History.CurrentNodeId == revision, "one drag is one undo.");
                node = graph.GetNode(node.Id);
                Require(Value() == 2, "undo gives the value from before the drag.");
            });
            graph.SelectNode(node);
            editor = new NodeParameterEditorViewModel(graph, node, parameter);
        }
        var labelled = new ParameterEditorHost { DataContext = editor, Width = 500 };
        With(new StackPanel { Children = { labelled } }, (_, mouse) =>
        {
            var label = labelled.GetVisualDescendants().OfType<TextBlock>().First(text => text.Text == editor.Name);
            mouse.Drag(label, 10);
            Require(Value() == 2.2, "the name drags the value too.");
            graph.SetParameterLocked(node, parameter.Id, true);
            editor.Refresh();
            Dispatcher.UIThread.RunJobs();
            mouse.Drag(label, 10);
            Require(Value() == 2.2, "a locked value does not react.");
        });

        var (vectorGraph, vectorNode, vector) = Card("vector3");
        vectorGraph.SetParameter(vectorNode, vector.Id, JsonSerializer.SerializeToElement(new[] { 1.0, 2.0, 3.0 }));
        var vectorHost = new ParameterEditorHost { DataContext = new NodeParameterEditorViewModel(vectorGraph, vectorNode, vector), Width = 500 };
        With(new StackPanel { Children = { vectorHost } }, (_, mouse) =>
        {
            mouse.Drag(vectorHost.GetVisualDescendants().OfType<TextBox>().ElementAt(1), 10);
            Require(vectorNode.GetParameterValue(vector).EnumerateArray().Select(item => item.GetDouble()).SequenceEqual([1, 2.2, 3]), "one part of a vector.");
        });
    }

    // #457: a box shows what a 32-bit float can carry, and reading it back does not change what is stored.
    private static void Tails()
    {
        foreach (var (stored, shown) in new[] { (0.45 - 0.78, "-0.33"), (0.4499999999999996, "0.45"), (0.1, "0.1"), ((double)0.1f, "0.1"), (0, "0.0"),
            (1.0 / 3, "0.33333334"), (100000000, "100000000.0"), (-3, "-3.0"), (1e-7, "1E-07"), (1e300, "1E+300"), (1e-300, "1E-300"), (2, "2.0") })
        {
            var text = NumberText.Show(stored, CultureInfo.InvariantCulture);
            Equal(text, shown, $"the text of {stored:R}.");
            Require(NumberText.Read(text, stored, CultureInfo.InvariantCulture, out var back) && back.Equals(stored), $"{stored:R} is unchanged when it is read back.");
        }
        Require(NumberText.Read("0.3", 0.45 - 0.78, CultureInfo.InvariantCulture, out var typed) && typed == 0.3, "a typed number is taken as it is.");
        Require(!NumberText.Read("x", 1, CultureInfo.InvariantCulture, out _), "a text that is no number.");
        Require(!NumberText.Read("NaN", double.NaN, CultureInfo.InvariantCulture, out _), "NaN is no number, also in a box without a value.");

        const double tail = 0.45 - 0.78;
        var (graph, node, parameter) = Card("float");
        graph.SetParameter(node, parameter.Id, JsonSerializer.SerializeToElement(tail));
        double Value() => node.GetParameterValue(parameter).GetDouble();
        foreach (var compact in new[] { false, true })
        {
            var editor = new NodeParameterEditorViewModel(graph, node, parameter);
            var host = new ParameterEditorHost { DataContext = editor, Compact = compact, Width = 500 };
            With(new StackPanel { Children = { host } }, (_, mouse) =>
            {
                var box = host.GetVisualDescendants().OfType<TextBox>().Single();
                Equal(box.Text, "-0.33", "the box shows no tail.");
                Equal(editor.DisplayValue, "-0.33", "nor does the card.");
                mouse.Drag(box, 10);
                Equal(Value().ToString("R", CultureInfo.InvariantCulture), "-0.31", "a drag writes a value without a tail.");
                graph.SetParameter(node, parameter.Id, JsonSerializer.SerializeToElement(tail));
                box.Focus();
                Dispatcher.UIThread.RunJobs();
                box.RaiseEvent(new FocusChangedEventArgs(InputElement.LostFocusEvent));
                Dispatcher.UIThread.RunJobs();
                editor.ValueText = editor.ValueText;
                Require(Value().Equals(tail), $"leaving the box keeps the stored value: {Value():R}.");
            });
        }
        var (vectorGraph, vectorNode, vector) = Card("vector3");
        vectorGraph.SetParameter(vectorNode, vector.Id, JsonSerializer.SerializeToElement(new[] { tail, 2.0, 3.0 }));
        var vectorEditor = new NodeParameterEditorViewModel(vectorGraph, vectorNode, vector) { Y = "5" };
        Equal(vectorEditor.X, "-0.33", "a part of a vector.");
        Require(vectorNode.GetParameterValue(vector).EnumerateArray().Select(item => item.GetDouble()).SequenceEqual([tail, 5, 3]), "the other parts keep all digits.");
    }

    // #598: a number with a fraction shows its point, a whole number does not. Only the text: the value and the undo steps stay.
    private static void Points()
    {
        Equal(NumberText.Show(-0.0, CultureInfo.InvariantCulture), "0.0", "a zero has no sign.");
        Equal(NumberText.Show(3, CultureInfo.InvariantCulture, whole: true), "3", "a float that means a whole number.");
        Equal(NumberText.Show(2, CultureInfo.GetCultureInfo("de-DE")), "2,0", "the point of the language.");
        Equal(NumberText.Show(12.34567, 3, CultureInfo.InvariantCulture), "12.346", "three digits behind the point.");
        Equal(NumberText.Show(12, 3, CultureInfo.InvariantCulture), "12.0", "and at least one.");
        Require(NumberText.Read("12.346", 12.34567, 3, CultureInfo.InvariantCulture, out var kept) && kept == 12.34567, "digits that are not shown are kept.");

        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        GraphNodeViewModel Add(string kind) => graph.CreateNode(GraphNodeDefinition.All.Single(item => item.TypeName == kind).Kind, 60, 60);
        NodeParameterEditorViewModel Editor(GraphNodeViewModel node, string id) => new(graph, node, node.Definition.Parameters.Single(item => item.Id == id));
        var fbm = Add("Fbm");
        Equal(Editor(fbm, "seed").ValueText, "0", "a seed is whole, though its pin is a Float.");
        Equal(Editor(fbm, "octaves").ValueText, "3", "octaves are whole.");
        Equal(Editor(fbm, "position").DisplayValue, "(0.0, 0.0, 0.0)", "every part of a vector.");
        var whole = GraphNodeDefinition.All.First(item => item.Parameters.Any(parameter => parameter is { Type: "int", Hidden: false }) && Try(item.Kind) is not null);
        var count = whole.Parameters.First(parameter => parameter is { Type: "int", Hidden: false });
        Require(!Editor(Try(whole.Kind)!, count.Id).ValueText.Contains('.'), $"{whole.TypeName}.{count.Id} is an int and has no point.");
        GraphNodeViewModel? Try(GraphNodeKind kind)
        {
            try { return graph.CreateNode(kind, 60, 60); }
            catch (InvalidOperationException) { return null; } // not in this graph
        }

        var node = graph.CreateNode(GraphNodeKind.Float, 60, 60);
        var number = node.Definition.Parameters.First(item => item.Type == "float");
        foreach (var compact in new[] { false, true })
        {
            graph.SetParameter(node, number.Id, JsonSerializer.SerializeToElement(1));
            var stored = node.GetParameterValue(number).GetRawText();
            var before = graph.CreateSnapshot();
            var changes = 0;
            void Count(object? sender, EventArgs e) => changes++;
            var host = new ParameterEditorHost { DataContext = Editor(node, number.Id), Compact = compact, Width = 500 };
            var other = new TextBox();
            With(new StackPanel { Children = { host, other } }, (_, _) =>
            {
                var box = host.GetVisualDescendants().OfType<TextBox>().Single();
                history.StateChanged += Count;
                void Leave(string? typed = null)
                {
                    box.Focus();
                    Dispatcher.UIThread.RunJobs();
                    Require(box.IsKeyboardFocusWithin, "the box has the keyboard.");
                    if (typed is not null) box.Text = typed;
                    other.Focus();
                    Dispatcher.UIThread.RunJobs();
                }
                Equal(box.Text, "1.0", "a stored 1 has its point.");
                Leave();
                Require(changes == 0 && node.GetParameterValue(number).GetRawText() == stored, $"leaving the box is no edit: {changes} steps, {node.GetParameterValue(number).GetRawText()}.");
                Leave("1");
                Require(changes == 0, "typing the same number without its point is no edit.");
                Equal(box.Text, "1.0", "and the point is back.");
                Leave("4");
                Require(node.GetParameterValue(number).GetDouble() == 4 && changes > 0, "a number typed without a point is taken.");
                Equal(box.Text, "4.0", "and shows its point.");
                history.StateChanged -= Count;
            });
        }
    }

    private static void Cards()
    {
        var (graph, node, parameter) = Card("float");
        graph.SetParameter(node, parameter.Id, JsonSerializer.SerializeToElement(2.0));
        var view = new GraphEditorView { DataContext = graph };
        With(view, (window, mouse) =>
        {
            for (var i = 0; i < 5; i++) { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); }
            var card = view.GetVisualDescendants().OfType<GraphNodeView>().First(item => ReferenceEquals(item.DataContext, node));
            var box = card.GetVisualDescendants().OfType<ParameterEditorHost>()
                .First(host => host.DataContext is NodeParameterEditorViewModel editor && editor.Id == parameter.Id)
                .GetVisualDescendants().OfType<TextBox>().First();
            var (x, y) = (node.X, node.Y);
            mouse.Drag(box, 10);
            Require(node.GetParameterValue(parameter).GetDouble() == 2.2, "a number on a card can be dragged.");
            Require(node.X == x && node.Y == y, "the card stays in its place.");
        });
    }

    private static void Preview()
    {
        var (graph, card, number) = Card("float");
        graph.SetParameter(card, number.Id, JsonSerializer.SerializeToElement(1.0));
        var before = graph.CreateSnapshot();
        var node = before.Nodes.Single();
        var put = new LiveParameter([], node.Id, node.Parameters![0] with { Value = JsonSerializer.SerializeToElement(3.0) }).PutInto(before);
        Require(before.Nodes[0].Parameters![0].Value.GetDouble() == 1 && put.Nodes[0].Parameters![0].Value.GetDouble() == 3, "the live value is in a copy of the graph.");
        Require(ReferenceEquals(new LiveParameter([], Guid.NewGuid(), node.Parameters[0]).PutInto(before), before), "a node that is gone changes nothing.");
        var inner = before with { Nodes = [node with { Id = Guid.NewGuid(), ChildGraph = before }] };
        var deep = new LiveParameter([inner.Nodes[0].Id], node.Id, put.Nodes[0].Parameters![0]).PutInto(inner);
        Require(deep.Nodes[0].ChildGraph!.Nodes[0].Parameters![0].Value.GetDouble() == 3, "a node inside a group.");

        var sender = new PackagePreviewSender();
        PreviewPublication Shown(long sequence, GraphSnapshot graph, bool live) => new(sequence, "doc", graph, GraphNodeDefinition.All) { ParametersOnly = live };
        var program = sender.Prepare(Shown(1, before, false), force: false);
        Require(program is { Kind: CompiledPreviewKind.Program }, "the effect starts as a program.");
        sender.Sent(program!);
        var other = before with { Nodes = [.. before.Nodes, node with { Id = Guid.NewGuid() }] };
        Require(sender.Prepare(Shown(2, other, true), force: false) is null, "a value on show never compiles.");
        var sent = sender.Prepare(Shown(3, put, true), force: false);
        Require(sent is null or { Kind: CompiledPreviewKind.Scene }, "a value on show goes over as a parameter.");
        Require(sender.Prepare(Shown(4, other, false), force: false) is { Kind: CompiledPreviewKind.Program }, "an edit still compiles.");
    }

    // Boxes that hold a text. A number box that is missing here has no drag: give it NumberDrag.Kind.
    private static readonly string[] Texts =
    [
        "EffectComment", "Query", "Folder", "Details", "SearchHint", "EngineFolder", "Description", "SemanticUsage", "Tags", "PhysicalFolderName", "ResourceName", "Binding", "Legacy",
        "Parameter", "HexBox", "KernelText", "Search", "CommentSource", "NewTag", "RootGameTags", "RenderView", "InspectorNodeName", "PointSetLibraryName", "Attribute",
        "Invitation", "StatisticsBudgetProfile", "PreviewEndpoint", "PreviewAccessToken", "PreviewFingerprint", "SelectedPart.Name", "CellName", "LibraryName", "PathPoints",
        "ScatterSizeText", "NameField", "DescriptionField", "CategoryField", "NoticesText", "FilterText", "LogText", "McpEndpoint", "TokenBox", "OperatorSkill", "WatchInput",
        "ValuesText", "Gesture", "ProjectNameBox", "DirectoryBox", "ProjectSettingsFileBox", "MaterialParameter", "GlobalGameIo", "SharedName", "NodePacks", "BudgetGroupsBox",
        "InstallDirectory", "PresetName"
    ];

    private static void EveryBox()
    {
        var folder = new[] { Environment.CurrentDirectory, AppContext.BaseDirectory }.SelectMany(Parents)
            .FirstOrDefault(item => File.Exists(Path.Combine(item, "LiberaFx.slnx"))) ??
            throw new DirectoryNotFoundException("Run the suite from inside the repository.");
        var views = Path.Combine(folder, "Editor", "Views");
        static IEnumerable<string> Parents(string start)
        {
            for (var item = new DirectoryInfo(start); item is not null; item = item.Parent) yield return item.FullName;
        }
        var missing = new List<string>();
        foreach (var file in Directory.EnumerateFiles(views, "*.axaml", SearchOption.AllDirectories))
            foreach (Match box in Regex.Matches(File.ReadAllText(file), @"<TextBox\b[^>]*>"))
                if (!box.Value.Contains("NumberDrag.Kind", StringComparison.Ordinal) && !Texts.Any(text => box.Value.Contains(text, StringComparison.Ordinal)))
                    missing.Add(Path.GetFileName(file) + ": " + Regex.Replace(box.Value, @"\s+", " "));
        Require(missing.Count == 0, "a box that is neither a known text nor a number to drag:\n" + string.Join('\n', missing));
    }
}
