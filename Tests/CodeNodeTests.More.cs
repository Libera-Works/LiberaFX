using System.Diagnostics;
using System.Reflection;
using System.Text.Json;
using Avalonia.Controls;
using Avalonia.Controls.Presenters;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.VisualTree;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Language;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Windows;
using LiberaFx.Views.Panels;
using static LiberaFx.Tests.FormulaFieldTests;

namespace LiberaFx.Tests;

internal static partial class CodeNodeTests
{
    // Written as nobody else would: every one of its letters is of the author.
    private const string Own = "//  my   lines\n\n\n  Age : input Scalar = 0.60   // seconds\n\tLife :input Scalar=2\n`日本　語` : input Bool = true\n\nt   =  clamp( Age/max(Life,0.001) , 0, 1 )  // 全角　も\n\n\n   // between\nfade=sin( t )+max( t ,b: 1.0 )\n\noutput  Out = fade\n\n";

    /// <summary>What somebody typed stays to the letter: through the page, a file, and every edit of the Inspector but for the lines that it is about.</summary>
    private static void TypedTextStays()
    {
        string? file = null;
        With(shown =>
        {
            var graph = shown.Graph;
            shown.Open(Wired(shown, "Age : input Scalar = 1\noutput y = Age"));
            Put(shown.Box, Own);
            Wait(shown.Window);
            Require(!graph.ReadCode(graph.GraphPath)!.HasMistakes, "The text of the test has a mistake: " + GraphWorkspaceViewModel.CodeProblem(graph.ReadCode(graph.GraphPath)!));
            Require(Code(shown) == Own && shown.Box.Text == Own, $"Typed text is another one in the document: '{Code(shown)}'.");
            graph.NavigateToGraph(0);
            Wait(shown.Window);
            shown.Open(Card(graph));
            Require(shown.Box.Text == Own, "Opened again, the text is another one.");
            file = EffectPrinter.Print(graph.CreateSnapshot()).Write();
        });
        var saved = EffectReader.ReadToOpen(EffectFile.Read(file!)).Graph;
        Require(saved.Nodes.Single(node => node.ChildGraph?.Code is not null).ChildGraph!.Code == Own, "The file changes the text.");

        CodePin Pin(string name) => CodePins.Of(Own).Single(pin => pin.Name == name);
        var lines = Own.Split('\n');
        void Only(string? now, string what, params string[] changed)
        {
            var after = now!.Split('\n');
            Require(after.Length == lines.Length, $"{what} changes the number of lines.");
            for (var index = 0; index < lines.Length; index++)
                Require(after[index] == lines[index] || changed.Any(word => lines[index].Contains(word)), $"{what} changes the line '{lines[index]}' to '{after[index]}'.");
            Require(now != Own, $"{what} changes nothing.");
        }
        Only(CodePins.WithValue(Own, Pin("Age"), "3"), "A value", "  Age :");
        Require(CodePins.WithValue(Own, Pin("Age"), "3").Contains("  Age : input Scalar = 3   // seconds\n"), "A value changes more of its line than the value.");
        Only(CodePins.WithType(Own, Pin("Life"), "Int"), "A type", "Life :input");
        Only(CodePins.Rename(Own, Pin("Age"), "Old"), "A name", "Age");
        Require(CodePins.Rename(Own, Pin("Age"), "Old")!.Contains("clamp( Old/max(Life,0.001) , 0, 1 )  // 全角　も\n"), "A name changes more of a line than the name.");
        Only(CodePins.Move(Own, Pin("Life"), -1), "Moving", "  Age :", "Life :input");
        foreach (var isInput in new[] { true, false })
        {
            var added = CodePins.Add(Own, isInput).Split('\n').ToList();
            added.Remove(isInput ? "input1 : input Scalar = 0" : "output output1 = 0");
            Require(string.Join('\n', added) == Own, "A new pin changes another line.");
        }
        Require(CodePins.Add("a = 1\n\n\n", false).StartsWith("a = 1\n\n\n", StringComparison.Ordinal), "A new output takes empty lines away.");
        Require(CodePins.Remove(Own, Pin("Life")) == Own.Replace("\tLife :input Scalar=2\n", ""), "Removing changes another line.");
        // The writer of cards leaves nothing out that was set.
        var cards = CodeText.Write(CodeText.Read("a = clamp(time, min: 0, max: 1)\noutput b = a", Guid.NewGuid()).Graph).Text!;
        Require(cards.Contains(", 0, 1)"), "The writer leaves values out: " + cards);
    }

