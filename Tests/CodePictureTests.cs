using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

/// <summary>#612: the text of a Code node in the graph of a Procedural Texture or Material (docs/design/code-node.md section 2.3).</summary>
internal static class CodePictureTests
{
    public static void Run()
    {
        foreach (var test in new Action[] { Texts, Mistakes, Melting, Samples })
        {
            var clock = System.Diagnostics.Stopwatch.StartNew();
            test();
            Console.WriteLine($"{test.Method.Name}: {clock.Elapsed.TotalSeconds:0.0} s");
        }
        Console.WriteLine("Code nodes in pictures PASS");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    internal static GraphNodeSnapshot Node(string kind, GraphSnapshot? child = null) => GraphNodeDefinition.Find(new(kind)) is { } own
        ? new(Guid.NewGuid(), own.Kind, own.Name, 0, 0, own.PortType, own.PortCategory, ChildGraph: child) : throw new InvalidOperationException(kind);

    /// <summary>A picture that shows the first output of a Code node with this text.</summary>
    internal static (GraphNodeSnapshot Picture, GraphNodeSnapshot Card, CodeRead Read) Picture(string text, string kind = "ProceduralMaterial")
    {
        var (result, card) = (Node(ProceduralPixelGraph.ResultKind), Node("GraphGroup") with { Name = "Pattern" });
        var read = CodeText.Read(text, card.Id, null, Enum.Parse<NodePlace>(kind));
        card = card with { ChildGraph = read.Graph };
        var output = read.Graph.Nodes.FirstOrDefault(node => GroupBoundarySchema.IsOutput(node.Kind));
        return (Node(kind, new([result, card], output is null ? [] : [new(card.Id, result.Id, "color", GroupBoundarySchema.OutputPortId(output.Id))])), card, read);
    }

    /// <summary>The program of a picture, as the package has it.</summary>
    internal static byte[] Program(GraphNodeSnapshot picture) => Compiled(picture) is var (program, recipe) ? program.Encode(ProceduralResourceSchema.Name(picture.Kind)!, recipe) : [];

    internal static (PixelProgram Program, ProceduralRecipe Recipe) Compiled(GraphNodeSnapshot picture)
    {
        picture = PictureGroups.Lower(RerouteLowering.Lower(new([picture], []))).Nodes[0];
        var recipe = ProceduralResourceSchema.ReadEffective(picture);
        return (PixelProgramCompiler.Compile(ProceduralResourceSchema.Name(picture.Kind)!, recipe, picture, Array.Empty<GraphConnectionSnapshot>().ToLookup(wire => wire.TargetNodeId)), recipe);
    }

    private static string Kinds(GraphSnapshot graph) => string.Join(",", graph.Nodes.Where(node => ImageNodeCatalog.Has(node.Kind)).Select(node => node.Kind.Value["Image".Length..]).Order(StringComparer.Ordinal));

    // What each text is, and how the same nodes are written.
    private static void Texts()
    {
        foreach (var (text, kinds, written) in new[]
        {
            ("x : input Vector4 = (1, 1, 1, 1)\n\noutput y = x * 0.5 + 0.1", "Add,Constant,Constant,Multiply", ""),
            ("s = image.radial()\n\noutput y = -s", "Constant,Multiply,Radial", "s = image.radial()\n\noutput y = s * (-1)"),
            ("output y = (1, 0.5, 0)", "Constant", "output y = (1, 0.5, 0, 0)"),
            ("output y = 0.5", "Constant", ""),
            ("half = 0.5\n\noutput y = half", "Constant", ""),
            ("s = image.textureSample(uv: image.uv)\n\noutput y = s.alpha * s", "Channel,Multiply,TextureSample,UV", "s = image.textureSample(uv: image.uv())\n\noutput y = s.alpha * s"),
            ("output y = image.sin(time * 3) / 2", "Constant,Divide,Multiply,Sin,Time", "output y = sin(time() * 3) / 2"),
            ("output y = clamp(image.uv.x, min: 0.2, max: 0.7)", "Channel,Clamp,UV", "output y = clamp(image.uv().x, 0.2, 0.7)"),
            ("output y = lerp(image.uv, 1, 0.25)", "Constant,Lerp,UV", "output y = lerp(image.uv(), 1, blend: 0.25)"),
            ("output y = lerp(image.uv, 1, t: 0.25)", "Constant,Lerp,UV", "output y = lerp(image.uv(), 1, blend: 0.25)"),
            ("output y = smoothstep(image.uv().x, 0.1, 0.4)", "Channel,Smoothstep,UV", "output y = smoothstep(image.uv().x, lower: 0.1, upper: 0.4)"),
            ("output y = step(image.uv().x, edge: 0.5)", "Channel,Step,UV", "output y = step(image.uv().x, 0.5)"),
            ("a = image.uv()\nb = a\n\noutput y = b.y", "Channel,UV", ""),
            ("n = image.noise(gain: 0.3)\n\noutput y = n * n.gain + n.octaves", "Add,Constant,Constant,Multiply,Noise", "n = image.noise(gain: 0.3)\n\noutput y = n * 0.3 + 4"),
            ("t = image.tiles()\n\noutput y = t.cellUv.x + t.cellValue", "Add,Channel,Tiles", ""),
            ("output y = vector2(time(), 0.5) * 2", "ComposeVector2,Constant,Constant,Multiply,Time", ""),
            ("v : input Vector2 = (1, 2)\n\noutput y = v.y", "Channel", ""),
            ("c = (1, 0, 0, 1)\n\noutput y = c.g + 1", "Add,Channel,Constant,Constant", "c = (1, 0, 0, 1)\n\noutput y = c.green + 1"),
            ("output y = image.channel(image.uv() * 2, channel: 1)", "Channel,Constant,Multiply,UV", ""),
            ("output y = max(image.radial(), image.ring(radius: 0.3)) - 0.5", "Constant,Max,Radial,Ring,Subtract", "")
        })
        {
            var (picture, _, read) = Picture(text);
            Require(!read.HasMistakes, $"'{text}' has a mistake: {read.Problems.FirstOrDefault()}");
            Require(Kinds(read.Graph) == kinds, $"'{text}' is {Kinds(read.Graph)}, not {kinds}.");
            var again = CodeText.Write(read.Graph).Text;
            Require(again == (written.Length == 0 ? text : written), $"'{text}' is written as '{again}'.");
            var other = Picture(again!);
            Require(Kinds(other.Read.Graph) == kinds && Program(other.Picture).AsSpan().SequenceEqual(Program(picture)), $"'{again}' gives another picture than '{text}'.");
            // The pictures on the cards and the numbers of the cost compile the picture as it stands, with a second name for a line in it.
            var bare = ProceduralPixelGraph.ToRecipe(picture.Kind, picture.ChildGraph!, picture.Parameters);
            Require(bare.Operations.Length > 0 && bare.Operations.All(row => row.Kind < ProceduralResourceSchema.PixelNames.Length), $"'{text}' has no picture on its card.");
            NodeAvailability.RequireUsable(new([picture], []));
            // In a file the cards around the text say that it stands in a picture.
            var effect = new GraphSnapshot([picture], []) { AssetId = Guid.NewGuid() };
            var file = EffectFile.Read(EffectPrinter.Print(effect).Write());
            var opened = EffectReader.Read(file);
            Require(!opened.Problems.Any(problem => problem.Kind != EffectProblemKind.Note) && Program(opened.Graph.Nodes.Single()).AsSpan().SequenceEqual(Program(picture)), $"'{text}' is another picture in the file: {string.Join("; ", opened.Problems)}");
            // A module of the library has no cards around it.
            var module = EffectPrinter.Print(read.Graph with { AssetId = Guid.NewGuid() });
            var back = EffectReader.Read(EffectFile.Read(module.Write()));
            Require(back.Graph.Code == text && Kinds(back.Graph) == kinds, $"'{text}' is another picture in a library: {Kinds(back.Graph)}");
        }
    }

    private static string Steps(GraphNodeSnapshot picture) => string.Join(" ", Compiled(picture).Program.Steps.Select(step => $"{step.Kind}:{step.Destination}<{step.A},{step.B},{step.C}"));

    private static void Mistakes()
    {
        foreach (var (text, line, column, says) in new[]
        {
            ("a = 1\noutput y = time > 1 ? 1 : 0", 2, 17, "step(x, edge)"), ("output y = not time", 1, 12, "lerp(no, yes, 0.5)"), ("output y = time and 1", 1, 17, "has no conditions"),
            ("output y = uv()", 1, 12, "it is image.uv."), ("output y = floor(time)", 1, 12, "has no node 'floor'"), ("output y = image.sine()", 1, 12, "image.sin"), ("output y = noise3d()", 1, 12, "'noise3d'"),
            ("output y = true", 1, 12, "Write 1 for true"), ("s = image.radial()\noutput y = s.q", 2, 12, "has no part 'q'"), ("t = image.tiles()\noutput y = t.q", 2, 12, "It also has: distance"),
            ("t = time\noutput y = lerp(0, 1, t)", 2, 23, "a + (b - a) * x"), ("output y = image.power(2, power: time)", 1, 34, "'power' takes a fixed number"), ("output y = image.lastPicture()", 1, 12, "not usable"),
            ("output y = missing * 2", 1, 12, "There is no line 'missing'."), ("output y = image.colorRamp(keys: @)", 1, 34, "")
        })
        {
            var read = Picture(text).Read;
            Require(read.Problems.Any(problem => problem.Kind != EffectProblemKind.Note && problem.Line == line && problem.Column == column && problem.Message.Contains(says, StringComparison.Ordinal)),
                $"'{text}' says: {string.Join("; ", read.Problems)}");
        }
        Require(!CodeText.Read("output y = image.lastPicture().x", Guid.NewGuid(), null, NodePlace.ProceduralTexture).HasMistakes, "A texture cannot read its last picture.");
        // Outside of a picture nothing is another word than before.
        Require(CodeText.Read("output y = image.sin(1)", Guid.NewGuid(), null, NodePlace.CpuUpdate).HasMistakes && CodeText.Read("x : input Scalar = 1\noutput y = x > 0 ? x.x : 2", Guid.NewGuid(), null, NodePlace.CpuUpdate).HasMistakes, "The CPU takes the words of a picture.");
    }

    /// <summary>#530: the texts of the guide that let shapes melt into each other, as both languages have them.</summary>
    private static void Melting()
    {
        static string[] Blocks(params string[] page)
        {
            var text = File.ReadAllText(Path.Combine([GodotPackagePreviewTests.FindRepositoryRoot(), "docs", "site", .. page])).ReplaceLineEndings("\n");
            var part = text[text.IndexOf("{#melt}", StringComparison.Ordinal)..];
            part = part[..part.IndexOf("\n### ", StringComparison.Ordinal)];
            return [.. part.Split("```text\n").Skip(1).Select(block => block[..block.IndexOf("\n```", StringComparison.Ordinal)])];
        }
        static string WithoutComments(string text) => string.Join("\n", text.Split('\n').Where(line => !line.StartsWith("//", StringComparison.Ordinal)));
        static byte Shown(string text, double u, double v)
        {
            var (picture, _, read) = Picture(text, "ProceduralTexture");
            Require(!read.HasMistakes, $"The guide's text has a mistake: {read.Problems.FirstOrDefault()}");
            var frame = Services.Procedural.ProceduralTexturePreview.Render(picture, 0, default, 128, asInput: true);
            return frame.Pixels[((int)(v * frame.Height) * frame.Width + (int)(u * frame.Width)) * 4 + 2];
        }
        var guide = Blocks("procedural-resources.md");
        Require(guide.Length == 2 && guide.Select(WithoutComments).SequenceEqual(Blocks("ja", "procedural-resources.md").Select(WithoutComments)), "Both languages have the two texts.");
        foreach (var (a, b, melt, value) in new[] { (.2, .2, .4, .3), (.5, .3, .4, .525), (.8, .1, .4, .8), (.1, .8, .4, .8), (.2, .2, 0, .2), (.5, .3, 0, .5) })
        {
            string Number(double number) => number.ToString(System.Globalization.CultureInfo.InvariantCulture);
            var text = guide[0].Replace("A    : input Scalar = 0", $"A    : input Scalar = {Number(a)}").Replace("B    : input Scalar = 0", $"B    : input Scalar = {Number(b)}").Replace("= 0.4", $"= {Number(melt)}");
            Require(Math.Abs(Shown(text, .5, .5) / 255.0 - value) < .006, $"{a} and {b} with Melt {melt} give {Shown(text, .5, .5) / 255.0}, not {value}.");
        }
        // The first two puffs stand at 0.2 and 0.32, 0.055 wide each: they meet in the middle, and the sky above is empty.
        Require(Shown(guide[1], .2, .55) == 255 && Shown(guide[1], .26, .577) == 255 && Shown(guide[1], .26, .2) == 0, "Six puffs are one shape.");
    }

    /// <summary>Every bundled picture without groups, as one Code node and as cards again: the program stays the same, byte for byte.</summary>
    private static void Samples()
    {
        var seen = new HashSet<string>();
        var (pictures, nodes, texts, outside, other) = (0, 0, 0, new SortedDictionary<string, int>(StringComparer.Ordinal), new List<string>());
        void Look(GraphSnapshot graph, string sample)
        {
            foreach (var node in graph.Nodes)
            {
                if (node.ChildGraph is not { } child) continue;
                if (ProceduralResourceSchema.Name(node.Kind) is "ProceduralMaterial" or "ProceduralTexture")
                {
                    if (!PictureGroups.Has(child) && child.Nodes.Count > 1) Turn(node, $"{sample}, {node.Name}");
                }
                else Look(child, sample);
            }
        }
        void Turn(GraphNodeSnapshot picture, string where)
        {
            byte[] before;
            try { before = Program(picture); }
            catch (InvalidDataException) { return; } // it needs the effect around it
            if (!seen.Add(Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(before)))) return;
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            graph.InitializeFromSnapshot(new([picture], []));
            graph.NavigateToNode([picture.Id], Guid.Empty, frameSelection: false);
            var inside = picture.ChildGraph!;
            var taken = inside.Nodes.Where(node => !ProceduralPixelGraph.IsResult(node.Kind) && node.Kind != GraphNodeKind.Comment).ToList();
            // A name that is used stands behind the card that gives it, and goes into the text with it.
            Guid? Given(Guid id) => inside.Nodes.Single(node => node.Id == id) is { Kind.Value: "NamedRerouteUsage" } usage
                ? inside.Nodes.FirstOrDefault(node => node.Kind.Value == "NamedRerouteDeclaration" && LineNames.Parameter(node, "name") == LineNames.Parameter(usage, "name"))?.Id : null;
            foreach (var node in taken.ToArray())
                if (CodeText.Write(new([.. inside.Nodes.Where(item => item.Id == node.Id || item.Id == Given(node.Id))], [])).Text is null)
                {
                    taken.Remove(node);
                    outside[node.Kind.Value] = outside.GetValueOrDefault(node.Kind.Value) + 1;
                }
            if (taken.Count == 0) return;
            // The cards behind a card that stays outside are a text of their own: one card cannot stand before and behind another.
            var layers = new Dictionary<Guid, int>();
            int Layer(Guid id) => Given(id) is { } given ? Layer(given) : layers.TryGetValue(id, out var known) ? known : layers[id] = inside.Connections.Where(wire => wire.TargetNodeId == id)
                .Select(wire => Layer(wire.SourceNodeId) + (taken.Any(node => node.Id == wire.SourceNodeId) ? 0 : 1)).DefaultIfEmpty(0).Max();
            try
            {
                foreach (var layer in taken.GroupBy(node => Layer(node.Id)).OrderBy(layer => layer.Key))
                {
                    graph.SetSelection([.. graph.Nodes.Where(node => layer.Any(item => item.Id == node.Id))]);
                    graph.TurnIntoCode();
                    texts++;
                }
            }
            catch (Exception error) when (error is InvalidOperationException or InvalidDataException) { other.Add($"{where}: {error.Message}"); return; }
            var code = graph.CreateSnapshot().Nodes[0];
            var made = code.ChildGraph!.Nodes.Where(node => node.ChildGraph?.Code is not null).ToArray();
            void Same(GraphNodeSnapshot now, string when)
            {
                byte[] after;
                try { after = Program(now); }
                catch (InvalidDataException error) { other.Add($"{where}, {when}: {error.Message}\n{string.Join("\n--\n", made.Select(text => text.ChildGraph!.Code))}"); return; }
                if (!after.AsSpan().SequenceEqual(before)) other.Add($"{where}, {when}: {before.Length} bytes are {after.Length}\n{Steps(picture)}\n{Steps(now)}");
            }
            Same(code, "as code");
            foreach (var text in made) graph.TurnIntoCards(graph.GetNode(text.Id));
            Same(graph.CreateSnapshot().Nodes[0], "as cards again");
            pictures++;
            nodes += taken.Count;
        }
        foreach (var name in BundledSamples.Names)
        {
            GraphSnapshot effect;
            try { effect = BundledSamples.Open(name); }
            catch (Exception error) when (error is InvalidOperationException or FileNotFoundException or TypeInitializationException or NullReferenceException) { Console.WriteLine($"{name}: {error.Message}"); continue; }
            Look(effect, name);
        }
        Console.WriteLine($"{pictures} pictures with {nodes} nodes to code and back, in {texts} texts. Cards that stay outside: {string.Join(", ", outside.Select(item => $"{item.Key} {item.Value}"))}");
        Require(other.Count == 0, $"{other.Count} pictures are others:\n" + string.Join("\n", other.Take(12)));
        Require(pictures > 100, $"Only {pictures} pictures were looked at.");
    }
}
