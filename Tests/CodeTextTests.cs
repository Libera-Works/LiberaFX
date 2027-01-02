using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

/// <summary>#612: the text of a Code node (docs/design/code-node.md): text to nodes and back, its ids and mistakes, how it is saved, and that it converts to what the same cards convert to.</summary>
internal static class CodeTextTests
{
    private const string Ember = """
        // How bright one ember is
        Age  : input Scalar = 0
        Life : input Scalar = 1   // seconds

        t       = clamp(Age / max(Life, 0.001))
        flicker = 0.8 + 0.2 * sin(Age * 40)
        fade    = t * 8 * (1 - t)

        output Brightness = clamp(fade * flicker)
        """;
    internal static readonly Guid Card = new("6d1f0a52-0b5c-4f0e-9d53-3b1c5d2f7a11");

    public static void Run()
    {
        TextToNodes();
        IdsStay();
        PinsStay();
        NamesThatAreRead();
        Mistakes();
        WordsOfTypes();
        Limits();
        NodesToText();
        GroupsOfTheSamples();
        Saved();
        DamagedFile();
        ChangedNodes();
        SameAsCards();
        DamagedTexts();
        TextsOfThePages();
        CodeSignTests.Run();
        Console.WriteLine("PASS: the text of a Code node, its nodes, its mistakes, its file and what it converts to.");
    }