    /// <summary>The menu of a pin, opened by its button.</summary>
    private static void MenuOfAPin() => With(shown =>
    {
        var graph = shown.Graph;
        const string text = "a : input Scalar = 1\n// b is more\nb : input Scalar = 2\n\noutput o = a + b\noutput p = b";
        graph.SelectNode(Wired(shown, text));
        Wait(shown.Window);
        void Choose(string list, int row, string item, string expected)
        {
            foreach (var open in new[] { false, true })
            {
                if (open) shown.Open(Card(graph));
                var more = Part<Button>(shown.Rows(list)[row], "CodePinMore");
                more.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                Pump(shown.Window);
                var menu = (MenuFlyout)FlyoutBase.GetAttachedFlyout(more)!;
                var entry = menu.Items.OfType<MenuItem>().Single(found => found.Name == item);
                Require(menu.IsOpen && entry.IsEffectivelyEnabled, $"{item} of row {row} cannot be chosen.");
                entry.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
                menu.Hide();
                Wait(shown.Window);
                Require(Code(shown) == expected, $"{item}: {Code(shown)}");
                graph.History.Undo();
                Wait(shown.Window);
                Require(Code(shown) == text, $"{item} is not one undo step.");
                if (open) { graph.NavigateToGraph(0); graph.SelectNode(Card(graph)); Wait(shown.Window); }
                Require(Wires(graph) == 2, $"After the undo of {item} a wire is gone.");
            }
        }
        Choose("CodeInputs", 0, "CodePinDown", "b : input Scalar = 2\n// b is more\na : input Scalar = 1\n\noutput o = a + b\noutput p = b");
        Choose("CodeInputs", 1, "CodePinUp", "b : input Scalar = 2\n// b is more\na : input Scalar = 1\n\noutput o = a + b\noutput p = b");
        Choose("CodeOutputs", 0, "CodePinDown", text.Replace("output o = a + b\noutput p = b", "output p = b\noutput o = a + b"));
        Choose("CodeOutputs", 1, "CodePinRemove", text.Replace("\noutput p = b", ""));
        // What another line reads is removed too; that line says what is missing.
        Choose("CodeInputs", 1, "CodePinRemove", text.Replace("b : input Scalar = 2\n", ""));
        var top = Part<Button>(shown.Rows("CodeInputs")[0], "CodePinMore");
        top.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        var first = (MenuFlyout)FlyoutBase.GetAttachedFlyout(top)!;
        Require(!first.Items.OfType<MenuItem>().Single(item => item.Name == "CodePinUp").IsEnabled, "The first pin can move up.");
        first.Hide();
    });

    private static void NamesInUse() => With(shown =>
    {
        var graph = shown.Graph;
        shown.Open(Wired(shown, Ember));
        var name = Part<TextBox>(shown.Rows("CodeInputs")[0], "CodePinName");
        foreach (var taken in new[] { "Life", "fade", "Brightness", "", "a#1" })
        {
            name = Part<TextBox>(shown.Rows("CodeInputs")[0], "CodePinName");
            Put(name, taken.Length == 0 ? " " : taken);
            Press(name, Key.Enter);
            Wait(shown.Window);
            Require(Code(shown) == Ember && graph.ConnectionStatus.Contains("cannot be used"), $"The name '{taken}' is taken: {graph.ConnectionStatus}");
            // The typed name waits to be repaired; somebody who goes on has the old one again.
            shown.Box.Focus();
            Wait(shown.Window);
            Require(Code(shown) == Ember && Part<TextBox>(shown.Rows("CodeInputs")[0], "CodePinName").Text == "Age", $"The box keeps the name '{taken}'.");
        }
        Put(shown.Box, Ember.Replace("fade = t", "t = t"));
        Wait(shown.Window);
        var said = Part<StackPanel>(shown.Code, "CodeMistakes").GetVisualDescendants().OfType<TextBlock>().First(text => text.Name == "CodeMistake").Text!;
        Require(said.StartsWith("Line 7") && said.Contains("Line 5 has the name t already"), "Two lines with one name: " + said);
        graph.NavigateToGraph(0);
        Require(Wires(graph) == 2, "Two lines with one name take a wire away.");
    });

