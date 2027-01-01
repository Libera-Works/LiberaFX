using System.Globalization;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Styling;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Language;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;

namespace LiberaFx.Tests;

/// <summary>#621 steps 3 to 5: a formula in the field of a value, in one box of a vector and on a constant; its value now, its mistakes, the words to choose from, and how it looks.</summary>
internal static class FormulaFieldTests
{
    public static void Run()
    {
        _ = new ThemeSettingsService();
        var language = LocalizationService.Shared.SelectedLanguage;
        try
        {
            Speak("en");
            var failed = new List<string>();
            foreach (var part in new Action[] { Digits, WholeValue, OnePart, Constants, ReadsAnotherCard, ReadsEveryType, Mistakes, TypingIsOneStep, Expanded, Words, Messages, Values, Fields })
            {
                Speak("en");
                try { part(); }
                catch (Exception error) when (error is InvalidOperationException or NullReferenceException or ArgumentException) { failed.Add($"{part.Method.Name}: {error.Message}{Environment.NewLine}{error.StackTrace?.Split('\n').FirstOrDefault(line => line.Contains(part.Method.Name, StringComparison.Ordinal))}"); }
            }
            FormulaPictures.Run();
            if (failed.Count > 0) throw new InvalidOperationException(string.Join(Environment.NewLine, failed));
        }
        finally { LocalizationService.Shared.SelectedLanguage = language; }
        Console.WriteLine("PASS: formulas in fields, in boxes and on constants; value now, mistakes, words, undo and looks.");
    }

    internal static void Speak(string id) => LocalizationService.Shared.SelectedLanguage = LocalizationService.Shared.Languages.First(item => item.Id == id);

    private static void Digits()
    {
        foreach (var (value, text) in new[] { (5273.2, "5273"), (5.8812, "5.88"), (.000381, "0.00038"), (0, "0"), (6, "6.00"), (.14, "0.140"), (-.5, "-0.500"), (999.7, "1000"), (12345678, "12345678") })
            Require(NumberText.Brief(value, CultureInfo.InvariantCulture) == text, $"{value} is shown as {NumberText.Brief(value, CultureInfo.InvariantCulture)}, not {text}.");
    }

    private static NodeParameterEditorViewModel Row(GraphWorkspaceViewModel graph, GraphNodeViewModel node, string id) => new(graph, node, node.RowParameters.First(item => item.Id == id));
    private static GraphNodeViewModel Card(GraphWorkspaceViewModel graph, Guid id) => graph.Nodes.Single(node => node.Id == id);
    private static JsonElement Json(object value) => JsonSerializer.SerializeToElement(value);

