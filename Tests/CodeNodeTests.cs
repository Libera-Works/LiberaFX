using System.Diagnostics;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Language;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using static LiberaFx.Tests.FormulaFieldTests;

namespace LiberaFx.Tests;

/// <summary>#612: a Code node on the way that somebody goes: make it, see its pins in the Inspector, open it, type, make a mistake, undo, save and open, export. And how it looks.</summary>
internal static partial class CodeNodeTests
{
    private const string Ember = "// How bright one ember is\nAge : input Scalar = 0.6\nLife : input Scalar = 2\n\nt = clamp(Age / max(Life, 0.001))\nflicker = 0.8 + 0.2 * sin(Age * 40)\nfade = t * 8 * (1 - t)\n\noutput Brightness = clamp(fade * flicker)\n";
    private const string EmberJa = "// 火の粉ひとつの明るさ。すぐ光って、ちらつきながら消える\n年齢 : input Scalar = 0.6\n寿命 : input Scalar = 2\n\n// 0 で生まれて、1 で消える\n進み = clamp(年齢 / max(寿命, 0.001))\nちらつき = 0.8 + 0.2 * sin(年齢 * 40)\n消えかた = 進み * 8 * (1 - 進み)\n\noutput 明るさ = clamp(消えかた * ちらつき)\n";

    public static void Run()
    {
        _ = new ThemeSettingsService();
        var language = LocalizationService.Shared.SelectedLanguage;
        try
        {
            var failed = new List<string>();
            foreach (var part in new Action[] { Pins, Messages, MadeAndWired, InTheInspector, Typing, MistakeAndBack, SavedAndOpened, SameAsCards, NothingIsSentWithAMistake,
                         TypedTextStays, MenuOfAPin, NamesInUse, InputMethod, ManyLines, Conditions, FromTheSearch, IntoCode, IntoCodeRefused, OnlyByItsText, ByAnAssistant, FloatingInspector, SharedAsset, OnlyOnTheGpu, InPictures, WordsOfTheTurns, Turns, LineInARenderGraph })
            {
                Speak("en");
                try { part(); }
                catch (Exception error) when (error is InvalidOperationException or NullReferenceException or ArgumentException) { failed.Add($"{part.Method.Name}: {error.Message}{Environment.NewLine}{error.StackTrace}"); }
            }
            Pictures();
            WholeWindow();
            if (failed.Count > 0) throw new InvalidOperationException(string.Join(Environment.NewLine, failed));
        }
        finally { LocalizationService.Shared.SelectedLanguage = language; }
        Console.WriteLine("PASS: a Code node as a card, in the Inspector and open; typing, mistakes, undo, file and export.");
    }

    // ---- The edits of the Inspector, on the text alone