    /// <summary>A word that the input method puts together is seen, and Enter takes that word and not one of the list.</summary>
    private static void InputMethod() => With(shown =>
    {
        shown.Open(Wired(shown, "進み : input Scalar = 1\noutput y = 進み"));
        var box = shown.Box;
        box.Focus();
        box.CaretIndex = box.Text!.Length;
        Type(box, " + cla");
        Wait(shown.Window);
        Require(shown.Code.Completion.Offer is not null, "No list stands at the word.");
        var before = box.Text;
        var letters = box.GetVisualDescendants().OfType<TextPresenter>().Single();
        var ink = shown.Code.GetVisualDescendants().OfType<CodeInk>().Single();
        letters.SetCurrentValue(TextPresenter.PreeditTextProperty, "すす");
        Wait(shown.Window);
        Require(!ink.IsVisible && box.Foreground is Avalonia.Media.ISolidColorBrush { Color.A: > 200 }, "A word of the input method is not seen: " + box.Foreground);
        foreach (var key in new[] { Key.Enter, Key.Tab, Key.Down, Key.Escape })
        {
            var press = new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = key };
            shown.Code.Completion.GetType().GetMethod("OnKey", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(shown.Code.Completion, [box, press]);
            Require(!press.Handled && box.Text == before && shown.Code.Completion.Offer is not null, $"The list takes {key} away from the input method.");
        }
        letters.SetCurrentValue(TextPresenter.PreeditTextProperty, null);
        Type(box, "進み");
        Wait(shown.Window);
        Require(ink.IsVisible && box.Foreground is Avalonia.Media.ISolidColorBrush { Color.A: 0 } && box.Text == before + "進み", "After the word the colours are not back.");
    });

    /// <summary>Many lines at once, and how long the editor is busy with one letter in a text of 200 lines.</summary>
    private static void ManyLines() => With(shown =>
    {
        var graph = shown.Graph;
        shown.Open(Wired(shown, "x : input Scalar = 1\noutput y = x"));
        var body = string.Join("\r\n", Enumerable.Range(1, 196).Select(index => index % 7 == 0 ? $"// part {index}" : $"v{index} = {(index == 1 ? "x" : $"v{(index % 7 == 1 ? index - 2 : index - 1)}")} * 0.5 + sin(x * {index})"));
        Put(shown.Box, "x : input Scalar = 1\r\n\r\n" + body + "\r\n\r\noutput y = v195\r\n");
        Wait(shown.Window);
        Require(!Code(shown).Contains('\r') && CodeText.Lines(Code(shown)).Length == 201 && !graph.ReadCode(graph.GraphPath)!.HasMistakes, "Many lines at once: " + GraphWorkspaceViewModel.CodeProblem(graph.ReadCode(graph.GraphPath)!));
        Require(shown.Box.Text == Code(shown) && shown.Box.CaretIndex == shown.Box.Text.Length, "The caret does not stand behind what was put in.");
        var box = shown.Box;
        box.CaretIndex = box.Text!.IndexOf("v100 = ", StringComparison.Ordinal) + "v100 = ".Length;
        var (letters, sends) = (new List<double>(), new List<double>());
        for (var turn = 0; turn < 12; turn++)
        {
            var clock = Stopwatch.StartNew();
            Type(box, turn % 2 == 0 ? "1" : "+");
            Pump(shown.Window);
            letters.Add(clock.Elapsed.TotalMilliseconds);
            if (turn % 2 == 0) continue;
            clock.Restart();
            shown.Code.Send();
            Pump(shown.Window);
            sends.Add(clock.Elapsed.TotalMilliseconds);
        }
        if (Environment.GetEnvironmentVariable("LIBERAFX_CODE_TIMES") is not null)
        {
            var (way, said) = (graph.GraphPath.ToArray(), Code(shown));
            void Time(string what, Action act)
            {
                var times = new List<double>();
                for (var turn = 0; turn < 7; turn++) { var clock = Stopwatch.StartNew(); act(); times.Add(clock.Elapsed.TotalMilliseconds); }
                Console.WriteLine($"    {what}: {times.Order().ElementAt(3):0.0} ms");
            }
            var now = graph.CodeAt(way)!;
            Time("read", () => CodeText.Read(said, way[^1], now, NodePlace.Effect));
            Time("read without the place", () => CodeText.Read(said, way[^1], now));
            Time("read for the first time", () => CodeText.Read(said, way[^1]));
            Time("cost", () => GraphWorkspaceViewModel.CodeCost(now));
            Time("snapshot", () => graph.CreateSnapshot());
            Time("validate", () => GraphValidator.Validate(graph.CreateSnapshot()));
            var ink = shown.Code.GetVisualDescendants().OfType<CodeInk>().Single();
            Time("ink", ink.Show);
            Time("ink and layout", () => { ink.Show(); shown.Window.UpdateLayout(); });
            var column = Part<TextBlock>(shown.Code, "CodeNumbers");
            Time("box layout", () => { shown.Box.InvalidateMeasure(); shown.Box.GetVisualDescendants().OfType<TextPresenter>().Single().InvalidateMeasure(); shown.Window.UpdateLayout(); });
            Time("offer", () => shown.Code.Completion.Update(asked: true));
            Time("letter", () => shown.Box.RaiseEvent(new TextInputEventArgs { RoutedEvent = InputElement.TextInputEvent, Text = "1" }));
            Time("jobs", () => Avalonia.Threading.Dispatcher.UIThread.RunJobs());
            Time("letter and jobs", () => { shown.Box.RaiseEvent(new TextInputEventArgs { RoutedEvent = InputElement.TextInputEvent, Text = "1" }); Avalonia.Threading.Dispatcher.UIThread.RunJobs(); });
            Time("pump", () => Pump(shown.Window));
            Time("resolve", () => GraphPolymorphism.Resolve(now));
            Time("complete", () => shown.Code.Completion.Update(asked: false));
            var even = 0;
            Time("set", () => graph.SetCode(way, said + (++even % 2 == 0 ? "\n// a" : "\n// b"), typing: true));
        }
        double Middle(List<double> times) => times.Order().ElementAt(times.Count / 2);
        Console.WriteLine($"  200 lines: a letter {Middle(letters):0.0} ms, a pause after it {Middle(sends):0.0} ms (middle of {letters.Count} and {sends.Count}; the machine has other work).");
        Require(Middle(letters) < 200 && Middle(sends) < 2000, "Typing in 200 lines stands still.");
    });

