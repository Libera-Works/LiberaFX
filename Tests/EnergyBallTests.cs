using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Samples;

/// <summary>
/// #410: the sample ProceduralEnergyBall as the runtime draws its material on the ball of the preview, over its whole loop: a bright line inside
/// the edge, light that falls to nothing at the edge without a border, and a middle that one can look through. A folder gets the pictures.
/// </summary>
internal static class EnergyBallTests
{
    private const int Size = 256, Seconds = 63; // the two reads of the clouds repeat after 9 s and 7 s

    public static void Run(string? directory = null)
    {
        var graph = ParticleSamples.Create(ParticleSamples.EnergyBallName);
        Require(!graph.AutoDestroyWhenIdle && graph.Nodes.Count(node => node.Kind.Value == DirectDrawSchema.KindName) == 1, "The energy ball is one draw that loops.");
        var clouds = ProceduralTexturePreview.Render(Node(graph, "Clouds"), 0, default, 256, asInput: true);
        var material = Node(graph, "Rim material");
        var pictures = Enumerable.Range(0, 8).Select(step => step * .37 + step / 7 * 40).Append(Seconds)
            .Select(time => (Time: time, Frame: ProceduralTexturePreview.Render(material, time, default, Size, [clouds]))).ToArray();
        foreach (var (time, frame) in pictures)
        {
            if (directory is not null) File.WriteAllBytes(Path.Combine(directory, $"energy-ball-{time:00.00}.png"), ProceduralPictureFile.ToPng(frame));
            // Light by the way from the middle (0) to the edge of the ball (1), and the largest step from one pixel to the next.
            var (sums, counts, border) = (new double[50], new int[50], 0);
            for (var y = 0; y < Size; y++)
                for (var x = 0; x < Size; x++)
                {
                    var way = Math.Sqrt(Math.Pow(x + .5 - Size / 2, 2) + Math.Pow(y + .5 - Size / 2, 2)) / (Size / 2);
                    if (way >= 1) continue;
                    var blue = frame.Pixels[(y * Size + x) * 4];
                    (sums[(int)(way * 50)], counts[(int)(way * 50)]) = (sums[(int)(way * 50)] + blue, counts[(int)(way * 50)] + 1);
                    if (way > .99) border = Math.Max(border, blue);
                }
            var light = sums.Zip(counts, (sum, count) => sum / Math.Max(count, 1)).ToArray();
            var brightest = Array.IndexOf(light, light.Max()) / 50.0;
            Require(brightest is > .78 and < .94 && light.Max() > 130, $"{time:0.00} s: the line is inside the edge ({brightest:0.00} of the way, light {light.Max():0}).");
            Require(border < 30, $"{time:0.00} s: the edge of the ball does not show (light {border}).");
            Require(light.Take(25).Max() < 60, $"{time:0.00} s: the middle is clear (light {light.Take(25).Max():0}).");
        }
        Require(pictures[0].Frame.Pixels.Zip(pictures[^1].Frame.Pixels).All(pair => Math.Abs(pair.First - pair.Second) <= 2), "The energy ball begins again without a jump.");
        Require(pictures[0].Frame.Pixels.Zip(pictures[1].Frame.Pixels).Count(pair => Math.Abs(pair.First - pair.Second) > 20) > 500, "The energy ball moves.");
        Console.WriteLine("energy ball: ok");
    }

    private static GraphNodeSnapshot Node(GraphSnapshot graph, string name) => graph.Nodes.Single(node => node.Name == name);

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