    private static void Pins()
    {
        CodePin Pin(string text, string name) => CodePins.Of(text).Single(pin => pin.Name == name);
        void Same(string found, string expected, string what) => Require(found == expected, $"{what}: '{found}', not '{expected}'.");
        const string text = "// top\nAge : input Scalar = 0.5 // in seconds\nb = Age * 2 + max(Age, b: 1)\noutput o = b // Age";
        Same(CodePins.Rename(text, Pin(text, "Age"), "Time of life")!, "// top\n`Time of life` : input Scalar = 0.5 // in seconds\nb = `Time of life` * 2 + max(`Time of life`, b: 1)\noutput o = b // Age", "Rename");
        Same(CodePins.Rename(text, Pin(text, "o"), "Glow")!, text.Replace("output o", "output Glow"), "Rename an output");
        Require(CodePins.Rename(text, Pin(text, "Age"), "b") is null && CodePins.Rename(text, Pin(text, "Age"), " ") is null && CodePins.Rename(text, Pin(text, "Age"), "a#1") is null, "A name that is taken or empty is taken.");
        const string choice = "a : input Scalar = 0\nb = max(a > 1 ? a : 2, a: a)\nc = noise(a).a + 'a'\noutput o = b";
        Same(CodePins.Rename(choice, Pin(choice, "a"), "x")!, "x : input Scalar = 0\nb = max(x > 1 ? x : 2, a: x)\nc = noise(x).a + 'a'\noutput o = b", "Rename beside pins and texts");
        const string typed = "scalar : input Scalar = 0\nb = clamp(scalar, min: scalar 2, max: scalar (-1)) + scalar -1\noutput o = b";
        Same(CodePins.Rename(typed, Pin(typed, "scalar"), "x")!, "x : input Scalar = 0\nb = clamp(x, min: scalar 2, max: scalar (-1)) + x -1\noutput o = b", "Rename beside the words of types");
        Same(CodePins.WithValue(text, Pin(text, "Age"), "3"), text.Replace("0.5", "3"), "Value");
        Same(CodePins.WithValue("a : input Bool", Pin("a : input Bool", "a"), "true"), "a : input Bool = true", "The first value");
        Same(CodePins.WithType(text, Pin(text, "Age"), "Vector3"), text.Replace("Scalar = 0.5", "Vector3 = (0.5, 0.5, 0.5)"), "Type");
        Same(CodePins.WithType("c : input Vector3 = (1, 2, 3)", Pin("c : input Vector3 = (1, 2, 3)", "c"), "Color"), "c : input Color = (1, 2, 3, 1)", "A color");
        Same(CodePins.Add(text, true), text.Replace("seconds\n", "seconds\ninput1 : input Scalar = 0\n"), "Add an input");
        Same(CodePins.Add("// only words\na = 1", true), "// only words\ninput1 : input Scalar = 0\n\na = 1", "The first input");
        Same(CodePins.Add("a = 1\n", false), "a = 1\n\n\noutput output1 = 0", "The first output");
        Same(CodePins.Add("", true), "input1 : input Scalar = 0", "Into nothing");
        const string two = "a : input Scalar = 1\n// b is more\nb : input Scalar = 2\noutput o = a";
        Same(CodePins.Move(two, Pin(two, "b"), -1), "b : input Scalar = 2\n// b is more\na : input Scalar = 1\noutput o = a", "Move");
        Same(CodePins.Move(two, Pin(two, "a"), -1), two, "Move out of the list");
        Same(CodePins.Remove(two, Pin(two, "b")), "a : input Scalar = 1\n// b is more\noutput o = a", "Remove");
        foreach (var type in CodePins.Types)
            foreach (var from in CodePins.Types)
            {
                var first = CodePins.WithType("a : input Scalar = 1\noutput o = a", Pin("a : input Scalar = 1\noutput o = a", "a"), from);
                var changed = CodePins.WithType(first, Pin(first, "a"), type);
                var read = CodeText.Read(changed, Guid.NewGuid());
                Require(!read.HasMistakes, $"{from} to {type}: {changed}: {string.Join("; ", read.Problems.Select(problem => problem.Message))}");
            }
    }

    /// <summary>Every mistake that a text can have is said in the language of the editor.</summary>
    private static void Messages()
    {
        Speak("ja");
        foreach (var text in new[]
                 {
                     "let a = 1", "on x {", "a = ", "a = (1", "a = 1 2", "a = b", "a = clmp(1)", "a = a", "a = b\nb = a", "a : input Scal = 1", "a : input Scalar = b", "a : capture Scalar", "1 = 2", "a = 1\na = 2", "a#1 = 2",
                     "a = curve()", "a = @x", "a = group()", "a = clamp(1, nothing: 2)", "t = time\na = t.nothing", "a = 'text'", "a = §", "a = `b", "output o =", "` ` = 1", "a = 1 ? 2 : 3", "a = time > 1 ? 2", "a = 1 < 2 < 3", "a = true && false", "a = true | false", "a = !true"
                 })
        {
            var read = CodeText.Read(text, Guid.NewGuid(), null, NodePlace.CpuUpdate);
            Require(read.HasMistakes, $"'{text}' has no mistake.");
            foreach (var problem in read.Problems)
            {
                var said = FormulaMessages.InCode(problem.Message);
                Require(said.Any(letter => letter > 0x3000), $"'{text}' is said in English: {said} ({problem.Message})");
            }
        }
    }