    private static void Conditions() => With(shown =>
    {
        shown.Open(Wired(shown, "x : input Scalar = 2\nbig = x > 1\nboth = big and not (x == 3)\noutput y = both ? x * 10 : 0"));
        Require(Part<TextBlock>(shown.Code, "CodeValues").Text == "2.00\ntrue\ntrue\n20.0", "The values of conditions: " + Part<TextBlock>(shown.Code, "CodeValues").Text);
        var value = Part<TextBox>(shown.Rows("CodeInputs")[0], "CodePinValue");
        Put(value, "3");
        Press(value, Key.Enter);
        Wait(shown.Window);
        Require(Part<TextBlock>(shown.Code, "CodeValues").Text == "3.00\ntrue\nfalse\n0", "Another value: " + Part<TextBlock>(shown.Code, "CodeValues").Text);
        // A colour, whose node is registered in another way than the other types.
        var box = shown.Box;
        Put(box, "tint : input Color = (1, 0.5, 0.25, 1)\nfour = colorToVector4(tint)\noutput y = four * 2");
        Wait(shown.Window);
        Require(Part<TextBlock>(shown.Code, "CodeValues").Text?.Split('\n') is ["1.00  0.500  0.250  1.00", "1.00  0.500  0.250  1.00", "2.00  1.00  0.500  2.00"], "The values of a colour: " + Part<TextBlock>(shown.Code, "CodeValues").Text);
        // The words that go on, and the one that begins.
        foreach (var (typed, word, result) in new[] { ("a = big an", "and", "a = big and "), ("a = big o", "or", "a = big or "), ("a = no", "not", "a = not ") })
        {
            Put(box, "x : input Scalar = 2\nbig = x > 1\noutput y = x\n" + typed);
            box.CaretIndex = box.Text!.Length;
            Wait(shown.Window);
            Require(shown.Code.Completion.Offer?.Entries[0].Label == word, $"'{typed}' offers {shown.Code.Completion.Offer?.Entries[0].Label ?? "nothing"}.");
            Press(box, Key.Tab);
            Require(box.Text.EndsWith("\n" + result, StringComparison.Ordinal), $"'{typed}' becomes '{box.Text[(box.Text.LastIndexOf('\n') + 1)..]}'.");
        }
    });