    // The node of a kind with a number on an input: Multiply is one.
    private static (GraphWorkspaceViewModel Graph, GraphNodeViewModel Node) New(string kind)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        return (graph, graph.CreateNode(new(kind)));
    }

    private static void WholeValue()
    {
        var (graph, node) = New("Clamp");
        using var row = Row(graph, node, "a");
        Require(row.CanHaveFormula && !row.IsFormula, "A number starts as a formula, or cannot be one.");
        row.ValueText = "2.5";
        row.FormulaCommand.Execute(null);
        Require(row.IsWholeFormula && row.FormulaText == "2.5" && graph.Nodes.Count == 1, "fx does not start with the number that was there.");
        row.TypeFormula(-1, "time * 0.5 + 1", 14);
        row.EndTyping();
        Require(row.IsWholeFormula && row.FormulaText == "time * 0.5 + 1", $"The formula reads '{row.FormulaText}'.");
        Require(graph.Nodes.Count(item => item.IsExpressionNode) == 3, "One calculation is not one node.");
        Require(!row.HasConnection && row.CanEditValue, "The wire of the formula counts as one that somebody drew.");
        graph.CreateNode(new("Time")).Name = "time";
        Require(row.FormulaText == "time() * 0.5 + 1", "Beside a card that is called time, the time of the effect has no brackets.");
        graph.History.Undo();
        if (graph.Nodes.Any(item => item.Definition.Kind.Value == "Time" && !item.IsExpressionNode)) graph.History.Undo();
        FormulaClock.Set(3);
        row.FormulaCommand.Execute(null);
        Require(!row.IsFormula && row.ValueText == "2.5" && graph.Nodes.Count == 1, $"Back to numbers is {row.ValueText}, not the value now.");
        graph.History.Undo();
        Require(row.IsFormula, "Undo does not bring the formula back.");
        graph.History.Redo();
        Require(!row.IsFormula, "Redo does not take it away again.");
    }

    private static NodeParameterEditorViewModel Vector(out GraphWorkspaceViewModel graph, out GraphNodeViewModel node)
    {
        graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        node = graph.CreateNode(new("CurlNoise"));
        var id = node.Definition.Parameters.First(item => item.Type == "vector3").Id;
        return Row(graph, node, id);
    }

    private static void OnePart()
    {
        using var row = Vector(out var graph, out _);
        (row.X, row.Y, row.Z) = ("1", "2", "3");
        row.Y = "=sin(time) * 3 + 5";
        Require(row.IsFormula && !row.IsWholeFormula && row.Y == "=sin(time) * 3 + 5" && row.X == "1.0" && row.Z == "3.0", $"One box is '{row.X}', '{row.Y}', '{row.Z}'.");
        row.Z = "4";
        Require(row.Z == "4.0" && row.Y.StartsWith('='), "A number beside a formula cannot be changed.");
        row.FormulaCommand.Execute(null);
        Require(row.IsWholeFormula && row.FormulaText == "vector3(1, sin(time) * 3 + 5, 4)", $"fx makes '{row.FormulaText}' of the boxes.");
        row.ShowPartsCommand.Execute(null);
        Require(!row.IsWholeFormula && row.Y.StartsWith('='), "The boxes do not come back.");
        row.Y = "7";
        Require(!row.IsFormula && (row.X, row.Y, row.Z) == ("1.0", "7.0", "4.0") && graph.Nodes.Count == 1, "Only numbers are left, but not as numbers.");
    }

    private static void Constants()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var vector = graph.CreateNode(new("FloatX3"));
        var target = graph.CreateNode(new("LengthVector3"));
        graph.TryConnectNodes(vector, target, out _, target.Definition.InputPorts?[0].Id);
        var id = vector.Id;
        Require(graph.Connections.Count == 1, "The test has no wire.");
        using (var row = Row(graph, vector, "value"))
        {
            (row.X, row.Y, row.Z) = ("1", "2", "3");
            row.X = "=time * 2";
        }
        var card = Card(graph, id);
        Require(card.ConstantKind?.Value == "FloatX3" && card.BaseDefinition.Kind.Value == "ComposeVector3" && card.VisibleInputPorts.Count == 0 && card.OriginalNodeName == vector.OriginalNodeName && card.DisplayName == vector.DisplayName,
            "A constant with a formula looks like another card.");
        Require(graph.Connections.Count(wire => wire.Source == card && wire.Target.Id == target.Id) == 1, "The wire of the constant is gone.");
        using (var row = Row(graph, card, "value"))
        {
            Require((row.X, row.Y, row.Z) == ("=time * 2", "2.0", "3.0"), $"Its boxes are '{row.X}', '{row.Y}', '{row.Z}'.");
            row.TypeFormula(-1, "vector3(1, 2, 3) * time", 23);
        }
        card = Card(graph, id);
        Require(card.BaseDefinition.Kind.Value == "NamedRerouteDeclaration" && !card.IsNamedReroute && card.InlineParameters.Count == 1, "A formula of the whole constant is no value with a name.");
        FormulaClock.Set(2);
        using (var row = Row(graph, card, "value"))
        {
            Require(row.IsWholeFormula, "The whole formula is not shown.");
            row.FormulaCommand.Execute(null);
        }
        card = Card(graph, id);
        using (var row = Row(graph, card, "value"))
            Require(card.BaseDefinition.Kind.Value == "FloatX3" && card.ConstantKind is null && (row.X, row.Y, row.Z) == ("2.0", "4.0", "6.0") && graph.Connections.Count == 1, "Back to numbers does not give the constant with the value now.");
        // Saved and read again it is the same card.
        using (var row = Row(graph, card, "value")) row.Y = "=time";
        var saved = Converter.Language.EffectPrinter.Print(graph.CreateSnapshot());
        var again = Converter.Language.EffectReader.Read(saved);
        Require(again.Graph.Nodes.Single(node => node.Id == id).ConstantKind?.Value == "FloatX3", "The file does not say that the card is a constant.");
        var scalar = graph.CreateNode(new("Float"));
        using (var row = Row(graph, scalar, "value")) row.ValueText = "=vector3(time, 0, 0)";
        Require(Card(graph, scalar.Id).ConstantKind is null, "A Scalar took a Vector3.");
    }

    private static void ReadsAnotherCard()
    {
        var (graph, clamp) = New("Clamp");
        clamp.Name = "limits";
        var other = graph.CreateNode(new("Clamp"));
        using var source = Row(graph, clamp, "c");
        source.ValueText = "4";
        using var row = Row(graph, other, "a");
        row.ValueText = "=limits.c * 2";
        Require(row.FormulaText == "limits.max * 2", $"The text is '{row.FormulaText}': {row.FormulaMistake}");
        using var watch = row.WatchFormula();
        Settle();
        Require(row.FormulaResult is [8], "limits.c is not read.");
        source.ValueText = "5";
        Settle();
        Require(row.FormulaResult is [10] && row.FormulaText == "limits.max * 2", "The formula does not follow the number of the other card.");
        Require(graph.ExpressionInputWires.Count == 0, "There is a line from a card without an output for it.");
        graph.History.Undo();
        Settle();
        Require(row.FormulaResult is [8], "An undo of the other card is not one here.");
        row.TypeFormula(-1, "limits + limits.c", 17);
        row.EndTyping();
        Require(graph.ExpressionInputWires.Count == 1, "There is no line from the output that the formula reads.");
        var read = Converter.Language.EffectReader.Read(Converter.Language.EffectPrinter.Print(graph.CreateSnapshot()));
        Require(read.Graph.Nodes.Any(node => node.ReadsParameter == new ParameterReference(clamp.Id, "c")), "The file does not say which number is read.");
    }

    /// <summary>Every type of a value that can be read has its constant, and the constant takes the value of the other card.</summary>
    private static void ReadsEveryType()
    {
        foreach (var (type, kind, number) in new[] { ("float", "Float", "2.5"), ("int", "Int32", "3"), ("bool", "Bool", "true"), ("vector2", "FloatX2", "[1,2]"), ("vector3", "FloatX3", "[1,2,3]"),
                     ("vector4", "FloatX4", "[1,2,3,4]"), ("color", "Color", "[0.2,0.4,2,0.5]") })
        {
            var constant = Converter.Language.ParameterReads.Constant(type);
            Require(constant?.TypeName == kind && constant.Parameters is [{ Id: "value" } own] && own.Type == type, $"A value of the type {type} has no constant.");
            var source = new GraphNodeSnapshot(Guid.NewGuid(), constant!.Kind, "source", 0, 0, constant.PortType, constant.PortCategory,
                Parameters: [new("value", type, System.Text.Json.JsonDocument.Parse(number).RootElement)]);
            var read = Converter.Language.ParameterReads.Make(source, constant.Parameters[0], Guid.NewGuid(), "read");
            Require(read.Kind == constant.Kind && read.Parameters!.Single().Value.GetRawText() == number && read.ReadsParameter == new ParameterReference(source.Id, "value"), $"A {type} is not read.");
            Require(Converter.Language.ParameterReads.Follow(read, new Dictionary<Guid, GraphNodeSnapshot> { [source.Id] = source }) == read, $"A {type} loses its mark.");
        }
        Require(Converter.Language.ParameterReads.Constant("string") is null, "A text is no value of a calculation.");
    }

    private static void Mistakes()
    {
        var (graph, node) = New("Clamp");
        using var row = Row(graph, node, "a");
        row.ValueText = "=time * 2";
        row.TypeFormula(-1, "time * ", 7);
        Require(row.HasFormulaMistake && row.FormulaText == "time * " && graph.GetExpressionText(node, "a") == "time() * 2", "A mistake is not shown, or stops the last good formula.");
        Require(row.FormulaMistake.Contains("last good formula", StringComparison.Ordinal), row.FormulaMistake);
        row.EndTyping();
        Require(row.FormulaText == "time *", "The text with the mistake is gone when the field is left.");
        row.TypeFormula(-1, "tmie * 2", 8);
        Require(row.FormulaMistake.Contains("time", StringComparison.Ordinal), $"No near word: {row.FormulaMistake}");
        row.TypeFormula(-1, "time * 3", 8);
        Require(!row.HasFormulaMistake && graph.GetExpressionText(node, "a") == "time() * 3", "The repaired text is not taken.");
        row.TypeFormula(-1, "vector3(1, time, 0)", 19);
        Require(row.HasFormulaMistake, "A Scalar takes a Vector3.");
        row.EndTyping();
        row.FormulaCommand.Execute(null);
        Require(!row.IsFormula && !row.HasFormulaMistake, "fx does not leave a formula with a mistake.");
    }

    private static void TypingIsOneStep()
    {
        var (graph, node) = New("Clamp");
        using var row = Row(graph, node, "a");
        var before = graph.History.CurrentNodeId;
        row.FormulaCommand.Execute(null);
        foreach (var text in new[] { "time", "time *", "time * 2", "time * 25", "sin(time * 25)" }) row.TypeFormula(-1, text, text.Length);
        row.EndTyping();
        graph.History.Undo();
        Require(graph.History.CurrentNodeId == before && graph.Nodes.Count == 1, "One text is more than one undo.");
        graph.History.Redo();
        Require(row.FormulaText == "sin(time * 25)", "Redo gives another text.");
        row.TypeFormula(-1, "time", 4);
        row.EndTyping();
        graph.History.Undo();
        Require(row.FormulaText == "sin(time * 25)", "Two visits of the field are one undo.");
    }

    private static void Expanded()
    {
        var (graph, node) = New("Clamp");
        using var row = Row(graph, node, "a");
        row.ValueText = "=time * 2 + 1";
        var wires = graph.Connections.Count;
        row.ExpandFormulaCommand.Execute(null);
        Require(graph.Nodes.Count == 4 && graph.Nodes.All(item => !item.IsExpressionNode) && graph.Connections.Count == wires && !row.IsFormula && row.HasConnection, "The formula is not made of ordinary cards.");
        Require(graph.Nodes.Where(item => item != Card(graph, node.Id)).All(item => item.X < node.X), "The new cards are not before the one that had the formula.");
    }

    private static void Words()
    {
        var (graph, node) = New("Clamp");
        node.Name = "limits";
        var other = graph.CreateNode(new("Clamp"));
        var words = new FormulaCompletion(graph, other, "Float");
        CompletionEntry[] At(string text, bool asked = false) => [.. words.Offer(text, text.Length, asked)?.Entries ?? []];
        Require(At("ti")[0].Label == "time" && At("ti")[0].CaretBack == 0, "'ti' does not offer time first.");
        Require(At("cla").Any(entry => entry is { Label: "clamp", Insert: "clamp()", CaretBack: 1 }), "There is no clamp.");
        Require(At("lim").Any(entry => entry.Label == "limits"), "The name of another card is missing.");
        Require(At("cla").All(entry => entry.Label.Contains("cla", StringComparison.OrdinalIgnoreCase)), "'cla' offers a word without these letters.");
        if (Environment.GetEnvironmentVariable("DUMP_HELP") is { } dump)
        {
            var lines = new List<string>();
            foreach (var language in new[] { "ja", "en" })
            {
                Speak(language);
                foreach (var letter in "abcdefghijklmnopqrstuvwxyz")
                    foreach (var entry in new FormulaCompletion(graph, other, "Float").Offer(letter.ToString(), 1, true)?.Entries ?? [])
                        if (entry.Label[0] == letter) lines.Add($"{language}\t{entry.Label}\t{EffectCallsKind(entry.Label)}\t{entry.About}\t{entry.Help.Replace("\n", " ")}");
            }
            File.WriteAllLines(dump, lines);
            Speak("en");
        }
        Require(At("limits.").Select(entry => entry.Label).Intersect(["value", "a", "min", "max"]).Count() == 4, "The values of another card are missing.");
        Require(At("").Length == 0 && At("", asked: true).Length > 20, "An empty field has a list, or Ctrl+Space none.");
        Require(At("2.").Length == 0 && At("12").Length == 0, "A number has a list.");
        Require(At("time * clamp(1, ti").Any(entry => entry.Label == "time"), "There is no list in the brackets of a call.");
        var list = At("vector");
        Require(list.First(entry => entry.Label == "vector3") is { Fits: false }, "A Vector3 fits a Scalar.");
        var call = words.Hint("clamp(time, ", 12)!;
        Require(call.Name == "clamp" && call.Current == 1 && call.Arguments.Count == 3 && call.Arguments[2] is { Name: "max", Default: "1" }, $"The arguments of clamp: {call}");
        Require(words.Hint("clamp(sin(time), max: 2", 23) is { Current: 2 } && words.Hint("clamp(sin(time), c: 2", 21) is { Current: 2 }, "A named argument is not found.");
        Require(words.Hint("clamp(1, 2)", 11) is null, "Behind the bracket there is still a call.");
        // Every word that is offered is one that the formula takes.
        var offered = new List<string>();
        foreach (var letter in "abcdefghijklmnopqrstuvwxyz") offered.AddRange(At(letter.ToString()).Select(entry => entry.Insert));
        foreach (var word in offered.Distinct().Where(word => word != "limits" && !word.EndsWith(')')))
            Require(graph.CheckFormula(other, other.Definition.Parameters[0], word)?.Message.StartsWith("There is no", StringComparison.Ordinal) != true, $"'{word}' is offered, but nobody knows it.");
        foreach (var next in new[] { "ja", "en" })
        {
            Speak(next);
            Require(new FormulaCompletion(graph, other, "Float").Offer("cla", 3, false)!.Entries.All(entry => entry.About.Length > 0), $"{next}: a function has no name.");
        }
    }

    private static string EffectCallsKind(string call) => LiberaFx.Converter.Language.EffectCalls.Find(call)?.Kind.Value ?? "";

    private static void Messages()
    {
        var (graph, node) = New("Clamp");
        graph.CreateNode(new("Clamp")).Name = "other";
        var value = node.Definition.Parameters[0];
        Speak("ja");
        foreach (var text in new[] { "a +", "(1", "foo(1)", "foo", "clamp(1, 2, 3, 4)", "clamp(z: 1)", "other.zz", "1 2", "vector3(time, 0, 0)", "#", "clamp(1, a: 2)", "clamp(a: time, 1)", "'x'", "clamp(time, a: time)", "@", "1e999", "sin(" + new string('(', 200) })
        {
            var error = graph.CheckFormula(node, value, text);
            Require(error is not null, $"'{text}' is no mistake.");
            var said = FormulaMessages.Of(error!);
            Require(said.Any(letter => letter > 0x3000), $"'{text}' is not said in Japanese: {error!.Message}");
        }
        // A value of the wrong type is told as the part of the formula that it is, and not by the name of a hidden node.
        foreach (var (text, part) in new[] { ("sin(vector3(time, 2, 3))", "vector3(time, 2, 3)"), ("1 + sin(curlNoise(position: vector3(1, 2, 3)))", "curlNoise(position: vector3(1, 2, 3))"), ("sin(place)", "place"), ("sin(place.value)", "place.value") })
        {
            if (graph.Nodes.All(item => item.Name != "place")) graph.CreateNode(new("FloatX3")).Name = "place";
            var said = FormulaMessages.Of(graph.CheckFormula(node, value, text)!);
            Require(said.Contains(part, StringComparison.Ordinal) && !System.Text.RegularExpressions.Regex.IsMatch(said, @"\bv[0-9]"), $"'{text}': {said}");
        }
        Speak("en");
    }

    internal static void Settle()
    {
        for (var pass = 0; pass < 40; pass++)
        {
            Dispatcher.UIThread.RunJobs();
            Thread.Sleep(5);
        }
        Dispatcher.UIThread.RunJobs();
    }

    private static void Values()
    {
        FormulaClock.Set(1.5);
        var (graph, node) = New("Clamp");
        using var row = Row(graph, node, "a");
        row.ValueText = "=time * 2";
        using (row.WatchFormula())
        {
            Settle();
            Require(row.FormulaResult is [3] && row.FormulaNow == "Now 3.00", $"The value now is '{row.FormulaNow}'.");
            FormulaClock.Set(2);
            Require(row.FormulaResult is [4], "The value does not follow the timeline.");
            var curve = row.FormulaCurve(5)!;
            Require(curve.Start == 1 && curve.End == 5 && curve.Range(0) is (2, 10), $"The curve is {curve.Range(0)}.");
        }
        Require(row.FormulaResult is null, "Nobody looks, and the value is still calculated.");
        // A colour may be brighter than 1.
        var ramp = graph.CreateNode(new("Vector4ToColor"));
        ramp.Name = "bright";
        using var watch = row.WatchFormula();
        row.TypeFormula(-1, "time * 1000", 11);
        Settle();
        Require(row.FormulaNow == "Now 2000", row.FormulaNow);
    }

    // ---- The fields themselves, in a window

    internal static void WithInspector(double width, double height, Action<Window, NodePropertiesView, GraphWorkspaceViewModel> look)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        using var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
        var view = new NodePropertiesView { DataContext = pane };
        var window = new Window { Width = width, Height = height, Content = view };
        window.Show();
        try { Pump(window); look(window, view, graph); }
        finally { window.Close(); }
    }

    internal static void Pump(Window window)
    {
        for (var pass = 0; pass < 5; pass++)
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
        }
    }

    internal static ParameterRow RowOf(Control view, string id) => view.GetVisualDescendants().OfType<ParameterRow>().First(item => item.DataContext is NodeParameterEditorViewModel row && row.Id == id);
    internal static T Part<T>(Control row, string name) where T : Control => row.GetVisualDescendants().OfType<T>().First(item => item.Name == name);
    internal static TextBox[] Boxes(ParameterRow row) => [.. row.GetVisualDescendants().OfType<TextBox>().Where(box => box.IsEffectivelyVisible)];

    internal static void Type(TextBox box, string text)
    {
        foreach (var letter in text) box.RaiseEvent(new TextInputEventArgs { RoutedEvent = InputElement.TextInputEvent, Text = letter.ToString() });
        Dispatcher.UIThread.RunJobs();
    }

    internal static void Press(Control box, Key key, KeyModifiers modifiers = KeyModifiers.None) => box.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = key, KeyModifiers = modifiers });

    private static void Fields() => WithInspector(420, 700, (window, view, graph) =>
    {
        var node = graph.CreateNode(new("Clamp"));
        graph.SelectNode(node);
        Pump(window);
        var row = RowOf(view, "a");
        var button = Part<Button>(row, "FormulaButton");
        Require(row.GetVisualDescendants().OfType<Button>().Count(item => item.Name == "FormulaButton") == 1 && button.Opacity > .9 && button.IsHitTestVisible, "The fx button is not seen at rest, or there is not one.");
        var rest = ((ISolidColorBrush)button.Foreground!).Color;
        row.Classes.Set("selected", true);
        Pump(window);
        Require(((ISolidColorBrush)button.Foreground!).Color != rest, "A selected row does not show its fx button more clearly.");
        row.Classes.Set("selected", false);
        // fx, then a text.
        button.Command!.Execute(null);
        Pump(window);
        var box = Boxes(row).Single(item => item.Name == "FormulaBox");
        Require(box.IsFocused && box.CaretIndex == box.Text!.Length && button.Classes.Contains("pressed"), "fx does not put the caret into the field.");
        box.SelectAll();
        Type(box, "ti");
        Pump(window);
        var popup = row.GetVisualDescendants().OfType<CompletionPopup>().FirstOrDefault(item => item.IsOpen) ?? row.GetLogicalPopups().First(item => item.IsOpen);
        Require(popup.Offer?.Entries[0].Label == "time", "The list does not open while somebody types.");
        Press(box, Key.Tab);
        Require(box.Text == "time" && box.IsFocused, $"Tab takes '{box.Text}'.");
        Type(box, " * cl");
        Pump(window);
        Press(box, Key.Escape);
        Require(!popup.IsOpen && box.IsFocused, "Esc does not close the list, or leaves the field.");
        Press(box, Key.Space, KeyModifiers.Control);
        Pump(window);
        Require(popup.IsOpen, "Ctrl+Space does not open the list.");
        Press(box, Key.Enter);
        Pump(window);
        Require(box.Text == "time * clamp()" && box.CaretIndex == box.Text.Length - 1, $"Enter takes '{box.Text}'.");
        Require(popup.IsOpen, "The arguments of the call are not shown.");
        Type(box, "2");
        Press(box, Key.Escape);
        Press(box, Key.Enter);
        Pump(window);
        Require(!box.IsFocused && graph.GetExpressionText(node, "a") == "time() * clamp(2)", $"Enter leaves '{graph.GetExpressionText(node, "a")}': {((NodeParameterEditorViewModel)row.DataContext!).FormulaMistake}");
        // "=" in the box of a number.
        var second = RowOf(view, "b");
        var number = Boxes(second).Single();
        number.Focus();
        number.SelectAll();
        Type(number, "=");
        Pump(window);
        var field = Boxes(second).Single();
        Require(field.Name == "FormulaBox" && field.IsFocused, "'=' does not make a field of the number.");
        Type(field, "time");
        window.FocusManager?.Focus(null);
        Pump(window);
        Require(graph.GetExpressionText(node, "b") == "time()", "The text behind '=' is not the formula.");
        // A constant is a new card after the edit, and the caret stays in its box.
        var constant = graph.CreateNode(new("FloatX3"));
        graph.SelectNode(constant);
        Pump(window);
        var x = Boxes(RowOf(view, "value"))[0];
        x.Focus();
        x.SelectAll();
        Type(x, "=time");
        Wait(window);
        x = Boxes(RowOf(view, "value"))[0];
        Require(x.IsFocused && x.Text == "=time", $"The caret is lost when the constant gets its formula: '{x.Text}'.");
        Type(x, "*2");
        Wait(window);
        window.FocusManager?.Focus(null);
        Pump(window);
        Require(Boxes(RowOf(view, "value"))[0].Text == "=time * 2", $"The box has '{Boxes(RowOf(view, "value"))[0].Text}'.");
    });

    private static IEnumerable<CompletionPopup> GetLogicalPopups(this Visual row) => row.GetVisualDescendants().OfType<Panel>().SelectMany(panel => panel.Children.OfType<CompletionPopup>());

    internal static void Wait(Window window)
    {
        for (var pass = 0; pass < 40; pass++)
        {
            Thread.Sleep(10);
            Pump(window);
        }
    }

    private static void Require(bool good, string problem)
    {
        if (!good) throw new InvalidOperationException(problem);
    }
}
