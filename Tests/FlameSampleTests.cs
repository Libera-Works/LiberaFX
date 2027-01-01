using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

/// <summary>
/// #357: the pixels of the samples DarkFlame and ToonFlame over their whole loop, drawn by the preview's native runtime. The user saw a
/// flame that split at its base like two legs, so the lower half has no gap and no bright rim inside at any time.
/// </summary>
internal static class FlameSampleTests
{
    private const int Size = 128;
    // The steps scroll by whole turns in this time, so the picture repeats.
    private const double Step = .05, Seconds = 3;

    public static void Run()
    {
        Detector();
        Look(TestGraphs.Picture("ToonFlame", "Flame picture"), "toon", rimLimit: 0);
        // A frayed edge has single bright pixels between dark ones. Before the refinement a rim of up to 116 pixels ran inside.
        Look(TestGraphs.Picture("DarkFlame", "Flame picture"), "soft", rimLimit: 12);
        // Four small flames in one picture, two by two.
        Look(TestGraphs.Picture("DarkFlame", "Small flame picture"), "small soft", rimLimit: 30, across: 2);
        Look(TestGraphs.Picture("ToonFlame", "Small flame picture"), "small toon", rimLimit: 12, across: 2);
        Effects();
        Embers();
        Console.WriteLine("flame samples: ok");
    }

    private static void Look(ProceduralRecipe recipe, string name, int rimLimit, int across = 1)
    {
        // The soft ones fade out at their base, so their colours are read before that. The toon ones are read as they are shown.
        var colours = Array.FindIndex([.. recipe.Operations], op => op.Kind == ProceduralResourceSchema.ColorRampKind) + 1;
        var node = Texture(name.EndsWith("soft") ? recipe with { OutputRegister = (uint)colours } : recipe);
        var problems = new string?[(int)Math.Round(Seconds / Step)];
        Parallel.For(0, problems.Length, at =>
        {
            var frame = ProceduralTexturePreview.Render(node, at * Step, default, Size * across);
            for (var one = 0; one < across * across; ++one)
            {
                var picture = Read(frame, one % across * Size, one / across * Size);
                var (gap, rim) = Inside(picture);
                if (gap > 0 || rim > rimLimit) problems[at] = $"{at * Step:0.00} s, flame {one + 1}: {gap} pixels of a gap, {rim} of a bright rim";
                else if (!Stands(picture)) problems[at] = $"{at * Step:0.00} s, flame {one + 1}: the flame stands on its head";
            }
        });
        Require(problems.All(item => item is null), $"The lower half of the {name} flame stays filled. " + string.Join("; ", problems.Where(item => item is not null)));
        // The top edge of the sprite cuts nothing off.
        Require(Enumerable.Range(0, problems.Length).All(at => ProceduralTexturePreview.Render(Texture(recipe), at * Step, default, 64).Pixels.Take(64 * 4).All(value => value < 26)), $"The {name} flame ends below the top edge.");
        var start = ProceduralTexturePreview.Render(Texture(recipe), 0, default, Size).Pixels;
        var end = ProceduralTexturePreview.Render(Texture(recipe), Seconds, default, Size).Pixels;
        Require(start.Zip(end).Count(pair => Math.Abs(pair.First - pair.Second) > 2) < start.Length / 1000, $"The {name} flame repeats after {Seconds} s.");
    }

    // The small flames have a picture of their own that costs much less.
    private static void Effects()
    {
        foreach (var name in new[] { "DarkFlame", "ToonFlame" })
        {
            var graph = BundledSamples.Open(name);
            foreach (var (picture, layer) in new[] { ("Flame picture", "Flame"), ("Small flame picture", "Small flames") })
            {
                var material = graph.Connections.Single(edge => edge.SourceNodeId == graph.Nodes.Single(node => node.Name == picture).Id).TargetNodeId;
                Require(graph.Connections.Where(edge => edge.SourceNodeId == material).All(edge => graph.Nodes.Single(node => node.Id == edge.TargetNodeId).Name.StartsWith(layer, StringComparison.Ordinal)), name + ": " + layer + " shows " + picture + ".");
            }
            Require(!graph.AutoDestroyWhenIdle && graph.Nodes.Count(node => node.Kind.Value == "CpuParticle") == (name == "ToonFlame" ? 4 : 5), name + " loops and has its layers.");
        }
    }

    // The toon embers are discs: they were squares with a hole once, because the steps before and after the edge were exchanged.
    private static void Embers()
    {
        var picture = ProceduralTexturePreview.Render(Texture(TestGraphs.Picture("ToonFlame", "Embers material")), 0, default, 64).Pixels;
        for (var y = 0; y < 64; ++y)
            for (var x = 0; x < 64; ++x)
            {
                var (distance, alpha) = (Math.Sqrt((x - 31.5) * (x - 31.5) + (y - 31.5) * (y - 31.5)) / 32, picture[(y * 64 + x) * 4 + 3]);
                Require(distance < .75 ? alpha > 250 : distance < .97 || alpha < 5, $"The toon ember is a disc: opacity {alpha} at {distance:0.00} of the way to its rim.");
            }
    }