    private static void FromTheSearch() => With(shown =>
    {
        var graph = shown.Graph;
        var source = graph.CreateNode(new("FloatX3"), 40, 80);
        void Choose(Action open)
        {
            open();
            var (query, results) = (shown.Canvas.FindControl<TextBox>("NodeSearchBox")!, shown.Canvas.FindControl<ListBox>("NodeSearchResults")!);
            Pump(shown.Window);
            query.Text = "code";
            Pump(shown.Window);
            results.SelectedItem = results.Items.OfType<NodeCatalogEntryViewModel>().Single(entry => entry.Preset?.Kind == NamedNodePreset.Code);
            Press(query, Key.Enter);
            Wait(shown.Window);
        }
        Choose(() => typeof(GraphEditorView).GetMethod("ShowNodeSearch", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(shown.Canvas, [new Avalonia.Point(300, 100)]));
        Require(Code(shown) == GraphWorkspaceViewModel.NewCode, "The search makes no Code node.");
        graph.History.Undo();
        Require(graph.Nodes.All(node => !node.IsCode), "A Code node of the search is not one step.");
        Choose(() => shown.Canvas.ShowNodeSearchForPendingOutput(graph.Nodes.Single(), null, new Avalonia.Point(300, 100)));
        Require(Card(graph).Definition.InputPorts![0].PortType == "FloatX3" && Wires(graph) == 1, "The Code node does not take the wire that waits.");
    });

    // ---- Cards into text, and back

    private static readonly string[] Around = ["before", "after"];

    /// <summary>Cards with a wire from outside and one to outside, as somebody lays them.</summary>
    private static GraphNodeViewModel[] Cards(GraphWorkspaceViewModel graph)
    {
        GraphNodeViewModel Make(string kind, string? name, double x)
        {
            var node = graph.CreateNode(new(kind), x, 80);
            if (name is not null) node.Name = name;
            return node;
        }
        GraphNodeViewModel before = Make("Clamp", "before", 0), sine = Make("Sin", null, 300), size = Make("Max", "Size", 600), after = Make("Clamp", "after", 900);
        void Wire(GraphNodeViewModel from, GraphNodeViewModel to, string pin) => Require(graph.TryConnectNodes(from, to, out var problem, targetPortId: pin), $"{from.Name} to {to.Name}: {problem}");
        Wire(before, sine, "a");
        Wire(before, size, "b");
        Wire(sine, size, "a");
        Wire(size, after, "a");
        return [before, sine, size, after];
    }

    private static void IntoCode() => With(shown =>
    {
        var graph = shown.Graph;
        var cards = Cards(graph);
        var first = graph.CreateSnapshot();
        graph.SetSelection([cards[1], cards[2]]);
        Require(graph.CanTurnIntoCode, "The cards cannot become code.");
        graph.TurnIntoCode();
        Wait(shown.Window);
        Require(graph.Nodes.Count == 3 && Code(shown) == "before : input Scalar\n\noutput Size = max(sin(before), before)" && Wires(graph) == 2 && graph.SelectedNode == Card(graph), $"The text of the cards: {Code(shown)}, {Wires(graph)} wires.");
        graph.History.Undo();
        Require(GraphSnapshot.ContentEquals(graph.CreateSnapshot(), first), "Cards into code is not one undo step.");
        graph.History.Redo();
        var wires = graph.CreateSnapshot().Connections;
        // Back by the button of the Inspector.
        var id = Card(graph).Id;
        graph.SetCode([id], "// What it is\n" + Code(shown) + " // the larger one");
        graph.SelectNode(Card(graph));
        Wait(shown.Window);
        Part<Button>(shown.Pins!, "CodeToCards").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Wait(shown.Window);
        var group = graph.Nodes.Single(node => node.Id == id);
        var inside = group.ChildGraph!;
        Require(!group.IsCode && inside.Nodes.Count == 5 && inside.Nodes.All(node => !node.Name.Contains('#') && node.ExpressionOwner is null) && graph.CreateSnapshot().Connections.ToHashSet().SetEquals(wires),
            $"Code into nodes: {string.Join(", ", inside.Nodes.Select(node => node.Name))}");
        Require(inside.Nodes.Single(node => node.Kind == GraphNodeKind.Comment).Parameters!.First(item => item.Id == "text").Value.GetString() == "What it is\nSize: the larger one", "The comments are lost.");
        graph.History.Undo();
        Require(Card(graph).Id == id && Wires(graph) == 2, "Code into nodes is not one undo step.");
        graph.History.Redo();
        // The group alone: the card stays, with its wires.
        graph.SetSelection([graph.Nodes.Single(node => node.Id == id)]);
        graph.TurnIntoCode();
        Require(Card(graph).Id == id && Wires(graph) == 2 && Code(shown).Contains("output Size = max(sin(before), before)") && Code(shown).StartsWith("// What it is"), "The group as text: " + Code(shown));
        // From the page too, which gives its place to the canvas.
        shown.Open(Card(graph));
        Part<Button>(shown.Pins!, "CodeToCards").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Wait(shown.Window);
        Require(!graph.IsCodeGraph && shown.Canvas.FindControl<ScrollViewer>("GraphScrollViewer")!.IsEffectivelyVisible && graph.Nodes.Count == 5, "Turned into nodes while it is open, the canvas does not come.");
        foreach (var gpu in new[] { false, true })
        {
            var (effect, card, _) = CodeTextTests.ForOwners(gpu);
            var document = new GraphWorkspaceViewModel(new UndoRedoManager());
            document.InitializeFromSnapshot(effect);
            document.TurnIntoCards(Way(effect, [], card)!);
            var (one, other) = (CodeTextTests.Compile(effect), CodeTextTests.Compile(document.CreateSnapshot()));
            Require(one.Keys.SequenceEqual(other.Keys) && one.All(item => item.Value.AsSpan().SequenceEqual(other[item.Key])), $"{(gpu ? "GPU" : "CPU")}: the nodes give another package than the text.");
        }
    });

    private static void IntoCodeRefused() => With(shown =>
    {
        var graph = shown.Graph;
        string Says(Action act)
        {
            try { act(); }
            catch (InvalidOperationException error) { return error.Message; }
            return "nothing";
        }
        var curve = graph.CreateNode(new("FloatFCurve"), 0, 0);
        curve.Name = "My curve";
        graph.SetSelection([curve]);
        var before = graph.CreateSnapshot();
        Require(Says(() => graph.TurnIntoCode()).Contains("My curve: ") && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "A curve becomes text.");
        var card = graph.CreateCodeNode("a = \noutput o = a", 300, 0);
        Require(Says(() => graph.TurnIntoCards(card)).Contains("Line 1"), "A text with a mistake becomes nodes.");
        graph.SetSelection([card]);
        Require(!graph.CanTurnIntoCode, "A Code node can become code.");

        // The cards before and behind a card that is not chosen: the text would need its own value.
        var (first, between, last) = (graph.CreateNode(new("Clamp"), 0, 300), graph.CreateNode(new("Clamp"), 200, 300), graph.CreateNode(new("Clamp"), 400, 300));
        between.Name = "In the middle";
        string? why = null;
        Require(graph.TryConnectNodes(first, between, out why) && graph.TryConnectNodes(between, last, out why), "Three cards in a row: " + why);
        graph.SetSelection([first, last]);
        before = graph.CreateSnapshot();
        var said = Says(() => graph.TurnIntoCode());
        Require(said.Contains("'In the middle' stands between", StringComparison.Ordinal) && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "Cards around another one become one text: " + said);
    });

    /// <summary>No other way changes the nodes behind a text.</summary>
    private static void OnlyByItsText() => With(shown =>
    {
        var graph = shown.Graph;
        shown.Open(Wired(shown, Ember));
        var before = graph.CreateSnapshot();
        var refused = 0;
        foreach (var act in new Action[] { () => graph.CreateNode(new("Clamp"), 0, 0), () => graph.DisconnectConnection(graph.Connections[0]), () => graph.RenameNode(graph.Nodes[0], "other") })
        {
            try { act(); }
            catch (InvalidOperationException) { refused++; }
        }
        Require(refused == 3 && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), $"The nodes of a text were changed beside it ({refused} of 3 refused).");
    });

