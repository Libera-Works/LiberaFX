using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// Graph Groups in the graph of a picture, the two bundled groups, and the node Pixel Size.
internal static partial class SnowCrystalTests
{
    private static readonly ILookup<Guid, GraphConnectionSnapshot> NoWires = Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId);

    public static void Run()
    {
        Flattened();
        NumbersInGroups();
        Refused();
        Saved();
        InEditor();
        PixelSize();
        Bundled();
        Crystals();
        NothingIsCut();
        Looks();
        foreach (var name in new[] { ParticleSamples.WeatherSnowName, ParticleSamples.SnowCrystalsName })
        {
            var effect = ProceduralLowering.Lower(ParticleSamples.Create(name));
            var wires = effect.Connections.ToLookup(edge => edge.TargetNodeId);
            foreach (var node in effect.Nodes.Where(node => node.Kind.Value == "ProceduralMaterial"))
            {
                var program = PixelProgramCompiler.Compile("ProceduralMaterial", ProceduralResourceSchema.ReadEffective(node), node, wires);
                Console.WriteLine($"  {name}, {node.Name}: {program.Steps.Length} steps a pixel, {program.Cost.PartAgain:P0} computed again, {program.Cost.TimesSimple:0} times the simple material");
            }
        }
        Console.WriteLine("Snow crystals passed: groups in pictures (defaults, wires, own values, nested, twice, circles, saved, in the editor), Pixel Size, the bundled groups, four kinds of crystals, and their look near and far.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Snow crystals: " + message);
    }

    private static GraphConnectionSnapshot Wire(GraphNodeSnapshot from, string? output, GraphNodeSnapshot to, string? input) => new(from.Id, to.Id, input, output);
    private static GraphNodeSnapshot Colour(float red, float green, float blue, float alpha) =>
        Node("ImageConstant", null, Value("red", "float", red), Value("green", "float", green), Value("blue", "float", blue), Value("alpha", "float", alpha));

    /// <summary>A Procedural Texture that shows one value of a graph.</summary>
    private static GraphNodeSnapshot Shows(GraphNodeSnapshot[] nodes, GraphConnectionSnapshot[] wires, GraphNodeSnapshot shown, string? port = "value")
    {
        var result = Node(ProceduralPixelGraph.ResultKind);
        return Node("ProceduralTexture", new([.. nodes, result], [.. wires, Wire(shown, port, result, "color")]), Value("resolution", "int", 64));
    }

    private static float[] Pixel(GraphNodeSnapshot picture, float u = .5f, float v = .5f)
    {
        var recipe = ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(picture));
        var bytes = PixelProgramCompiler.Compile("ProceduralTexture", recipe, picture, NoWires).Encode("ProceduralTexture", recipe);
        using var evaluator = new ProceduralPixelEvaluator(bytes, new float[ProceduralPixelEvaluator.ParticleValues]);
        var rgba = new float[4];
        evaluator.Sample(u, v, 0, rgba);
        return rgba;
    }

    private static void Gives(GraphNodeSnapshot picture, float[] expected, string what)
    {
        var found = Pixel(picture);
        Require(found.Zip(expected).All(pair => Math.Abs(pair.First - pair.Second) < 1e-5f), $"{what}: {string.Join(", ", found)} and not {string.Join(", ", expected)}.");
    }

    /// <summary>A group that gives Colour x Strength. Both inputs have a default.</summary>
    private static (GraphNodeSnapshot Group, string Colour, string Strength, string Out) Scaled()
    {
        var colour = Node("GroupInputVector4", null, Value("value", "vector4", new[] { .1, .2, .3, .4 })) with { Name = "Colour" };
        var strength = Node("GroupInputFloat", null, Value("value", "float", 2d)) with { Name = "Strength" };
        var (product, output) = (Node("ImageMultiply"), Node("GroupOutputVector4"));
        var group = Node("GraphGroup", new([colour, strength, product, output], [Wire(colour, null, product, "a"), Wire(strength, null, product, "b"), Wire(product, "value", output, null)]));
        return (group, GroupBoundarySchema.InputPortId(colour.Id), GroupBoundarySchema.InputPortId(strength.Id), GroupBoundarySchema.OutputPortId(output.Id));
    }

    private static void Flattened()
    {
        var (group, colour, strength, output) = Scaled();
        Gives(Shows([group], [], group, output), [.2f, .4f, .6f, .8f], "The defaults of a group count without a wire");
        var tint = Colour(.5f, .25f, .125f, .0625f);
        Gives(Shows([group, tint], [Wire(tint, "value", group, colour)], group, output), [1, .5f, .25f, .125f], "A wire replaces the default");
        Gives(Shows([group, tint], [Wire(tint, "value", group, strength)], group, output), [.05f, .1f, .15f, .2f], "One number takes the first channel and gives it to all four");

        // A group in a group, and the outer one hands its input on.
        var outerIn = Node("GroupInputVector4", null, Value("value", "vector4", new[] { 1d, 1, 1, 1 }));
        var outerOut = Node("GroupOutputVector4");
        var outer = Node("GraphGroup", new([outerIn, group, outerOut, Node("Comment")], [Wire(outerIn, null, group, colour), Wire(group, output, outerOut, null)]));
        var (into, from) = (GroupBoundarySchema.InputPortId(outerIn.Id), GroupBoundarySchema.OutputPortId(outerOut.Id));
        Gives(Shows([outer], [], outer, from), [2, 2, 2, 2], "A group in a group");
        Gives(Shows([outer, tint], [Wire(tint, "value", outer, into)], outer, from), [1, .5f, .25f, .125f], "A wire through two groups");
        var flat = PictureGroups.Flatten(Shows([outer], [], outer, from).ChildGraph!);
        Require(!PictureGroups.Has(flat) && flat.Nodes.All(node => !GroupBoundarySchema.IsInput(node.Kind) && !GroupBoundarySchema.IsOutput(node.Kind) && node.Kind != GraphNodeKind.Comment), "nothing of a group is left after it.");
        var plain = new GraphSnapshot([tint], []);
        Require(ReferenceEquals(PictureGroups.Flatten(plain), plain), "a graph without groups stays the same object.");
    }

    // Two uses of a bundled group with values of their own, and its settings as numbers, whole numbers and choices.
    private static void NumbersInGroups()
    {
        GraphNodeSnapshot Constant(GraphNodeSnapshot picture, string name) => PictureGroups.Flatten(picture.ChildGraph!).Nodes.Single(node => node.Name == name);
        float Red(GraphNodeSnapshot picture, string name) => Constant(picture, name).Parameters!.Single(value => value.Id == "red").Value.GetSingle();
        var texture = Texture(4, 64, 128, ("Seed", 77), ("Kind", 2), ("Changes of weather", 4.5));
        Require(Red(texture, "Seed") == 77 && Red(texture, "Kind") == 2 && Red(texture, "Changes of weather") == 4.5f && Red(texture, "Cells") == 64, "the values of this use count.");
        Require(Red(Texture(4, 64, 128), "Seed") == 1 && Red(Texture(4, 64, 128), "Kind") == 0, "and the defaults for the rest.");
        var first = SnowCrystalGraphLibrary.Place(SnowCrystalGraphLibrary.LookId, "First", ("Growth", .25));
        var second = SnowCrystalGraphLibrary.Place(SnowCrystalGraphLibrary.LookId, "Second", ("Growth", .75));
        var sum = Node("ImageAdd");
        var both = PictureGroups.Flatten(new([first.Node, second.Node, sum], [Wire(first.Node, first.Out("Color"), sum, "a"), Wire(second.Node, second.Out("Color"), sum, "b")]));
        Require(both.Nodes.Where(node => node.Name == "Growth").Select(node => node.Parameters!.Single(value => value.Id == "red").Value.GetSingle()).Order().SequenceEqual([.25f, .75f]) &&
            both.Nodes.Select(node => node.Id).Distinct().Count() == both.Nodes.Count, "two uses in one graph keep their own values and ids.");
    }

    private static void Refused()
    {
        var (first, colour, _, output) = Scaled();
        var (second, otherColour, _, otherOutput) = Scaled();
        var passIn = Node("GroupInputVector4"); var passOut = Node("GroupOutputVector4");
        var pass = Node("GraphGroup", new([passIn, passOut], [Wire(passIn, null, passOut, null)]));
        var circle = Shows([pass], [Wire(pass, GroupBoundarySchema.OutputPortId(passOut.Id), pass, GroupBoundarySchema.InputPortId(passIn.Id))], pass, GroupBoundarySchema.OutputPortId(passOut.Id));
        foreach (var picture in new[] { circle, Shows([first, second], [Wire(first, output, second, otherColour), Wire(second, otherOutput, first, colour)], second, otherOutput) })
        {
            var refused = false;
            try { Pixel(picture); } catch (InvalidDataException) { refused = true; }
            Require(refused, "groups in a circle are refused.");
        }
        // While somebody edits, a picture is asked for all the time: this must not end in an error.
        PictureGroups.Flatten(circle.ChildGraph!, strict: false);
    }

    private static void Saved()
    {
        var texture = Texture(4, 48, 128, ("Seed", 9));
        var authored = new GraphWorkspaceViewModel(new UndoRedoManager());
        authored.InitializeFromSnapshot(new([texture], []));
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, authored).GetAwaiter().GetResult();
        stream.Position = 0;
        var loaded = new ProjectFileService().LoadAsync(stream).GetAwaiter().GetResult().Graph;
        string Rows(GraphNodeSnapshot picture) => JsonSerializer.Serialize(ProceduralResourceSchema.ReadEffective(picture).Operations.Select(op => new { op.Kind, op.InputA, op.InputB, op.Values }));
        var back = loaded.Nodes.Single(node => node.Id == texture.Id);
        Require(PictureGroups.Has(back.ChildGraph) && Rows(back) == Rows(texture), "a saved picture with a group opens as it was.");
    }

    private static GraphWorkspaceViewModel Open(GraphSnapshot effect)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(effect);
        return graph;
    }

    private static void InEditor()
    {
        var texture = Texture(4, 48, 128);
        var graph = Open(new([texture], []));
        graph.OpenCardDisplay(graph.GetNode(texture.Id), false);
        Require(!graph.IsCardStackOpen && graph.ConnectionStatus.Length > 0, "the stack of a picture with a group does not open, and the editor says why.");
        graph.OpenProceduralEditor(graph.GetNode(texture.Id));
        Require(graph.IsCardGraph && !graph.IsCardStackOpen, "a picture with a group opens as Nodes.");
        graph.SwitchCardDisplay(false);
        Require(graph.IsCardGraph && !graph.IsCardStackOpen && PictureGroups.Has(graph.CreateSnapshot().Nodes.Single(node => node.Id == texture.Id).ChildGraph), "and stays so: the stack would lose the group.");

        // A colour, a choice and a number go into the same pins: no red frames in the samples, and the export takes them too.
        var sample = ParticleSamples.Create(ParticleSamples.SnowCrystalsName);
        Require(GraphTypeDiagnostics.Analyze(sample) is { Count: 0 }, "every wire of the sample fits.");
        // Nobody goes into a locked group of the library, so here the groups are copies of one's own.
        static GraphSnapshot Own(GraphSnapshot level) => level with { Nodes = [.. level.Nodes.Select(node => node.Kind == GraphNodeKind.GraphGroup ? node with { GroupAsset = null }
            : node.ChildGraph is { } child ? node with { ChildGraph = Own(child) } : node)] };
        graph = Open(Own(sample));
        foreach (var picture in sample.Nodes.Where(node => node.Kind.Value is "ProceduralTexture" or "ProceduralMaterial"))
        {
            var group = picture.ChildGraph!.Nodes.Single(node => node.Kind == GraphNodeKind.GraphGroup);
            foreach (var path in new Guid[][] { [picture.Id], [picture.Id, group.Id] })
            {
                graph.NavigateToNode(path, Guid.Empty, frameSelection: false);
                Require(graph.GraphPath.Count == path.Length && graph.TypeProblems.Count == 0, $"{picture.Name}, level {path.Length}: {string.Join("; ", graph.TypeProblems.Select(problem => problem.Message))}");
            }
        }
        var tint = Colour(5, 6, 7, 8);
        graph = Open(new([texture with { ChildGraph = texture.ChildGraph! with { Nodes = [.. texture.ChildGraph.Nodes, tint] } }], []));
        graph.OpenProceduralEditor(graph.GetNode(texture.Id));
        var (colour, use) = (graph.GetNode(tint.Id), graph.Nodes.Single(node => node.IsGraphGroup));
        var seed = GroupBoundarySchema.InputPortId(texture.ChildGraph!.Nodes.Single(node => node.Kind == GraphNodeKind.GraphGroup).ChildGraph!.Nodes.Single(node => node.Name == "Seed").Id);
        Require(graph.TryConnectNodes(colour, use, out var why, targetPortId: seed, sourcePortId: "value"), "four channels go into a pin for one number: " + why);
        Require(graph.TypeProblems.Count == 0, "and that is no problem afterwards.");
    }

    // Engines take it from the screen. Here, without a screen, it is the resolution of the program.
    private static void PixelSize()
    {
        foreach (var (kind, across, up) in new[] { ("ProceduralMaterial", 1f / 32, 1f / 32), ("ProceduralTexture", 1f / 64, 1f / 64) })
        {
            var (size, result) = (Node("ImagePixelSize"), Node(ProceduralPixelGraph.ResultKind));
            var picture = Node(kind, new([size, result], [Wire(size, "value", result, "color")]), kind == "ProceduralTexture" ? [Value("resolution", "int", 64)] : []);
            var recipe = ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(picture)) with { Resolution = (int)MathF.Round(1 / across) };
            using var evaluator = new ProceduralPixelEvaluator(PixelProgramCompiler.Compile(kind, recipe, picture, NoWires).Encode(kind, recipe), new float[ProceduralPixelEvaluator.ParticleValues]);
            var drawn = new float[32 * 8 * 4];
            evaluator.Draw(32, 8, 0, 8, 0, drawn);
            Require(Math.Abs(drawn[0] - across) < 1e-6f && Math.Abs(drawn[1] - up) < 1e-6f, $"{kind}: Pixel Size is {drawn[0]}, {drawn[1]} and not {across}, {up}.");
        }
    }

    private static void Bundled()
    {
        foreach (var id in new[] { SnowCrystalGraphLibrary.CrystalId, SnowCrystalGraphLibrary.LookId })
        {
            var made = GroupAssetLibrary.SerializeAsset(SnowCrystalGraphLibrary.Create(id));
            var file = File.ReadAllBytes(Path.Combine(AppContext.BaseDirectory, "Assets", "Modules", $"{id:N}.lfxgroup"));
            // Git may have written the lines with CR LF.
            Require(Lines(made) == Lines(file), $"the bundled file {id:N} is not what the code makes: run --regenerate-modules.");
        }
        static string Lines(byte[] text) => System.Text.Encoding.UTF8.GetString(text).ReplaceLineEndings("\n");
        var catalog = new StandardGroupAssetLibrary();
        Require(catalog.Load(SnowCrystalGraphLibrary.CrystalId) is { Locked: true, Name: "Snow Crystal" } && catalog.Load(SnowCrystalGraphLibrary.LookId) is { Locked: true, Name: "Snow Crystal Look" }, "both are in the catalogue.");
    }

    // ---- What grows

    private const int Side = 128;

    /// <summary>A few cells only, so that the test is quick.</summary>
    private static float[] Grown(int seed, int kind, int cells = 48, int crystals = 4)
    {
        var texture = Texture(crystals, cells, Side * 2, ("Seed", seed), ("Kind", kind));
        var recipe = ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(texture));
        using var evaluator = new ProceduralPixelEvaluator(PixelProgramCompiler.Compile("ProceduralTexture", recipe, texture, NoWires).Encode("ProceduralTexture", recipe), new float[ProceduralPixelEvaluator.ParticleValues]);
        var pixels = new float[Side * 2 * Side * 2 * 4];
        evaluator.Draw(Side * 2, Side * 2, 0, Side * 2, 0, pixels);
        return pixels;
    }

    private static float At(float[] picture, int crystal, double right, double up, int channel)
    {
        var (x, y) = ((int)((.5 + right) * Side) + crystal % 2 * Side, (int)((.5 - up) * Side) + crystal / 2 * Side);
        return picture[(y * Side * 2 + x) * 4 + channel];
    }

    /// <summary>The cells themselves, not the crystals of the texture: where there is ice, by the distance from the middle (1: the border of the grid).</summary>
    private static double FarthestIce(int seed, int kind, int cells)
    {
        var group = SnowCrystalGraphLibrary.Place(SnowCrystalGraphLibrary.CrystalId, null, ("Seed", seed), ("Kind", kind), ("Cells", (double)cells), ("Crystals", 1));
        var (cell, result) = (Node("ImageLastPicture", null, Value("betweenCells", "string", "nearest")), Node(ProceduralPixelGraph.ResultKind, null, Value("repeat", "bool", true), Value("repeatSteps", "int", SnowCrystalGraphLibrary.Steps),
            Value("repeatCells", "int", cells), Value("repeatMirror", "string", "sixFold")));
        const int size = 256;
        var texture = Node("ProceduralTexture", new([group.Node, cell, result], [Wire(cell, "value", result, "color"), Wire(group.Node, group.Out("Start"), result, "start"),
            Wire(group.Node, group.Out("Next"), result, "next")]), Value("resolution", "int", size));
        var recipe = ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(texture));
        using var evaluator = new ProceduralPixelEvaluator(PixelProgramCompiler.Compile("ProceduralTexture", recipe, texture, NoWires).Encode("ProceduralTexture", recipe), new float[ProceduralPixelEvaluator.ParticleValues]);
        var pixels = new float[size * size * 4];
        evaluator.Draw(size, size, 0, size, 0, pixels);
        var farthest = 0d;
        for (var y = 0; y < size; y++) for (var x = 0; x < size; x++)
        {
            if (pixels[(y * size + x) * 4] > -.5f) continue;
            farthest = Math.Max(farthest, Math.Max(Math.Abs(x + .5 - size / 2), Math.Abs(y + .5 - size / 2)) / (size / 2));
        }
        return farthest;
    }

    private static void NothingIsCut()
    {
        foreach (var cells in new[] { 32, 64, 96 })
            for (var kind = 0; kind < 4; kind++)
            {
                var farthest = FarthestIce(5, kind, cells);
                Require(farthest is > .68 and < .8, $"kind {kind}, {cells} cells: the ice reaches to {farthest:0.00} of the grid; the cells at its border stay empty.");
            }
        // In the texture: no ice in the outermost pixels of a crystal's square, whole or growing.
        for (var kind = 0; kind < 4; kind++)
        {
            var picture = Grown(5, kind);
            for (var crystal = 0; crystal < 4; crystal++)
                for (var n = 0; n < Side; n++)
                {
                    var (along, edge) = ((n + .5) / Side - .5, .5 - .5 / Side);
                    Require(Math.Max(Math.Max(At(picture, crystal, along, edge, 3), At(picture, crystal, along, -edge, 3)), Math.Max(At(picture, crystal, edge, along, 3), At(picture, crystal, -edge, along, 3))) < .01f,
                        $"kind {kind}, crystal {crystal}: ice at the edge of its square.");
                }
        }
        // A growing crystal: beside an arm the ice froze later than on the arm, so the sides of a hexagon are never one moment.
        foreach (var kind in new[] { 2, 3 })
        {
            var (picture, later, count) = (Grown(5, kind, 96), 0, 0);
            for (var y = 0; y < Side; y++) for (var x = 0; x < Side; x++)
            {
                var (right, up) = ((x + .5) / Side - .5, .5 - (y + .5) / Side);
                if (At(picture, 0, right, up, 3) < .5f) continue;
                var hexagon = Math.Max(Math.Abs(up) / .866025404, Math.Abs(right) + Math.Abs(up) * .577350269) / .47;
                count++;
                if (At(picture, 0, right, up, 0) > hexagon + .04) later++;
            }
            Require(later > count / 10, $"kind {kind}: {later} of {count} places froze after the tips had passed them.");
        }
    }

    private static double Cover(float[] picture, int crystal)
    {
        var ice = 0;
        for (var y = 0; y < Side; y++) for (var x = 0; x < Side; x++) if (At(picture, crystal, (x + .5) / Side - .5, .5 - (y + .5) / Side, 3) > .5f) ice++;
        return ice / (double)(Side * Side);
    }

    private static void Crystals()
    {
        var kinds = Enumerable.Range(0, 4).Select(kind => Grown(5, kind)).ToArray();
        foreach (var (picture, kind) in kinds.Select((picture, kind) => (picture, kind)))
            for (var crystal = 0; crystal < 4; crystal++)
            {
                Require(At(picture, crystal, 0, 0, 3) > .4f && At(picture, crystal, 0, 0, 0) < .1f, $"kind {kind}, crystal {crystal}: the middle is ice and froze first.");
                Require(At(picture, crystal, .49, .49, 3) < .01f && At(picture, crystal, -.49, .49, 3) < .01f, $"kind {kind}, crystal {crystal}: the corners stay empty.");
                // Six arms that reach nearly to the edge, and their tips froze last.
                for (var arm = 0; arm < 6; arm++)
                {
                    var angle = arm * Math.PI / 3; // the first arm points to the right
                    var tip = Enumerable.Range(0, 48).Select(step => .5 - step / 100d).Where(far => far < .49).FirstOrDefault(far => At(picture, crystal, Math.Cos(angle) * far, Math.Sin(angle) * far, 3) > .12f);
                    Require(tip > .38 && At(picture, crystal, Math.Cos(angle) * tip, Math.Sin(angle) * tip, 0) > .8f, $"kind {kind}, crystal {crystal}: arm {arm} ends at {tip}.");
                }
            }
        double Mean(float[] picture) => Enumerable.Range(0, 4).Average(crystal => Cover(picture, crystal));
        Require(Mean(kinds[1]) > Mean(kinds[2]) * 1.3, $"plates cover more than stars: {Mean(kinds[1]):0.00} and {Mean(kinds[2]):0.00}.");
        double Apart(float[] a, int first, float[] b, int second)
        {
            var sum = 0d;
            for (var y = 0; y < Side; y++) for (var x = 0; x < Side; x++)
            {
                var (right, up) = ((x + .5) / Side - .5, .5 - (y + .5) / Side);
                sum += Math.Abs(At(a, first, right, up, 3) - At(b, second, right, up, 3));
            }
            return sum / (Side * Side);
        }
        for (var one = 0; one < 4; one++) for (var other = one + 1; other < 4; other++)
            Require(Apart(kinds[0], one, kinds[0], other) > .01, $"crystals {one} and {other} of one texture are different.");
        Require(Apart(Grown(6, 0), 0, kinds[0], 0) > .01, "another seed gives another crystal.");
        PictureRepeats.Forget();
        Require(Grown(5, 0).AsSpan().SequenceEqual(kinds[0]), "the same seed gives the same crystal, bit by bit.");
    }

    // ---- How they look

    private static float[] Drawn(float growth, int size, float seed, float soft = 32)
    {
        var look = SnowCrystalGraphLibrary.Place(SnowCrystalGraphLibrary.LookId, null, ("Growth", (double)growth), ("Soft dot below", (double)soft));
        var result = Node(ProceduralPixelGraph.ResultKind);
        var material = Node("ProceduralMaterial", new([look.Node, result], [Wire(look.Node, look.Out("Color"), result, "color")]));
        var recipe = ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(material)) with { Resolution = size };
        var particle = new float[ProceduralPixelEvaluator.ParticleValues];
        particle[3] = seed;
        using var evaluator = new ProceduralPixelEvaluator(PixelProgramCompiler.Compile("ProceduralMaterial", recipe, material, NoWires).Encode("ProceduralMaterial", recipe), particle);
        // In place of the texture: a round crystal that froze from the middle to the edge, in each of the four squares.
        ProceduralPixelEvaluator.SampleTexture read = (_, _, u, v, target) =>
        {
            var (x, y) = (u * 2 % 1 - .5f, v * 2 % 1 - .5f);
            var far = MathF.Sqrt(x * x + y * y) / .45f;
            System.Runtime.InteropServices.Marshal.Copy(new[] { Math.Min(far, 1), .5f, .5f, far < 1 ? .8f : 0 }, 0, target, 4);
            return 0;
        };
        var pixels = new float[size * size * 4];
        evaluator.Draw(size, size, 0, size, 0, pixels, System.Runtime.InteropServices.Marshal.GetFunctionPointerForDelegate(read));
        GC.KeepAlive(read);
        return pixels;
    }

    private static void Looks()
    {
        float Alpha(float[] picture, int size, float right) => picture[(size / 2 * size + (int)((.5f + right) * size)) * 4 + 3];
        var (whole, half, none) = (Drawn(1, 128, .3f), Drawn(.5f, 128, .3f), Drawn(0, 128, .3f));
        Require(Alpha(whole, 128, 0) > .3f && Alpha(whole, 128, .4f) > .3f && Alpha(whole, 128, .49f) < .01f, "the whole crystal.");
        Require(Alpha(half, 128, .1f) > .3f && Alpha(half, 128, .4f) < .01f, "Growth 0.5 shows what froze in the first half.");
        Require(Alpha(none, 128, .2f) < .01f, "Growth 0 shows no arms.");
        // The ice has an edge; the dot gets thinner all the way.
        var (small, sharp) = (Drawn(1, 16, .3f), Drawn(1, 16, .3f, 0));
        Require(Alpha(small, 16, 0) > .45f && Alpha(small, 16, .36f) < Alpha(small, 16, .17f) * .6f, "sixteen pixels are a soft dot.");
        Require(Alpha(sharp, 16, .36f) > Alpha(sharp, 16, 0) * .8f, "and a crystal where Soft dot below is 0.");
    }
}