    // What the documentation shows can be typed as it stands there; a line that is only an idea is named by "…".
    private static void TextsOfThePages()
    {
        foreach (var page in new[] { "code-node.md", "ja/code-node.md" })
        {
            var texts = File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "Docs", page)).ReplaceLineEndings("\n").Split("```text\n").Skip(1).Select(part => part[..part.IndexOf("```", StringComparison.Ordinal)]).ToArray();
            Require(texts.Length == 7, $"{page} has {texts.Length} texts.");
            foreach (var text in texts)
                if (!text.Contains("image.", StringComparison.Ordinal)) Good(text);
                else Require(CodeText.Read(text, Card, null, NodePlace.ProceduralMaterial).Problems is [], $"{page}: {text}");
        }
    }

    // ---- The text and its nodes

    private static CodeRead Good(string text, GraphSnapshot? before = null)
    {
        var read = CodeText.Read(text, Card, before);
        Require(read.Problems.Count == 0, $"'{text}' has mistakes: {string.Join("; ", read.Problems)}");
        return read;
    }

    private static GraphNodeSnapshot Node(CodeRead read, string name) => read.Graph.Nodes.Single(node => node.Name == name);
    private static string Kinds(GraphSnapshot graph) => string.Join(' ', graph.Nodes.Where(node => node.Kind != GraphNodeKind.Comment && node.Kind.Value is not ("Reroute" or "NamedRerouteDeclaration" or "NamedRerouteUsage"))
        .Select(node => node.Kind.Value).Order(StringComparer.Ordinal));

    private static void TextToNodes()
    {
        var read = Good(Ember);
        Require(read.Graph.Code == Ember.ReplaceLineEndings("\n"), "The text is not kept as it was written.");
        Require(Kinds(read.Graph) == "Add Clamp Clamp Divide GroupInputFloat GroupInputFloat GroupOutputFloat Max Multiply Multiply Multiply Multiply Multiply Sin Subtract", "Each calculation is a node of its own: " + Kinds(read.Graph));
        // The line is the last calculation; the others are part of what it reads, as in a formula of a field.
        var (t, flicker, output) = (Node(read, "t"), Node(read, "flicker"), Node(read, "Brightness"));
        Require(t.Kind.Value == "Clamp" && flicker.Kind.Value == "Add" && Node(read, "t#2").ExpressionOwner == new ExpressionOwner(t.Id, "a") && Node(read, "t#3").ExpressionOwner == new ExpressionOwner(t.Id, "a") &&
            Node(read, "flicker#2").ExpressionOwner == new ExpressionOwner(flicker.Id, "b") && read.Graph.Nodes.Where(node => node.Name.StartsWith("Brightness#", StringComparison.Ordinal)).All(node => node.ExpressionOwner?.NodeId == output.Id) &&
            read.Graph.Nodes.Where(node => !node.Name.Contains('#')).All(node => node.ExpressionOwner is null), "A calculation inside a line does not belong to it.");
        GraphValidator.Validate(read.Graph);
        Require(read.Places[t.Id] == new CodePlace(5, 11) && read.Places[Node(read, "t#2").Id] == new CodePlace(5, 23) && read.Places[flicker.Id].Line == 6 && read.Places.Count == read.Graph.Nodes.Count,
            $"A node has no place in the text: {read.Places[t.Id]} {read.Places[Node(read, "t#2").Id]}");
        var pins = GroupBoundarySchema.Effective(GraphNodeDefinition.Find(GraphNodeKind.GraphGroup)!, read.Graph);
        Require(pins.InputPorts!.Select(port => port.Name).SequenceEqual(["Age", "Life"]) && pins.OutputPorts!.Single().Name == "Brightness", "The pins are not those of the text.");
        Require(Good("").Graph.Nodes.Count == 0 && Good("// only this").Graph.Nodes.Count == 0, "A text without a line has nodes.");
        Require(Good("output a = 3").Graph.Nodes.Count == 2 && Good("a = (1, 2, 3)\noutput b = a").Graph.Nodes.Single(node => node.Name == "b").PortType == "FloatX3", "An output does not take a number or its type.");
        // Two lines with one calculation are two nodes, and so are two calls that are the same.
        Require(Kinds(Good("a : input Scalar\nb = a * 2\nc = a * 2\noutput d = sin(a) + sin(a)").Graph) == "Add GroupInputFloat GroupOutputFloat Multiply Multiply Sin Sin", "Two calculations became one.");
        Require(Good("a : input Scalar = 1 // 'x' // y\noutput b = a / 2 // half").Graph.Nodes.Count == 3, "A comment behind a line is read.");
    }

    private static void IdsStay()
    {
        var first = Good(Ember);
        var again = Good(Ember);
        Require(first.Graph.Nodes.Select(node => node.Id).SequenceEqual(again.Graph.Nodes.Select(node => node.Id)), "The same text gives other ids.");
        Require(!first.Graph.Nodes.Select(node => node.Id).Intersect(CodeText.Read(Ember, Guid.NewGuid()).Graph.Nodes.Select(node => node.Id)).Any(), "Two cards with one text have the same ids.");
        // A line that is changed, added or moved touches no other one.
        var changed = Good("extra = 3\n" + Ember.Replace("0.2 * sin(Age * 40)", "sin(Age) * cos(Age * 40) * 0.2", StringComparison.Ordinal), first.Graph);
        foreach (var node in first.Graph.Nodes.Where(node => !node.Name.StartsWith("flicker#", StringComparison.Ordinal))) Require(Node(changed, node.Name).Id == node.Id, $"{node.Name} has another id.");
        // An input or output that gets another name keeps its node, so the wire to the pin stays.
        var renamed = Good(Ember.Replace("Life", "Lifetime", StringComparison.Ordinal).Replace("Brightness", "Glow", StringComparison.Ordinal), first.Graph);
        Require(Node(renamed, "Lifetime").Id == Node(first, "Life").Id && Node(renamed, "Glow").Id == Node(first, "Brightness").Id, "A pin with another name lost its wire.");
        // The old name comes back for another input: it does not take the node away.
        var both = Good("Life : input Scalar = 1\n" + renamed.Graph.Code, renamed.Graph);
        Require(Node(both, "Lifetime").Id == Node(first, "Life").Id && Node(both, "Life").Id != Node(first, "Life").Id, "A new input took the node of another one.");
        // Another type, or two at once: nobody knows which is which.
        var typed = Good("Colour : input Vector3\noutput a = 1", Good("Age : input Scalar\noutput a = 1").Graph);
        var two = Good("c : input Scalar\nd : input Scalar\noutput o = c", Good("a : input Scalar\nb : input Scalar\noutput o = a").Graph);
        Require(Node(typed, "Colour").Id == CodeText.Id(Card, "Colour") && Node(two, "c").Id == CodeText.Id(Card, "c"), "An input took the node of one that it is not.");
    }

    /// <summary>While the text has a mistake, no pin goes: the wires around the card end at them. Also in the file, and only as long as the mistake is there.</summary>
    private static void PinsStay()
    {
        static string Pins(GraphSnapshot graph) => string.Join(' ', graph.Nodes.Where(node => GroupBoundarySchema.IsInput(node.Kind) || GroupBoundarySchema.IsOutput(node.Kind)).Select(node => node.Name));
        static Guid Id(GraphSnapshot graph, string name) => graph.Nodes.Single(node => node.Name == name).Id;
        var text = Ember.ReplaceLineEndings("\n");
        var good = Good(text);
        var pins = Pins(good.Graph);
        foreach (var (from, to) in new[]
                 {
                     ("Age  : input Scalar = 0", "Age  : inp"), ("Age  : input Scalar = 0", "Age"), ("Age  : input Scalar = 0", " : input Scalar = 0"), ("Age  : input Scalar = 0", ""), ("Age  : input Scalar = 0", "Age  : input Scal"), ("Age  : input Scalar = 0", "Age  : input Scalar = (1, 2)"), ("Age  : input Scalar = 0", "Age  : input Scalar = Life"),
                     ("output Brightness = clamp(fade * flicker)", "output Brig"), ("output Brightness = clamp(fade * flicker)", "output Brightness ="), ("output Brightness = clamp(fade * flicker)", "(")
                 })
        {
            var wrong = CodeText.Read(text.Replace(from, to, StringComparison.Ordinal), Card, good.Graph);
            Require(wrong.HasMistakes && Pins(wrong.Graph) == pins && pins.Split(' ').All(name => Id(wrong.Graph, name) == Id(good.Graph, name)), $"'{to}' in the place of '{from}' leaves the pins {Pins(wrong.Graph)}.");
            Require(wrong.Problems.Count == CodeText.Read(wrong.Graph.Code!, Card).Problems.Count, $"'{to}': a pin that is kept changes the mistakes: {string.Join("; ", wrong.Problems)}");
            Require(Good(text, wrong.Graph).Graph is var back && back.Nodes.Select(node => node.Id).SequenceEqual(good.Graph.Nodes.Select(node => node.Id)), "A text that is repaired is not the one before.");
            // In the file, with its wires.
            var read = EffectReader.Read(Fountain(false, Code(text))).Graph;
            var card = Embers(read);
            var broken = With(read, node => node with { ChildGraph = CodeText.Read(text.Replace(from, to, StringComparison.Ordinal), card.Id, node.ChildGraph).Graph });
            var file = EffectPrinter.Print(broken);
            var opened = EffectReader.ReadToOpen(EffectFile.Read(file.Write()));
            Require(GraphSnapshot.ContentEquals(opened.Graph, broken), $"'{to}' in the place of '{from}': the file gives another effect: {file.Write()}");
            // Somebody who repairs it there is done with the pins that were kept.
            var own = file.Graphs[Path_];
            own.Code.Clear();
            own.Code.AddRange(text.Split('\n'));
            Require(GraphSnapshot.ContentEquals(EffectReader.Read(file).Graph, read), $"'{to}' in the place of '{from}': the file that was repaired is another effect.");
        }
        // Without a mistake a line that goes takes its pin with it.
        Require(Pins(Good("a : input Scalar\noutput o = a", Good("a : input Scalar\nb : input Scalar\noutput o = a").Graph).Graph) == "a o", "A pin stays although its line is gone.");
    }

    private static void NamesThatAreRead()
    {
        Require(Kinds(Good("output a = time * 2").Graph) == "GroupOutputFloat Multiply Time" && Node(Good("now = time"), "now").Kind.Value == "Time", "time is not time().");
        Require(Kinds(Good("time : input Scalar\noutput a = time * 2").Graph) == "GroupInputFloat GroupOutputFloat Multiply", "The name of a line goes before a call.");
        var values = Good("held = clamp(time, min: 0.25, max: 2)\nlow = held.min\noutput a = held.max * held");
        Require(Node(values, "low").ReadsParameter is { ParameterId: "b" } && values.Graph.Nodes.Count(node => node.ReadsParameter is { ParameterId: "c" }) == 1, "The value of another line is not read.");

        // A name can be read above the line that has it.
        Require(Good("output a = b + 1\nb = 2 * c\nc : input Scalar").Graph.Nodes.Count == 4, "The order of the lines counts.");
        Require(Good("`my value` : input Scalar\noutput `my result` = `my value` * 2").Graph.Nodes.Count == 3, "A name with a space is not read.");
    }

    // ---- Mistakes

    private static readonly List<string> Other = [];
    private static void Wrong(string text, params (int Line, int Column, string Says)[] expected)
    {
        var read = CodeText.Read(text, Card);
        var found = read.Problems.Where(problem => problem.Kind != EffectProblemKind.Note).ToArray();
        if (!(found.Length == expected.Length && found.Zip(expected).All(pair => pair.First.Line == pair.Second.Line && pair.First.Column == pair.Second.Column && pair.First.Message.Contains(pair.Second.Says, StringComparison.Ordinal))))
            Other.Add($"'{text}' says:\n  {string.Join("\n  ", found.Select(problem => problem.ToString()))}");
        Require(read.HasMistakes && read.Graph.Code == text, "A wrong text is not kept.");
    }

    // No type is a kept word: it is one only with a constant directly behind it. A minus is none.
    private static void WordsOfTypes()
    {
        Require(Words.Types.Count == 8, "There is another word of a type.");
        foreach (var word in Words.Types)
        {
            var read = Good($"{word} : input Scalar = 2\na = {word} - 1\nb = {word}-1\nc = {word} -1\nd = {word} * 2\ne = sin({word})\nf = clamp({word}, min: scalar (-1), max: scalar 3)\ng = {word}\noutput h = a + b + c + d + e + f + g");
            var source = CodeText.Id(Card, word);
            foreach (var name in new[] { "a", "b", "c", "d", "e", "f" })
                Require(read.Graph.Connections.Any(wire => wire.SourceNodeId == source && wire.TargetNodeId == CodeText.Id(Card, name)), $"The line {name} does not read {word}.");
            Require(Node(read, "a").Kind == Node(read, "b").Kind && Node(read, "a").Kind == Node(read, "c").Kind && Node(read, "a").Kind.Value.StartsWith("Subtract", StringComparison.Ordinal), $"A minus behind {word} is no calculation everywhere.");
            // From the cards to a text, and the cards of that text again.
            var written = CodeText.Write(read.Graph with { Code = null }).Text;
            Require(written is not null && !written.Contains('`') && Kinds(Good(written).Graph) == Kinds(read.Graph) && CodeText.Write(Good(written).Graph with { Code = null }).Text == written, $"{word} comes back as:\n{written}");

            Good($"output {word} = 1");
            Good($"a = sum 3 {{\n  {word} = index * 2\n  {word} - 1\n}}\noutput b = a");
            Wrong($"a = {word} -1", (1, 5, $"There is no line '{word}'. For a "));
        }
        Wrong("a = scalar -1", (1, 5, "There is no line 'scalar'. For a number write scalar (-1)."));
        // vector3(…) is a call here, as every name before a bracket.
        Good("vector3 = vector3(1, 2, 3)\na = lengthVector3(vector3 (1, 2, 3)) + lengthVector3(vector3)\noutput b = a");
        Require(Other.Count == 0, string.Join('\n', Other));
    }

    private static void Mistakes()
    {
        Wrong("a : input Scalar\nblue = a * (2 + \nc = clmp(a)\noutput d = c + bleu", (2, 17, "A value is missing"), (3, 5, "Did you mean clamp?"), (4, 16, "There is no line 'bleu'. Did you mean blue?"));
        Wrong("let a = 3", (1, 1, "'let' is not needed"));
        Wrong("a = 3\n  a = 4", (2, 3, "is taken by line 1"));
        Wrong("clamp(3)", (1, 1, "no line of a Code node"));
        Wrong("on start {", (1, 1, "no Signals"));
        Wrong("a : capture Scalar", (1, 5, "no 'capture'"));
        Wrong("a = graph.what(1)", (1, 5, "There is no call"));
        Wrong("a = b + 1\nb = sin(c)\nc = a * 2", (3, 5, "need each other's values"));
        Wrong("a = 1 + a * 2", (1, 9, "its own value"));
        Wrong("a = group(1)", (1, 5, "graph inside"));
        Wrong("a = curve(1)", (1, 5, "A curve cannot stand"));
        Wrong("a = (1, 2, 3)\noutput b = sin(a * 2)", (2, 16, "'a * 2' gives"));
        Wrong("a = clamp(1, wrong: 2)", (1, 14, "has no wrong"));
        Wrong("a = clamp(time)\noutput b = a.value2", (2, 12, "has no output"));
        Wrong("a = clamp(time)\nb = a.value + sin(a.a)", (2, 19, "has no number"));
        Wrong("`a#1` = 3", (1, 1, "has no #"));
        Wrong("a = 'text", (1, 5, "closing"));
        Wrong("a = 3 ^ 2", (1, 7, "does not belong"));
        Wrong("a = clamp(1, @)", (1, 14, "A curve or a table"));
        Require(Other.Count == 0, string.Join('\n', Other));
        // The pins stay when only a value is wrong, so the wires around the card do too.
        var read = CodeText.Read("Age : input Scalar = oops\noutput Out = Age * (", Card);
        Require(read.Problems.Count == 2 && GroupBoundarySchema.Effective(GraphNodeDefinition.Find(GraphNodeKind.GraphGroup)!, read.Graph) is { InputPorts: [{ Name: "Age" }], OutputPorts: [{ Name: "Out" }] }, "A pin goes when its value is wrong.");
        Require(Node(read, "Age").Id == CodeText.Id(Card, "Age") && Node(read, "Out").Id == CodeText.Id(Card, "Out"), "A pin with a wrong value has another id.");
        // What a place does not have is a mistake of the line that calls it.
        var place = CodeText.Read("output a = particle.read().age", Card, null, NodePlace.Effect);
        Require(place.Problems is [{ Line: 1, Column: 12 }], "A node in the wrong place: " + string.Join("; ", place.Problems));
    }

    private static void Limits()
    {
        var most = string.Join('\n', Enumerable.Range(0, CodeText.MaxLines).Select(index => $"a{index} = {index}"));
        Good(most);
        Require(CodeText.Read(most + "\nmore = 1\nanother = 2", Card).Problems is [{ Line: CodeText.MaxLines + 1 }], "There is no most of lines.");
        var sum = string.Join(" + ", Enumerable.Repeat("a", 1000));
        var read = Good("a : input Scalar\noutput b = " + sum);
        Require(read.Graph.Nodes.Count == 1001, "A long sum has another number of nodes.");
        Require(CodeText.Write(read.Graph).Text!.EndsWith(sum, StringComparison.Ordinal), "A long sum is not written.");
        Require(CodeText.Read("a : input Scalar\nb = " + sum + "\nc = " + sum, Card).Problems is [{ Line: 3 } many] && many.Message.Contains("calculations", StringComparison.Ordinal), "There is no most of calculations.");
        Require(CodeText.Read("a = " + new string('1', CodeText.MaxLetters), Card).Problems is [{ Line: 1, Column: CodeText.MaxLetters + 1 }], "There is no most of letters.");
        Require(CodeText.Read("a = " + new string('(', 200) + "1" + new string(')', 200), Card).Problems is [{ Line: 1 }], "There is no most of brackets.");
    }

    // ---- Nodes to text

    private static void NodesToText()
    {
        foreach (var text in new[] { Ember, "output a = -time * (2 - (3 - time))", "a : input Vector3 = (1, 2, 3)\nb = breakVector3(a).y\nc = b\noutput d = clamp(c, max: 3)", "a = clamp(time, min: 0.5)\noutput b = a.min + 1", "output a = 3" })
        {
            if (CodeText.Read(text, Card).HasMistakes) throw new InvalidOperationException($"'{text}': {CodeText.Read(text, Card).Problems[0]}");
            var graph = Good(text).Graph;
            var written = CodeText.Write(graph).Text ?? throw new InvalidOperationException($"'{text}' is not written.");
            var again = Good(written).Graph;
            // Also the ids: a calculation inside a line has the same number again.
            Require(again.Nodes.OrderBy(node => node.Id).Select(Bare).SequenceEqual(graph.Nodes.OrderBy(node => node.Id).Select(Bare)) && again.Connections.ToHashSet().SetEquals(graph.Connections), $"'{text}' is written as '{written}', which is something else.");
            Require(CodeText.Write(again).Text == written, $"'{written}' is written in another way the second time.");
        }
        Require(CodeText.Write(Good(Ember).Graph).Text!.Contains("t = clamp(Age / max(Life, 0.001))\nflicker = 0.8 + 0.2 * sin(Age * 40)\nfade = t * 8 * (1 - t)\n", StringComparison.Ordinal), "The lines are not those of the author.");
        // Cards: one with a name of its own is a line, one without stands in the line that reads it.
        GraphNodeSnapshot Make(string kind, string? name, params NodeParameterSnapshot[] values) => GraphNodeDefinition.Find(new GraphNodeKind(kind)) is { } definition
            ? new(Guid.NewGuid(), definition.Kind, name ?? definition.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters: values) : throw new InvalidOperationException(kind);
        GraphNodeSnapshot input = Make("GroupInputFloat", "Speed"), sine = Make("Sin", null), wave = Make("Cos", "Slow wave"), sum = Make("Max", null), output = Make("GroupOutputFloat", "Out");
        var wires = new GraphConnectionSnapshot[] { new(input.Id, sine.Id, "a", null), new(input.Id, wave.Id, "a", null), new(sine.Id, sum.Id, "a", "value"), new(wave.Id, sum.Id, "b", "value"), new(sum.Id, output.Id, null, "value") };
        var cards = CodeText.Write(new([output, sum, sine, wave, input], wires));
        Require(cards.Text is { } said && said.Contains("slowWave = cos(Speed)", StringComparison.Ordinal) && said.Contains("output Out = max(sin(Speed), slowWave)", StringComparison.Ordinal), "The cards are written as: " + (cards.Text ?? string.Join("; ", cards.Refused)));
        var curve = Make("FloatFCurve", "Fade") with { Curve = new([new(Guid.NewGuid(), 0, 1, 0, 0, default)]) };
        Require(CodeText.Write(new([curve, input], [])) is { Text: null, Refused: [{ Node: var refused }] } && refused == curve.Id, "A curve is not refused.");
    }

    private static string Bare(GraphNodeSnapshot node) => System.Text.Json.JsonSerializer.Serialize(node with { X = 0, Y = 0 });

    private static void GroupsOfTheSamples()
    {
        var (written, refused, nodes) = (0, 0, 0);
        void Look(GraphSnapshot graph, string where)
        {
            foreach (var node in graph.Nodes)
            {
                if (node.ChildGraph is not { } child) continue;
                Look(child, where);
                if (node.Kind != GraphNodeKind.GraphGroup) continue;
                var text = CodeText.Write(child);
                if (text.Text is null)
                {
                    refused++;
                    continue;
                }
                var read = CodeText.Read(text.Text, node.Id, child); // a group of a picture has its words
                Require(read.Problems.Count == 0, $"{where}, '{node.Name}': {read.Problems.FirstOrDefault()}\n{text.Text}");
                Require(Kinds(read.Graph) == Kinds(EffectForm.Of(child)), $"{where}, '{node.Name}' has other nodes:\n{Kinds(EffectForm.Of(child))}\n{Kinds(read.Graph)}\n{text.Text}");
                written++;
                nodes += read.Graph.Nodes.Count;
            }
        }
        foreach (var path in Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj").Order(StringComparer.Ordinal))
            Look(EffectReader.Read(EffectFile.Read(System.IO.File.ReadAllBytes(path))).Graph, Path.GetFileName(path));
        Require(written > 100, $"Only {written} groups of the samples were written.");
        Console.WriteLine($"Groups of the samples as text and back: {written} with {nodes} nodes; {refused} have something that no text can say.");
    }

    // ---- The file

    private const string Update = "Fountain/update", Path_ = Update + "/embers";

    /// <summary>The fountain with a group in its Update that says how bright a particle is.</summary>
    internal static EffectFile Fountain(bool gpu, EffectGraphText inside)
    {
        var file = EffectFile.Read(System.IO.File.ReadAllBytes(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "CpuFountain.lfxproj")));
        file.History = null;
        var main = file.Graphs[EffectFile.Main].Code;
        if (gpu) main[main.FindIndex(line => line.StartsWith("Fountain = ", StringComparison.Ordinal))] = main.First(line => line.StartsWith("Fountain = ", StringComparison.Ordinal)).Replace("particles(", "particles(runsOn: .Gpu, ", StringComparison.Ordinal);
        var update = file.Graphs[Update].Code;
        update[update.FindIndex(line => line.StartsWith("tintAndOpacity = ", StringComparison.Ordinal))] = "tintAndOpacity = vector4(embers.Brightness, 1.1, 2.4, fadeOutCurve)";
        update.Add("embers = group(Age: particleAttributes.age, Life: particleAttributes.life)");
        file.Graphs.Add(Path_, inside);
        return file;
    }

    internal static EffectGraphText Code(string text) => new() { Code = [.. text.ReplaceLineEndings("\n").Split('\n')], Settings = new() { ["view"] = "code" } };
    private static GraphNodeSnapshot Embers(GraphSnapshot graph) => graph.Nodes.Single(node => node.Name == "Fountain").ChildGraph!.Nodes.Single(node => node.Kind.Value == "CpuParticleUpdate" || node.Name.Contains("Update", StringComparison.OrdinalIgnoreCase))
        .ChildGraph!.Nodes.Single(node => node.Name == "embers");
    internal static GraphSnapshot With(GraphSnapshot graph, Func<GraphNodeSnapshot, GraphNodeSnapshot> change) => graph with
        { Nodes = [.. graph.Nodes.Select(node => node.Name == "embers" ? change(node) : node.ChildGraph is { } child ? node with { ChildGraph = With(child, change) } : node)] };

    private static void Saved()
    {
        var read = EffectReader.Read(Fountain(false, Code(Ember)));
        Require(read.Problems.Count == 0, "Not read: " + string.Join("; ", read.Problems));
        var card = Embers(read.Graph);
        Require(card.ChildGraph!.Code == Ember.ReplaceLineEndings("\n") && card.ChildGraph.Nodes.Select(node => node.Id).SequenceEqual(CodeText.Read(Ember, card.Id).Graph.Nodes.Select(node => node.Id)), "The text of the file gives other nodes than the text alone.");
        var file = EffectPrinter.Print(read.Graph);
        var text = file.Graphs[Path_];
        Require(text.Code.SequenceEqual(Ember.ReplaceLineEndings("\n").Split('\n')) && (string?)text.Settings["view"] == "code" && text.Settings.Count == 1 && text.Layout.Count + text.Ids.Count + text.Data.Count + text.Comments.Count == 0,
            "The text is not saved as it was written: " + file.Write());
        Require(file.Graphs[Update].Code.Contains("embers = group(Age: particleAttributes.age, Life: particleAttributes.life)"), "The card is written in another way.");
        var again = EffectReader.Read(EffectFile.Read(file.Write()));
        Require(GraphSnapshot.ContentEquals(again.Graph, read.Graph) && EffectPrinter.Print(again.Graph).Write() == file.Write(), "The file gives another effect.");
        // The card gets another name, or is copied: its nodes stay, with their ids in the file where they do not follow from the card.
        var copy = With(read.Graph, node => node with { Name = "Sparks" });
        Require(GraphSnapshot.ContentEquals(EffectReader.Read(EffectFile.Read(EffectPrinter.Print(copy).Write())).Graph, copy), "Another name of the card changes its nodes.");
        var other = CodeText.Read(Ember, Card).Graph;
        var module = new GroupAsset(1, Guid.NewGuid(), "Ember", 1, false, other);
        var saved = ProjectDocumentWriter.Module(module);
        using var stream = new MemoryStream(saved);
        Require(GraphSnapshot.ContentEquals(GroupAssetLibrary.ReadAsset(stream).Graph, other), "A module loses its text.");
        // The history has whole graphs, as JSON.
        var json = System.Text.Json.JsonSerializer.Serialize(other);
        Require(json.Contains("\"Code\"", StringComparison.Ordinal) && System.Text.Json.JsonSerializer.Deserialize<GraphSnapshot>(json)!.Code == other.Code && !System.Text.Json.JsonSerializer.Serialize(other with { Code = null }).Contains("\"Code\"", StringComparison.Ordinal),
            "The history loses the text, or every graph has one.");
        Require(!GraphSnapshot.ContentEquals(other, other with { Code = other.Code + " " }) && GraphSnapshot.SameModule(other, other with { Code = other.Code + "\n// more" }), "Another text is no change, or a comment makes another module.");
    }

    private static void DamagedFile()
    {
        var text = Ember.Replace("max(Life, 0.001)", "mox(Life, 0.001)", StringComparison.Ordinal).Replace("clamp(fade * flicker)", "clamp(fade * )", StringComparison.Ordinal);
        var read = EffectReader.ReadToOpen(Fountain(false, Code(text)));
        Require(read.Problems.Select(problem => (problem.Graph, problem.Line)).SequenceEqual([(Path_, 5), (Path_, 9)]) && read.HasClosedLines, "The mistakes of a file: " + string.Join("; ", read.Problems));
        var card = Embers(read.Graph);
        Require(card.ChildGraph!.Code == text.ReplaceLineEndings("\n") && read.Graph.Nodes.Count > 0, "The file does not open with its text.");
        var file = EffectPrinter.Print(read.Graph);
        Require(file.Graphs[Path_].Code.SequenceEqual(text.ReplaceLineEndings("\n").Split('\n')) && file.Graphs[Update].Code.Any(line => line.Contains("vector4(embers,", StringComparison.Ordinal)), "Saving loses a wrong text or a wire: " + file.Write());
        Require(EffectPrinter.Print(EffectReader.ReadToOpen(EffectFile.Read(file.Write())).Graph).Write() == file.Write(), "A wrong text changes each time that it is saved.");
        try { Compile(read.Graph); }
        catch (InvalidDataException error) { Require(error.Message.Contains("line", StringComparison.OrdinalIgnoreCase), "The export says nothing about the line: " + error.Message); text = ""; }
        Require(text.Length == 0, "A wrong text is exported.");
        // Only a Graph Group can be a text.
        var wrong = Fountain(false, Code(Ember));
        wrong.Graphs[Update].Settings["view"] = "code";
        Require(EffectReader.Read(wrong).Problems.Any(problem => problem.Graph == Update && problem.Message.Contains("Only a Graph Group", StringComparison.Ordinal)), "An Update is read as a text.");
    }

    /// <summary>Somebody changes a node and not the text, as an earlier step of the editor can: the node is saved, and the group is an ordinary one.</summary>
    private static void ChangedNodes()
    {
        var graph = With(EffectReader.Read(Fountain(false, Code(Ember))).Graph, node => node with
        {
            ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph!.Nodes.Select(inner => inner.Name == "fade#2" ? inner with { Parameters = [.. inner.Parameters!.Select(item => item with { Value = System.Text.Json.JsonSerializer.SerializeToElement(9) })] } : inner)] }
        });
        var file = EffectPrinter.Print(graph);
        Require(file.Graphs[Path_].Settings.Count == 0 && file.Graphs[Path_].Code.Contains("`fade#2` = t * 9"), "A changed node is lost: " + string.Join('\n', file.Graphs[Path_].Code));
        // Where the nodes stand is no change.
        var moved = With(EffectReader.Read(Fountain(false, Code(Ember))).Graph, node => node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph!.Nodes.Select(inner => inner with { X = 40 })] } });
        Require((string?)EffectPrinter.Print(moved).Graphs[Path_].Settings["view"] == "code", "A card that was moved makes the text an ordinary group.");
    }

    // ---- What it converts to

    internal static SortedDictionary<string, byte[]> Compile(GraphSnapshot graph)
    {
        var files = new SortedDictionary<string, byte[]>(StringComparer.Ordinal);
        foreach (var package in EnginePackageExport.Compile(new GroupCompilationResolver([]).Resolve(graph, "code.lfxproj") with { AssetId = graph.AssetId }, "code"))
        {
            files[package.FileName] = package.Bytes;
            foreach (var library in package.Libraries) files[library.FileName] = library.Bytes;
        }
        return files;
    }

    private static void SameAsCards()
    {
        foreach (var gpu in new[] { false, true })
        {
            var side = gpu ? "GPU" : "CPU";
            var text = EffectReader.Read(Fountain(gpu, Code(Ember))).Graph;
            var nodes = Embers(text).ChildGraph!;
            // The same as cards: every calculation is a line of an ordinary group, as somebody lays it out.
            var cards = new EffectGraphText
            {
                Code = ["Age : input Scalar = 0", "Life : input Scalar = 1", "`t#2` = max(Life, 0.001)", "`t#3` = Age / `t#2`", "t = clamp(`t#3`)", "`flicker#2` = Age * 40", "`flicker#3` = sin(`flicker#2`)",
                    "`flicker#4` = 0.2 * `flicker#3`", "flicker = 0.8 + `flicker#4`", "`fade#2` = t * 8", "`fade#3` = 1 - t", "fade = `fade#2` * `fade#3`", "`Brightness#2` = fade * flicker", "`Brightness#3` = clamp(`Brightness#2`)",
                    "output Brightness = `Brightness#3`"]
            };
            foreach (var node in nodes.Nodes) cards.Ids[node.Name] = node.Id;
            var group = EffectReader.Read(Fountain(gpu, cards));
            Require(group.Problems.Count == 0 && Embers(group.Graph).ChildGraph is { Code: null } ordinary && ordinary.Nodes.All(node => node.ExpressionOwner is null), "The cards: " + string.Join("; ", group.Problems));
            var (one, other) = (Compile(text), Compile(group.Graph));
            Require(one.Count > 0 && one.Keys.SequenceEqual(other.Keys) && one.All(item => item.Value.AsSpan().SequenceEqual(other[item.Key])), $"{side}: the text and the cards give other packages.");
            // Another name of a line changes no instruction: the package is as long, and with the old ids it is the same.
            var renamed = Fountain(gpu, Code(Ember.Replace("flicker", "shimmer", StringComparison.Ordinal)));
            foreach (var node in nodes.Nodes) renamed.Graphs[Path_].Ids[node.Name.Replace("flicker", "shimmer", StringComparison.Ordinal)] = node.Id;
            var names = Compile(EffectReader.Read(renamed).Graph);
            Require(names.Keys.SequenceEqual(one.Keys) && names.All(item => item.Value.AsSpan().SequenceEqual(one[item.Key])), $"{side}: another name of a line gives another package.");
        }
    }

    /// <summary>The fountain with the text, for the test of the owners (<see cref="IrOwnerTests"/>): none of its instructions may belong to the card.</summary>
    internal static (GraphSnapshot Graph, Guid Card, IReadOnlyCollection<Guid> Nodes) ForOwners(bool gpu)
    {
        var graph = EffectReader.Read(Fountain(gpu, Code(Ember))).Graph;
        var card = Embers(graph);
        return (graph, card.Id, [.. card.ChildGraph!.Nodes.Select(node => node.Id)]);
    }

    /// <summary>The sample with a Code node in the Render Graph of its particles, which the GPU runs for every particle that is drawn.</summary>
    internal static GraphSnapshot InARenderGraph(string text)
    {
        const string glow = "Fountain/proceduralGlow";
        var file = Fountain(false, Code(Ember));
        var lines = file.Graphs[glow].Code;
        lines[lines.FindIndex(line => line.StartsWith("render.output(", StringComparison.Ordinal))] = "render.output(position: renderParticle, right: rollAxes, up: rollAxes.up, size: twinkle.Size, color: renderParticle.color)";
        lines.Add("twinkle = group(Turn: renderParticle.rotation)");
        file.Graphs.Add(glow + "/twinkle", Code(text));
        var read = EffectReader.Read(file);
        Require(read.Problems.Count == 0, "Not read: " + string.Join("; ", read.Problems));
        return read.Graph;
    }

    // ---- Damaged texts

    private static void DamagedTexts()
    {
        var random = new Random(612);
        var sources = new[] { Ember, "a : input Vector3 = (1, 2, 3)\nb = breakVector3(a).y\nc = b\noutput d = clamp(c, max: 3) - time\noutput e = a * (1, 2, 3)", "`a b` : input Color\nx = `a b` * 2 // c\noutput `o p` = x" };
        var parts = new[] { "(", ")", "=", ":", ",", ".", "+", "-", "*", "/", "//", "'", "`", "#", "@", "\\", "{", "}", "\n", " ", "input", "output", "let", "on", "time", "clamp(", "1e999", "0x", "true", ".Name", "\u0000", "\ud83d", "日本", "int 3", "group()", "curve()", "=="
        };
        var wrong = 0;
        for (var turn = 0; turn < 4000; turn++)
        {
            var text = sources[random.Next(sources.Length)].ReplaceLineEndings("\n");
            for (var changes = random.Next(1, 5); changes > 0; changes--)
            {
                var at = random.Next(text.Length + 1);
                var length = Math.Min(random.Next(0, 12), text.Length - at);
                text = random.Next(3) switch { 0 => text.Remove(at, length), 1 => text.Insert(at, parts[random.Next(parts.Length)]), _ => text.Insert(at, text.Substring(random.Next(text.Length - length + 1), length)) };
                if (text.Length == 0) break;
            }
            CodeRead read;
            try { read = CodeText.Read(text, Card, null, NodePlace.CpuUpdate); }
            catch (Exception error) { throw new InvalidOperationException($"Turn {turn}, '{text}': {error}", error); }
            var lines = CodeText.Lines(text);
            foreach (var problem in read.Problems)
                Require(problem.Line >= 1 && problem.Line <= lines.Length && problem.Column >= 1 && problem.Column <= lines[problem.Line - 1].Length + 1 && !string.IsNullOrWhiteSpace(problem.Message), $"Turn {turn}, '{text}': no place in the text: {problem}");
            Require(read.Graph.Nodes.DistinctBy(node => node.Id).Count() == read.Graph.Nodes.Count, $"Turn {turn}, '{text}': two nodes with one id.");
            if (read.HasMistakes) wrong++;
            else if (CodeText.Write(read.Graph).Text is { } written)
                Require(CodeText.Read(written, Card) is { Problems.Count: 0 } again && Kinds(again.Graph) == Kinds(read.Graph), $"Turn {turn}, '{text}' is written as '{written}'.");
            else throw new InvalidOperationException($"Turn {turn}, '{text}' is not written.");
            // Every tenth also as a file: it opens, and keeps its text.
            if (turn % 10 != 0) continue;
            var saved = text.Contains('\ud83d') ? "" : text;
            var opened = EffectReader.ReadToOpen(Fountain(false, Code(saved)));
            var file = EffectPrinter.Print(opened.Graph);
            Require(file.Graphs[Path_].Code.SequenceEqual(CodeText.Lines(saved)), $"Turn {turn}, '{text}': the file keeps\n{string.Join('\n', file.Graphs[Path_].Code)}");
        }
        Require(wrong is > 1000 and < 4000, $"{wrong} of 4000 damaged texts have mistakes.");
        Console.WriteLine($"Damaged texts: {wrong} of 4000 with mistakes, each at a place in the text.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