    // ---- An assistant

    private static void ByAnAssistant() => With(shown =>
    {
        var graph = shown.Graph;
        var provider = new ActiveGraphProvider(graph);
        JsonElement Ask(Task<string> answer)
        {
            while (!answer.IsCompleted) { Avalonia.Threading.Dispatcher.UIThread.RunJobs(); Thread.Sleep(1); }
            using var said = JsonDocument.Parse(answer.GetAwaiter().GetResult());
            return said.RootElement.Clone();
        }
        string Refused(Func<Task<string>> ask)
        {
            try { Ask(ask()); }
            catch (ModelContextProtocol.McpException error) { return error.Message; }
            return "nothing";
        }
        var made = Ask(LiberaFxMcpTools.SetCode(provider, Ember, name: "Glow", x: 10, y: 20));
        var id = made.GetProperty("nodeId").GetString()!;
        Require(Card(graph) is { Name: "Glow", X: 10 } && made.GetProperty("inputs").GetArrayLength() == 2 && made.GetProperty("outputs")[0].GetProperty("name").GetString() == "Brightness", "The answer: " + made);
        graph.History.Undo();
        Require(graph.Nodes.Count == 0, "Made by an assistant it is not one undo step.");
        graph.History.Redo();
        var before = graph.CreateSnapshot();
        var mistakes = Refused(() => LiberaFxMcpTools.SetCode(provider, "a = clmp(1)\nb = (2\noutput o = a", id));
        Require(mistakes.Contains("line 1, column 5") && mistakes.Contains("Did you mean clamp?") && mistakes.Contains("line 2") && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "A text with mistakes: " + mistakes);
        var read = Ask(LiberaFxMcpTools.GetGraph(provider));
        var child = read.GetProperty("nodes")[0].GetProperty("childGraph");
        Require(child.GetProperty("code").GetString() == Ember && !child.TryGetProperty("nodes", out _), "The graph is read as: " + child);
        Require(!Ask(LiberaFxMcpTools.GetGraph(provider, childGraphs: true)).GetProperty("nodes")[0].GetProperty("childGraph").TryGetProperty("nodes", out _), "Read whole, a Code node shows its nodes.");
        // Another text keeps the pins that stay, and names the wires that go.
        var source = graph.CreateNode(new("Clamp"), 0, 300);
        source.Name = "Source";
        foreach (var port in Card(graph).Definition.InputPorts!) Require(graph.TryConnectNodes(source, Card(graph), out var problem, targetPortId: port.Id), "No wire: " + problem);
        var changed = Ask(LiberaFxMcpTools.SetCode(provider, "Age : input Scalar = 1\noutput Brightness = Age > 0 ? 1 : 0", id));
        Require(Wires(graph) == 1 && changed.GetProperty("lostWires")[0].GetString() == "Source -> Life", "Another text: " + changed);
        // A step of a plan, whose wires name the pins as the text does.
        Ask(LiberaFxMcpTools.ApplyGraphPlan(provider, [new("c", "GraphGroup", "Part", Code: "in : input Scalar\noutput out = in * 2"), new("s", "Clamp", "Number"), new("t", "Clamp", "Last")],
            [new("s", "c", "in"), new("c", "t", "a", "out")], "flow"));
        var part = graph.Nodes.Single(node => node.Name == "Part");
        Require(part.IsCode && graph.Connections.Count(wire => wire.Source == part || wire.Target == part) == 2, "The plan does not wire its Code node.");
        var count = graph.Nodes.Count;
        Require(Refused(() => LiberaFxMcpTools.ApplyGraphPlan(provider, [new("c", "GraphGroup", "Part", Code: "a = (")], [], "flow")).Contains("'c': ") && graph.Nodes.Count == count, "A plan with a wrong text changes something.");
    });