    // ---- The way of somebody

    private sealed record Shown(Window Window, GraphWorkspaceViewModel Graph, GraphEditorView Canvas, NodePropertiesView Inspector)
    {
        public CodeView Code => Canvas.GetVisualDescendants().OfType<CodeView>().Single();
        public TextBox Box => Part<TextBox>(Code, "CodeBox");
        public CodeInspectorView? Pins => Inspector.GetVisualDescendants().OfType<CodeInspectorView>().SingleOrDefault(view => view.IsEffectivelyVisible);
        public Grid[] Rows(string list) => [.. Part<Border>(Pins!, list).GetVisualDescendants().OfType<Grid>().Where(row => row.Name == "CodePinRow")];
        public string Say(string list) => string.Join(" | ", Rows(list).Select(row => string.Join(' ', row.Children.Where(part => part is not Button).Select(part => part switch { TextBox box => box.Text, ComboBox box => box.SelectedItem as string, TextBlock text => text.Text, _ => "" }))));
        public void Open(GraphNodeViewModel node)
        {
            Graph.EnterGraph(node);
            Wait(Window);
        }
    }

    private static void With(Action<Shown> look, GraphSnapshot? first = null, double width = 1180, double height = 620, GroupAssetCatalog? catalog = null)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager(), catalog);
        if (first is not null) graph.InitializeFromSnapshot(first);
        using var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
        var (canvas, inspector) = (new GraphEditorView { DataContext = graph }, new NodePropertiesView { DataContext = pane });
        var side = new Border { Child = inspector, BorderThickness = new Thickness(1, 0, 0, 0) };
        side.Bind(Border.BorderBrushProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EditorChromeDividerBrush"));
        Grid.SetColumn(side, 1);
        var window = new Window { Width = width, Height = height, Content = new Grid { ColumnDefinitions = new ColumnDefinitions("*,380"), Children = { canvas, side } } };
        window.Show();
        try { Wait(window); look(new(window, graph, canvas, inspector)); }
        finally { window.Close(); }
    }

    // The clock of the pause after the last letter needs the loop of the program itself, which RunJobs alone does not turn.
    private static void Wait(Window window)
    {
        Pump(window);
        Turn(400);
        Pump(window);
        // The values of the lines come from another thread, on a busy machine much later.
        for (var end = Stopwatch.StartNew(); CodeValues.UnderWay > 0; Pump(window))
        {
            Require(end.Elapsed.TotalSeconds < 120, "The values of a text do not come.");
            Turn(5);
        }

        static void Turn(int milliseconds)
        {
            var frame = new DispatcherFrame();
            using (new Timer(_ => Dispatcher.UIThread.Post(() => frame.Continue = false, DispatcherPriority.Background), null, milliseconds, Timeout.Infinite)) Dispatcher.UIThread.PushFrame(frame);
        }
    }

    private static GraphNodeViewModel Card(GraphWorkspaceViewModel graph) => graph.Nodes.Single(node => node.IsCode);
    private static string Code(Shown shown) => shown.Graph.CodeAt(shown.Graph.IsCodeGraph ? shown.Graph.GraphPath : [.. shown.Graph.GraphPath, Card(shown.Graph).Id])!.Code!;

    private static void Put(TextBox box, string text)
    {
        box.Focus();
        box.SelectAll();
        box.RaiseEvent(new TextInputEventArgs { RoutedEvent = InputElement.TextInputEvent, Text = text });
    }

    // A node before and one behind it, wired.
    private static GraphNodeViewModel Wired(Shown shown, string text)
    {
        var graph = shown.Graph;
        var card = graph.CreateCodeNode(text, 420, 80);
        var (from, to) = (graph.CreateNode(new("Clamp"), 40, 80), graph.CreateNode(new("Clamp"), 860, 80));
        (from.Name, to.Name) = ("before", "after");
        Require(graph.TryConnectNodes(from, card, out var problem, targetPortId: card.Definition.InputPorts![0].Id, sourcePortId: from.Definition.OutputPorts?[0].Id) &&
            graph.TryConnectNodes(card, to, out problem, targetPortId: "a", sourcePortId: card.Definition.OutputPorts![0].Id), "The pins of a Code node cannot be wired: " + problem);
        return card;
    }

    private static int Wires(GraphWorkspaceViewModel graph) => graph.Connections.Count(wire => wire.Source.IsCode || wire.Target.IsCode);

    private static void MadeAndWired() => With(shown =>
    {
        var graph = shown.Graph;
        var entry = NodeCatalogViewModel.BuildEntries(graph, null, null).Single(item => item.Preset?.Kind == NamedNodePreset.Code);
        Require(NamedNodePreset.Parse(entry.DragIdentifier[NodeCatalogEntryViewModel.PresetPrefix.Length..]) == entry.Preset, "The entry cannot be dragged.");
        var card = graph.CreatePresetNode(entry.Preset!, 100, 80);
        Require(card.IsCode && !card.HasInlineWorkspace && card.Definition.InputPorts!.Count == 1 && card.Definition.OutputPorts!.Count == 1, "A new Code node has no pin on each side.");
        graph.History.Undo();
        Require(graph.Nodes.Count == 0, "Making a Code node is not one step.");
        card = Wired(shown, Ember);
        graph.SelectNode(card);
        Wait(shown.Window);
        var lines = shown.Canvas.GetVisualDescendants().OfType<CodeCardLines>().Single();
        var texts = lines.GetVisualDescendants().OfType<TextBlock>().ToArray();
        Require(texts.Count(text => text.Name == "CodeCardLine") == 4 && texts.All(text => text.Name != "CodeCardMistake"), "The card does not show its calculations: " + string.Join(" / ", texts.Select(text => text.Inlines?.Text ?? text.Text)));
        // Selected only: the Inspector has the pins.
        Require(shown.Say("CodeInputs") == "Age Scalar 0.6 | Life Scalar 2" && shown.Say("CodeOutputs").StartsWith("Brightness Scalar ", StringComparison.Ordinal), $"The Inspector has {shown.Say("CodeInputs")} and {shown.Say("CodeOutputs")}.");
        var selected = shown.Say("CodeInputs") + shown.Say("CodeOutputs");
        shown.Open(Card(graph));
        Require(graph.IsCodeGraph && shown.Code.IsEffectivelyVisible && !shown.Canvas.FindControl<ScrollViewer>("GraphScrollViewer")!.IsEffectivelyVisible && shown.Box.Text == Ember, "The text does not take the place of the graph.");
        Require(shown.Pins is not null && shown.Say("CodeInputs") + shown.Say("CodeOutputs") == selected, "Opened, the Inspector has something else: " + (shown.Pins is null ? "nothing" : shown.Say("CodeInputs")));
        Require(Part<TextBlock>(shown.Code, "CodeValues").Text!.Split('\n') is [_, "0.600", "2.00", _, "0.300", ..], "The values beside the lines: " + Part<TextBlock>(shown.Code, "CodeValues").Text);
        graph.NavigateToGraph(0);
        Wait(shown.Window);
        Require(!graph.IsCodeGraph && Wires(graph) == 2 && shown.Canvas.FindControl<ScrollViewer>("GraphScrollViewer")!.IsEffectivelyVisible, "The way back does not show the graph.");
    });

    private static void InTheInspector() => With(shown =>
    {
        var graph = shown.Graph;
        graph.SelectNode(Wired(shown, Ember));
        Wait(shown.Window);
        foreach (var open in new[] { false, true })
        {
            if (open) shown.Open(Card(graph));
            var before = Code(shown);
            void Undone(string what)
            {
                graph.History.Undo();
                Wait(shown.Window);
                Require(Code(shown) == before, $"{what} is not one undo step: {Code(shown)}");
                if (open) Require(shown.Box.Text == before, $"{what}: after undo the open text is another one.");
            }
            void Enter(TextBox box, string text) { Put(box, text); Press(box, Key.Enter); Wait(shown.Window); }
            Enter(Part<TextBox>(shown.Rows("CodeInputs")[0], "CodePinName"), "Seconds");
            Require(Code(shown).Contains("Seconds : input Scalar = 0.6") && Code(shown).Contains("clamp(Seconds / max(Life") && (open || Wires(graph) == 2), "Another name does not change the lines: " + Code(shown));
            if (open) Require(shown.Box.Text == Code(shown), "The open text does not follow the Inspector.");
            Undone("A name");
            Enter(Part<TextBox>(shown.Rows("CodeInputs")[1], "CodePinValue"), "3");
            Require(Code(shown).Contains("Life : input Scalar = 3"), "A value does not change its line.");
            Undone("A value");
            Part<ComboBox>(shown.Rows("CodeInputs")[1], "CodePinType").SelectedItem = "Int";
            Wait(shown.Window);
            Require(Code(shown).Contains("Life : input Int = 2"), "A type does not change its line: " + Code(shown));
            Undone("A type");
            Part<IconButton>(shown.Pins!, "AddCodeInput").RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Wait(shown.Window);
            Require(shown.Rows("CodeInputs").Length == 3 && Part<TextBox>(shown.Rows("CodeInputs")[2], "CodePinName").IsFocused, $"A new input does not wait for its name (open: {open}): {shown.Say("CodeInputs")}, the keyboard is at {(shown.Window.FocusManager?.GetFocusedElement() as Control)?.Name}.");
            // Typed over, and on with the Tab key: the keyboard is in the value then, and the name is taken.
            var (row, step) = (shown.Rows("CodeInputs")[2], Part<TextBox>(shown.Rows("CodeInputs")[2], "CodePinValue"));
            Put(Part<TextBox>(row, "CodePinName"), "Size");
            step.Focus();
            Wait(shown.Window);
            Require(Code(shown).Contains("Size : input Scalar = 0") && step.IsFocused && shown.Rows("CodeInputs")[2] == row, $"The keyboard leaves the row with the name (open: {open}).");
            graph.History.Undo();
            shown.Window.FocusManager?.Focus(null);
            Undone("A new input");
        }
        graph.NavigateToGraph(0);
        // A type that the wire does not fit takes it away, and undo brings both back.
        var path = new[] { Card(graph).Id };
        graph.EditCodePins(path, text => CodePins.Remove(text, CodePins.Of(text)[0]), "Age");
        Require(Wires(graph) == 1 && Card(graph).Definition.InputPorts!.Count == 1, "An input that is removed stays as a pin.");
        graph.History.Undo();
        Require(Wires(graph) == 2, "Undo does not bring the wire back.");
        graph.SelectNode(Card(graph));
        Wait(shown.Window);
        Require(shown.Pins is not null && Code(shown) == Ember, "The Inspector lost the card.");
    });

    private static void Typing() => With(shown =>
    {
        var graph = shown.Graph;
        shown.Open(Wired(shown, "x : input Scalar = 1\noutput y = x"));
        var box = shown.Box;
        box.Focus();
        box.CaretIndex = box.Text!.Length;
        Type(box, " * 2");
        Wait(shown.Window);
        Require(Code(shown).EndsWith("output y = x * 2") && !shown.Graph.ReadCode(graph.GraphPath)!.HasMistakes, "What is typed does not reach the document: " + Code(shown));
        Require(box.IsFocused && box.CaretIndex == box.Text.Length, "Typing loses the caret.");
        Press(box, Key.Z, KeyModifiers.Control);
        Wait(shown.Window);
        Require(box.Text.EndsWith("output y = x"), "One undo does not take back what was typed in one go: " + box.Text);
        Press(box, Key.Y, KeyModifiers.Control);
        Wait(shown.Window);
        Require(box.Text.EndsWith("x * 2"), "Redo: " + box.Text);
        // The list of words, in the second line.
        box.CaretIndex = box.Text.Length;
        Type(box, " + cla");
        Wait(shown.Window);
        Require(shown.Code.Completion.Offer?.Entries.Any(entry => entry.Label == "clamp") == true, "No list stands at the word.");
        Press(box, Key.Tab);
        Type(box, "x");
        Wait(shown.Window);
        Require(Code(shown).EndsWith("x * 2 + clamp(x)"), "The word of the list: " + Code(shown));
        // A line that is cut and put in again has its wire.
        graph.NavigateToGraph(0);
        Require(Wires(graph) == 2, "Typing takes a wire away.");
        shown.Open(Card(graph));
        Put(box, "output y = 1");
        Wait(shown.Window);
        Put(box, "output y = x\nx : input Scalar = 1");
        Wait(shown.Window);
        graph.NavigateToGraph(0);
        Require(Wires(graph) == 2, "A line that was cut and put in again lost its wire.");
    });

    private static void MistakeAndBack() => With(shown =>
    {
        var graph = shown.Graph;
        shown.Open(Wired(shown, Ember));
        foreach (var (from, to) in new[] { ("* flicker", "* flick"), ("Age : input Scalar = 0.6", "Age : inp"), ("output Brightness = clamp(fade * flicker)", "output Bri") })
        {
            Put(shown.Box, Ember.Replace(from, to));
            Wait(shown.Window);
            Require(Code(shown).Contains(to) && Part<StackPanel>(shown.Code, "CodeMistakes").IsEffectivelyVisible, $"'{to}' is no mistake.");
            graph.NavigateToGraph(0);
            Wait(shown.Window);
            Require(Wires(graph) == 2, $"'{to}' takes a wire away.");
            Require(shown.Canvas.GetVisualDescendants().OfType<TextBlock>().Any(text => text.Name == "CodeCardMistake"), $"'{to}': the card says nothing.");
            shown.Open(Card(graph));
            Put(shown.Box, Ember);
            Wait(shown.Window);
            Require(!Part<StackPanel>(shown.Code, "CodeMistakes").IsEffectivelyVisible && Code(shown) == Ember, $"'{to}' cannot be repaired.");
        }
    });

    private static void SavedAndOpened()
    {
        GraphSnapshot? saved = null;
        foreach (var text in new[] { Ember, Ember.Replace("Age : input Scalar = 0.6", "Age : in") })
        {
            With(shown =>
            {
                var card = Wired(shown, Ember);
                shown.Graph.SetCode([card.Id], text);
                saved = shown.Graph.CreateSnapshot();
            });
            var file = EffectPrinter.Print(saved!).Write();
            With(shown =>
            {
                Require(Card(shown.Graph).ChildGraph!.Code == text && Wires(shown.Graph) == 2, "The file loses the text or a wire.");
                Require(EffectPrinter.Print(shown.Graph.CreateSnapshot()).Write() == file, "The file is another one after it was opened.");
                // Repaired after it was opened: the same as if nothing had happened.
                shown.Graph.SetCode([Card(shown.Graph).Id], Ember);
                Require(Wires(shown.Graph) == 2 && !Card(shown.Graph).ChildGraph!.Nodes.Any(node => EffectReader.IsClosed(node.Kind)), "The text cannot be repaired after it was opened.");
            }, EffectReader.ReadToOpen(EffectFile.Read(file)).Graph);
        }
    }

    /// <summary>A text that was typed gives the same package as its nodes laid out as cards.</summary>
    private static void SameAsCards()
    {
        foreach (var gpu in new[] { false, true })
        {
            var (first, id, _) = CodeTextTests.ForOwners(gpu);
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            graph.InitializeFromSnapshot(first);
            var way = Way(first, [], id)!;
            graph.SetCode(way, graph.CodeAt(way)!.Code!.Replace("40", "30") + "\nmore = 1");
            var typed = graph.CreateSnapshot();
            GraphSnapshot Cards(GraphSnapshot level) => level with { Nodes = [.. level.Nodes.Select(node => node.Id == id
                ? node with { ChildGraph = node.ChildGraph! with { Code = null, Nodes = [.. node.ChildGraph.Nodes.Select(inner => inner with { ExpressionOwner = null })] } }
                : node.ChildGraph is { } child ? node with { ChildGraph = Cards(child) } : node)] };
            var (one, other) = (CodeTextTests.Compile(typed), CodeTextTests.Compile(Cards(typed)));
            Require(one.Count > 0 && one.Keys.SequenceEqual(other.Keys) && one.All(item => item.Value.AsSpan().SequenceEqual(other[item.Key])), $"{(gpu ? "GPU" : "CPU")}: the text and the cards give other packages.");
            Require(!CodeTextTests.Compile(first).All(item => one.TryGetValue(item.Key, out var bytes) && bytes.AsSpan().SequenceEqual(item.Value)), "What was typed changes nothing in the package.");
        }
    }

    /// <summary>What the page says: with a mistake nothing new is sent, so that the engine goes on with the effect from before.</summary>
    private static void NothingIsSentWithAMistake()
    {
        foreach (var gpu in new[] { false, true })
            foreach (var change in new Func<string, string>[] { text => text + "\nmore = clmp(1)", text => text.Replace("sin(", "sni("), text => text + "\nmore : inp" })
            {
                var (first, id, _) = CodeTextTests.ForOwners(gpu);
                var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
                graph.InitializeFromSnapshot(first);
                var way = Way(first, [], id)!;
                graph.SetCode(way, change(graph.CodeAt(way)!.Code!));
                var refused = false;
                try { CodeTextTests.Compile(graph.CreateSnapshot()); }
                catch (Exception error) when (error is InvalidDataException or InvalidOperationException or ArgumentException or NotSupportedException or System.Text.Json.JsonException) { refused = true; }
                Require(refused, $"{(gpu ? "GPU" : "CPU")}: a text with a mistake is converted: {graph.CodeAt(way)!.Code}");
            }
    }

    private static Guid[]? Way(GraphSnapshot level, Guid[] path, Guid id) => level.Nodes.Any(node => node.Id == id) ? [.. path, id]
        : level.Nodes.Where(node => node.ChildGraph is not null).Select(node => Way(node.ChildGraph!, [.. path, node.Id], id)).FirstOrDefault(found => found is not null);

    // ---- How it looks

    private static void Pictures()
    {
        if (Environment.GetEnvironmentVariable("LIBERAFX_CODE_PICTURES") is not { Length: > 0 } folder) return;
        Directory.CreateDirectory(folder);
        var themes = new ThemeSettingsService();
        var first = themes.Current;
        try
        {
            foreach (var (scheme, look) in new[] { (ThemeSettingsService.SmokyQuartz, "dark"), (ThemeSettingsService.Moonstone, "light") })
            {
                themes.Apply(first with { ColorScheme = scheme });
                foreach (var language in new[] { "ja", "en" })
                {
                    Speak(language);
                    var text = language == "ja" ? EmberJa : Ember;
                    With(shown =>
                    {
                        void Shot(string state)
                        {
                            Wait(shown.Window);
                            FormulaPictures.Save(shown.Window, Path.Combine(folder, $"{look}-{language}-{state}.png"));
                        }
                        FormulaClock.Set(1.2);
                        var card = Wired(shown, text);
                        card.Name = language == "ja" ? "火の粉の明るさ" : "Ember brightness";
                        shown.Graph.SelectNode(null);
                        Shot("1-card");
                        shown.Graph.SelectNode(Card(shown.Graph));
                        Shot("2-selected");
                        shown.Open(Card(shown.Graph));
                        shown.Box.Focus();
                        shown.Box.CaretIndex = text.IndexOf("clamp", StringComparison.Ordinal);
                        Shot("3-open");
                        var end = text.TrimEnd().Length - 1;
                        shown.Box.CaretIndex = end;
                        Type(shown.Box, " + cla");
                        Shot("4-list");
                        Press(shown.Box, Key.Escape);
                        Put(shown.Box, text.Replace(language == "ja" ? "* ちらつき)" : "* flicker)", language == "ja" ? "* ちらつ)" : "* flickr)"));
                        Shot("5-mistake");
                        shown.Graph.NavigateToGraph(0);
                        Shot("6-card-mistake");
                    });
                }
            }
        }
        finally { themes.Apply(first); }
    }

    private static void Require(bool good, string problem)
    {
        if (!good) throw new InvalidOperationException(problem);
    }
}