    private enum Part { Outside, Middle, Dark, Bright }

    // The first row is the top of the picture.
    private static Part[,] Read(ProceduralTexturePreviewFrame frame, int left, int top)
    {
        var parts = new Part[Size, Size];
        for (var y = 0; y < Size; ++y)
            for (var x = 0; x < Size; ++x)
            {
                var at = ((y + top) * frame.Width + x + left) * 4;
                var (red, alpha) = (frame.Pixels[at + 2], frame.Pixels[at + 3]);
                parts[y, x] = alpha < 128 ? Part.Outside : red > .8 * alpha ? Part.Bright : red < .2 * alpha ? Part.Dark : Part.Middle;
            }
        return parts;
    }

    // Pixels of the lower half that are outside the flame, or bright, with the dark core of the flame to the left, to the right and above.
    private static (int Gap, int Rim) Inside(Part[,] picture)
    {
        var flame = Largest(picture);
        bool Core(int y, int x) => flame[y, x] && picture[y, x] == Part.Dark;
        var (gap, rim) = (0, 0);
        var above = new bool[Size];
        for (var y = 0; y < Size - Size / 16; ++y)
        {
            var dark = Enumerable.Range(0, Size).Where(x => Core(y, x)).ToArray();
            foreach (var x in dark) above[x] = true;
            if (y < Size / 2 || dark.Length == 0) continue;
            for (var x = dark[0]; x <= dark[^1]; ++x)
            {
                if (!above[x]) continue;
                if (picture[y, x] == Part.Outside) ++gap;
                if (picture[y, x] == Part.Bright) ++rim;
            }
        }
        return (gap, rim);
    }

    // More of the flame is in the lower half of its picture than in the upper one.
    private static bool Stands(Part[,] picture)
    {
        int Filled(int from, int to) => Enumerable.Range(from, to - from).Sum(y => Enumerable.Range(0, Size).Count(x => picture[y, x] != Part.Outside));
        return Filled(Size / 2, Size) > Filled(0, Size / 2);
    }

    // The largest connected piece, without the pieces that fly around it.
    private static bool[,] Largest(Part[,] picture)
    {
        var seen = new bool[Size, Size];
        var best = new List<(int Y, int X)>();
        for (var y = 0; y < Size; ++y)
            for (var x = 0; x < Size; ++x)
            {
                var piece = new List<(int Y, int X)>();
                void Visit(int toY, int toX)
                {
                    if (toY is < 0 or >= Size || toX is < 0 or >= Size || seen[toY, toX] || picture[toY, toX] == Part.Outside) return;
                    seen[toY, toX] = true;
                    piece.Add((toY, toX));
                }
                Visit(y, x);
                for (var at = 0; at < piece.Count; ++at)
                {
                    var (fromY, fromX) = piece[at];
                    Visit(fromY + 1, fromX); Visit(fromY - 1, fromX); Visit(fromY, fromX + 1); Visit(fromY, fromX - 1);
                }
                if (piece.Count > best.Count) best = piece;
            }
        var flame = new bool[Size, Size];
        foreach (var (y, x) in best) flame[y, x] = true;
        return flame;
    }

    // The check itself: it finds two legs, a closed hole and a rim, and accepts a filled shape with a rim around it.
    private static void Detector()
    {
        Part[,] Shape(Part inner, int from, int to)
        {
            var picture = new Part[Size, Size];
            for (var y = 20; y < Size; ++y)
                for (var x = 30; x < 98; ++x)
                    picture[y, x] = y >= from && y < to && x is >= 60 and < 68 ? inner : x is < 34 or >= 94 || y < 24 ? Part.Bright : Part.Dark;
            return picture;
        }
        Require(Inside(Shape(Part.Dark, 80, Size)) == (0, 0), "A filled flame with a rim around it is fine.");
        Require(Inside(Shape(Part.Outside, 80, Size)).Gap > 0 && Inside(Shape(Part.Outside, 80, 90)).Gap == 80, "Two legs and a hole are gaps.");
        Require(Inside(Shape(Part.Bright, 80, 90)) == (0, 80), "A bright line inside is a rim.");
    }

    private static GraphNodeSnapshot Texture(ProceduralRecipe recipe)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == "ProceduralTexture");
        return ProceduralGraph.WithRecipe(new(Guid.NewGuid(), definition.Kind, "Flame", 0, 0, definition.PortType, definition.PortCategory), recipe, ownStages: false);
    }

    private static void Require(bool value, string message)
    {
        if (!value) throw new InvalidOperationException(message);
    }
}