    // ---- The whole editor

    private static void WithEditor(Action<MainViewModel, DockFactory, MainWindow, GraphWorkspaceViewModel> look)
    {
        var main = new MainViewModel();
        var window = new MainWindow { DataContext = main, Width = 1600, Height = 900 };
        window.Show();
        try
        {
            Wait(window);
            main.WindowLayouts.Apply("Default");
            main.ShowDockPanel("Timeline");
            main.ShowDockPanel("Properties");
            Wait(window);
            look(main, (DockFactory)main.Layout.Factory!, window, main.RequireGraph());
        }
        finally
        {
            foreach (var floating in main.Layout.Windows?.ToArray() ?? []) floating.Host?.Exit();
            window.Close();
            main.DisposeStorageFiles();
        }
    }

    private static GraphNodeViewModel InTheEffect(GraphWorkspaceViewModel graph, string text, string name)
    {
        graph.NavigateToGraph(0);
        Require(graph.EnterLayer(GraphLayer.Effect), "There is no Effect Graph.");
        var card = graph.CreateCodeNode(text, 420, 120, name);
        graph.SelectNode(card);
        return card;
    }

    /// <summary>The Inspector as a window of its own has the same as in its place.</summary>
    private static void FloatingInspector() => WithEditor((main, factory, window, graph) =>
    {
        InTheEffect(graph, Ember, "Ember");
        var inspector = factory.Tools.Single(tool => tool.Id == "Properties");
        factory.FloatDockable(inspector);
        Wait(window);
        var host = factory.FindRoot(inspector)?.Window?.Host as Window;
        Require(host is { IsVisible: true } && host != window, "The Inspector is no window of its own.");
        string[] Names() => [.. host!.GetVisualDescendants().OfType<CodeInspectorView>().Where(view => view.IsEffectivelyVisible).SelectMany(view => view.GetVisualDescendants().OfType<TextBox>()).Where(box => box.Name == "CodePinName").Select(box => box.Text ?? "")];
        string[] expected = ["Age", "Life", "Brightness"];
        Require(Names().SequenceEqual(expected), "Selected, the floating Inspector has: " + string.Join(", ", Names()));
        graph.EnterGraph(graph.Nodes.Single(node => node.IsCode));
        Wait(window);
        Wait(host!);
        Require(graph.IsCodeGraph && Names().SequenceEqual(expected), "Opened, the floating Inspector has: " + string.Join(", ", Names()));
        Require(!window.GetVisualDescendants().OfType<CodeInspectorView>().Any(view => view.IsEffectivelyVisible), "The pins stand in the main window too.");
        // And it edits the text that is open in the other window.
        var value = host!.GetVisualDescendants().OfType<TextBox>().First(box => box.Name == "CodePinValue" && box.IsEffectivelyVisible);
        Put(value, "0.9");
        Press(value, Key.Enter);
        Wait(window);
        var box = window.GetVisualDescendants().OfType<CodeView>().Single(view => view.IsEffectivelyVisible).GetVisualDescendants().OfType<TextBox>().Single(item => item.Name == "CodeBox");
        Require(box.Text!.Contains("Age : input Scalar = 0.9"), "The floating Inspector does not change the open text.");
        // The page has its text and nothing to set.
        var page = box.GetVisualAncestors().OfType<CodeView>().First();
        Require(!page.GetVisualDescendants().Any(part => part is ComboBox or ListBox or CodeInspectorView || part is Button { IsEffectivelyVisible: true } button && button.TemplatedParent is null), "The page of the text has a list, a button or a parameter.");
    });

