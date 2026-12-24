using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.CardPictures;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Procedural;

// #467: the lines of a Distance to Lines node from the curves of a Point Set.
internal static partial class DistanceToLinesTests
{
    private const string Word = "Word";

    private static void OfPointSets(string? captureDirectory)
    {
        SameAsDrawn();
        Letters(captureDirectory);
        Sides();
        PointSetRefusals();
        SavedSource();
    }

    private static NodeParameterSnapshot Set(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));

    private static GraphNodeSnapshot Card(string kind, string name, params NodeParameterSnapshot[] values)
    {
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
        return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory, Parameters: values);
    }

    private static GraphNodeSnapshot Spline(string knots, bool closed = true) => Card(PointSetTable.ProceduralSplineKind, "Shape",
        Set("curveType", "string", "bezier"), Set("closed", "bool", closed), Set("knots", "string", knots));

    private static GraphNodeSnapshot TextCard(string points = "curves") => Card(TextPointSource.TextKind, "Letters", Set("points", "string", points));

    private static GraphNodeSnapshot Picture(params NodeParameterSnapshot[] values)
    {
        var texture = ProceduralPixelGraph.WithRecipe(new(Guid.Parse("46700000-0000-0000-0000-000000000001"), GraphNodeDefinition.All.Single(item => item.TypeName == "ProceduralTexture").Kind, "Rims", 0, 0, "ProceduralTexture", default),
            ProceduralResourceSchema.Default("ProceduralTexture") with { Operations = [Node([new([new(0, 0, .1f), new(1, 1, .1f)])]) with { Id = Guid.Parse("46700000-0000-0000-0000-000000000002"), Name = "Rim" }], OutputRegister = 1 });
        return texture with { ChildGraph = texture.ChildGraph! with { Nodes = [.. texture.ChildGraph.Nodes.Select(node => node.Kind.Value != PictureLineSource.Kind ? node
            : node with { Parameters = [.. (node.Parameters ?? []).Where(old => values.All(value => value.Id != old.Id)), .. values] })] } };
    }

    private static GraphNodeSnapshot PictureOfWord(params NodeParameterSnapshot[] values) =>
        Picture([.. new[] { Set("linesFrom", "string", "pointSet"), Set("pointSet", "string", Word) }.Where(own => values.All(value => value.Id != own.Id)), .. values]);

    // The effect of LineDistances, with this picture for its own and the Point Set Word.
    private static GraphSnapshot EffectWith(GraphNodeSnapshot picture, GraphNodeSnapshot source)
    {
        var effect = LineDistanceFixture.Create();
        var layer = GraphLayers.Find(LiberaFx.Tests.MeshSurfaceFixture.Create(), GraphLayer.Attribute)!;
        var output = Card(PointSetTable.OutputKind, Word, Set("name", "string", Word)) with { Id = Guid.Parse("46700000-0000-0000-0000-000000000003") };
        layer = layer with { ChildGraph = new([source, output], [new(source.Id, output.Id, "model", GraphNodeDefinition.Find(source.Kind)!.OutputPorts?.FirstOrDefault()?.Id ?? "value")]) };
        return effect with { Nodes = [.. effect.Nodes.Select(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralTexture" ? node with { ChildGraph = picture.ChildGraph, Parameters = picture.Parameters } : node), layer] };
    }

    private static PictureLineStrip[] StripsOf(GraphNodeSnapshot picture) => ProceduralResourceSchema.ReadEffective(picture).Operations.Single(op => op.Kind == Lines).Strips!;

    private static PictureLineStrip[] StripsOf(GraphNodeSnapshot picture, GraphNodeSnapshot source) =>
        StripsOf(ReferencedResources.PictureLines(EffectWith(picture, source))(picture));

    private const string Square = "[{\"position\":[-1,1,3]},{\"position\":[1,1,3]},{\"position\":[1,-1,3]},{\"position\":[-1,-1,3]}]";

    // The package with a square from a Point Set is the package with the same square drawn: the engines get nothing new.
    private static void SameAsDrawn()
    {
        var source = Spline(Square);
        PictureLineStrip[] square = [new([new(.25f, .25f, .05f), new(.75f, .25f, .05f), new(.75f, .75f, .05f), new(.25f, .75f, .05f)], Closed: true)];
        var read = PictureOfWord(Set("margin", "float", .25f), Set("width", "float", .05f));
        var found = StripsOf(read, source);
        Require(LineStripsParameter.ToJson(found).GetRawText() == LineStripsParameter.ToJson(square).GetRawText(), "A square of straight curves is four points: " + LineStripsParameter.ToJson(found).GetRawText());
        // The three values that only place a Point Set are in the node, but not in the package.
        var drawn = Picture(Set("strips", LineStripsParameter.Type, LineStripsParameter.ToJson(square)), Set("corners", "string", "round"));
        byte[] Package(GraphSnapshot graph) => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        var effect = EffectWith(read, source);
        // The same effect with only these nodes changed.
        GraphSnapshot With(GraphNodeSnapshot picture, GraphNodeSnapshot shape) => effect with { Nodes = [.. effect.Nodes.Select(node =>
            ProceduralResourceSchema.Name(node.Kind) == "ProceduralTexture" ? node with { ChildGraph = picture.ChildGraph, Parameters = picture.Parameters }
            : GraphLayers.IsLayer(node.Kind) ? node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes.Select(card => card.Id == source.Id ? shape with { Id = source.Id } : card)] } } : node)] };
        var (one, other) = (Package(effect), Package(With(drawn, source)));
        Require(one.AsSpan().SequenceEqual(other), $"The two packages differ: {one.Length} and {other.Length} bytes.");
        var moved = Package(With(read, Spline(Square.Replace("[1,1,3]", "[2,1,3]"))));
        Require(!one.AsSpan().SequenceEqual(moved), "Another curve is another package.");
    }

    // LIBERA has ten curves. The first stands left, its top above, and every curve is closed.
    private static void Letters(string? captureDirectory)
    {
        var picture = ReferencedResources.PictureLines(EffectWith(PictureOfWord(), TextCard()))(PictureOfWord());
        var strips = StripsOf(picture);
        Require(strips.Length == 10 && strips.All(strip => strip.Closed), $"LIBERA has ten closed curves, not {strips.Length}.");
        Require(LineStripsParameter.Pieces(strips) is > 60 and < 600, $"The straight edges of the letters stay one piece: {LineStripsParameter.Pieces(strips)} pieces.");
        var all = strips.SelectMany(strip => strip.Points).ToArray();
        Require(Math.Abs(all.Min(at => at.X) - .15f) < 1e-4 && Math.Abs(all.Max(at => at.X) - .85f) < 1e-4 && Math.Abs(all.Min(at => at.Y) + all.Max(at => at.Y) - 1) < 1e-4, "The word fills the width between the margins and stands in the middle.");
        // An L: its upright is left, and its foot is below.
        var letter = strips[0].Points;
        var middle = (letter.Min(at => at.X) + letter.Max(at => at.X)) / 2;
        Require(letter.Max(at => at.X) < .3f && letter.Where(at => at.X > middle).All(at => at.Y > .5f) && letter.Any(at => at.X < middle && at.Y < .5f), "The word can be read: the L is first and stands on its foot.");
        if (captureDirectory is not null) CaptureWord(captureDirectory, strips);
        // In the middle of a piece the edge is half a width away; only where two lines meet it is farther.
        var distance = Draw(strips, true);
        var middles = strips.SelectMany(strip => strip.Points.Zip(strip.Points.Skip(1), (from, to) => distance((from.X + to.X) / 2, (from.Y + to.Y) / 2)[0])).Order().ToArray();
        Require(middles[0] > .0049f && Math.Abs(middles[middles.Length / 2] - .005f) < 1e-4, $"The lines are 0.01 wide: {middles[0]}, {middles[middles.Length / 2]}.");
        Require(ProceduralTexturePreview.Render(picture, 0, default, 64).Pixels.Any(value => value is > 0 and < 255), "The editor draws it.");
        Require(CompiledPictureCosts.Of(PictureOfWord(), [], ReferencedResources.PictureLines(EffectWith(PictureOfWord(), TextCard()))) is { Cost: not null, Refusal: null }, "The card has a cost.");
    }

    // The picture docs/site/images/word-rim.png.
    private static void CaptureWord(string directory, PictureLineStrip[] strips)
    {
        Directory.CreateDirectory(directory);
        var distance = Draw(strips, true, .05f);
        const int Across = 1280, Down = 400;
        var pixels = new byte[Across * Down * 4];
        for (var y = 0; y < Down; ++y)
            for (var x = 0; x < Across; ++x)
            {
                var d = distance((x + .5f) / Across, .5f + (y + .5f - Down / 2) / Across)[0];
                var (light, rim, core) = (MathF.Pow(Math.Clamp(1 + d / .05f, 0, 1), 3) * .6f, Math.Clamp((d + .0008f) / .0008f, 0, 1), Math.Clamp((d - .0022f) / .0008f, 0, 1));
                float[] colour = [1, .38f, .06f];
                for (var lane = 0; lane < 3; ++lane)
                {
                    var value = Math.Max(colour[lane] * light, .02f);
                    value += (colour[lane] - value) * rim;
                    value += (1 - value) * core;
                    pixels[(y * Across + x) * 4 + 2 - lane] = (byte)(MathF.Pow(value, 1 / 2.2f) * 255);
                }
                pixels[(y * Across + x) * 4 + 3] = 255;
            }
        using var bitmap = ProceduralPictureFile.ToBitmap(new(Across, Down, pixels, false));
        ((Avalonia.Media.Imaging.Bitmap)bitmap).Save(Path.Combine(directory, "word-rim.png"), Avalonia.Media.Imaging.PngBitmapEncoderOptions.Default);
    }

    // An arrow in space: three views, three pictures.
    private static void Sides()
    {
        var bent = Spline("[{\"position\":[0,0,0]},{\"position\":[4,1,2]}]", closed: false);
        (float, float)[] Ends(string from) => [.. StripsOf(PictureOfWord(Set("seenFrom", "string", from), Set("margin", "float", 0f)), bent).Single().Points.Select(at => (MathF.Round(at.X, 4), MathF.Round(at.Y, 4)))];
        Require(Ends("front").SequenceEqual([(0, .625f), (1, .375f)]), "From the front: across is X, up is Y.");
        Require(Ends("side").SequenceEqual([(0, .75f), (1, .25f)]), "From the side: across is Z, up is Y.");
        Require(Ends("top").SequenceEqual([(0, .75f), (1, .25f)]), "From above: across is X, up is Z.");
        // A closed curve seen from its edge is one line.
        Require(StripsOf(PictureOfWord(Set("seenFrom", "string", "top")), Spline(Square)).Single() is { Closed: false }, "A flat curve from its edge is a line.");
    }

    private static void PointSetRefusals()
    {
        void Both(GraphNodeSnapshot picture, GraphNodeSnapshot source, params string[] words)
        {
            foreach (var word in words)
            {
                Refused(() => SpawnableGroupPackage.Compile(EffectWith(picture, source)), word);
                Refused(() => StripsOf(picture, source), word);
            }
        }
        Both(PictureOfWord(Set("pointSet", "string", "")), TextCard(), "'Rim'", "none is chosen. Choose one");
        Both(PictureOfWord(Set("pointSet", "string", "Wrod")), TextCard(), "'Rim'", "'Wrod'", "does not have it. Choose another one.");
        Both(PictureOfWord(), TextCard("outline"), "'Rim'", "'Word'", "no curves. Use a Text with Points set to Curves");
        Both(PictureOfWord(), Card(PointSetTable.EngineSplineKind, "Rail"), "'Rim'", "'Word'", "comes from the game", "Use a Procedural Spline");
        Both(PictureOfWord(Set("margin", "float", .5f)), TextCard(), "the margin is 0.5; it is 0 to 0.45");
        Both(PictureOfWord(Set("seenFrom", "string", "side")), Spline("[{\"position\":[0,0,0]},{\"position\":[1,0,0]}]", false), "have no length. Change Seen from");
        // A zigzag has a corner at each knot: nothing can be left out.
        var zigzag = "[" + string.Join(',', Enumerable.Range(0, 5000).Select(at => $"{{\"position\":[{at % 100},{at / 100 * 2 + at % 2},0]}}")) + "]";
        Both(PictureOfWord(), Spline(zigzag, false), "'Rim'", "'Word'", "pieces of line, and one node can have 4096. Divide the text", "picture-line-pieces");
        // A picture that helps to make the Point Sets cannot read one.
        Refused(() => ProceduralTexturePreview.Key(PictureOfWord()), "cannot: it helps to make the Point Sets");
    }

    private static void SavedSource()
    {
        var picture = PictureOfWord(Set("seenFrom", "string", "top"), Set("margin", "float", .2f), Set("width", "float", .03f));
        var read = ProceduralResourceSchema.ReadEffective(picture);
        Require(read.Operations.Single().LinesFrom == new PictureLineSource(Word, PictureLineSource.Top, .2f, .03f), "The node says where its lines come from.");
        var again = ProceduralResourceSchema.ReadEffective(ProceduralPixelGraph.WithRecipe(picture with { ChildGraph = null, Parameters = null }, read));
        Require(again.Operations.Single().LinesFrom == read.Operations.Single().LinesFrom, "An edit of the picture keeps it.");
        Require(ProceduralResourceSchema.ReadEffective(Picture()).Operations.Single().LinesFrom is null, "A drawn picture has none.");
    }
}