    private static void WholeWindow()
    {
        if (Environment.GetEnvironmentVariable("LIBERAFX_CODE_PICTURES") is not { Length: > 0 } folder) return;
        foreach (var language in new[] { "ja", "en" })
        {
            Speak(language);
            WithEditor((main, _, window, graph) =>
            {
                FormulaClock.Set(1.2);
                foreach (var (scheme, look) in new[] { (ThemeSettingsService.SmokyQuartz, "dark"), (ThemeSettingsService.Moonstone, "light") })
                {
                    main.SelectedColorScheme = scheme;
                    InTheEffect(graph, language == "ja" ? EmberJa : Ember, language == "ja" ? "火の粉の明るさ" : "Ember brightness");
                    Wait(window);
                    window.GetVisualDescendants().OfType<GraphEditorView>().First(view => view.IsEffectivelyVisible).FrameAll();
                    Wait(window);
                    FormulaPictures.Save(window, Path.Combine(folder, $"{look}-{language}-7-window-selected.png"));
                    graph.EnterGraph(graph.Nodes.Single(node => node.IsCode));
                    Wait(window);
                    FormulaPictures.Save(window, Path.Combine(folder, $"{look}-{language}-8-window-open.png"));
                    graph.NavigateToGraph(0);
                    graph.History.Undo();
                }
            });
        }
    }
}
