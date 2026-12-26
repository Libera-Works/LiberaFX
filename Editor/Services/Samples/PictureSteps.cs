using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;

namespace LiberaFx.Services.Samples;

/// <summary>Writes the steps of a sample's picture or material, each with a name and an id that stays the same.</summary>
internal sealed class PictureSteps(byte look)
{
    private readonly List<ProceduralPixelOperation> operations = [];
    private readonly List<(int First, string Title, string Text)> blocks = [];

    /// <summary>From here on, new steps belong to this block: a comment frame in the graph (<see cref="Framed"/>).</summary>
    public void Block(string title, string text) => Block(operations.Count, title, text);

    /// <summary>For steps that are made elsewhere: the number of steps before this block.</summary>
    public void Block(int first, string title, string text) => blocks.Add((first, title, text));

    /// <summary>
    /// The node of these steps with its graph in blocks (#358), side by side from left to right. A graph of a picture has no named
    /// reroutes, so the values go from block to block by wire; each step only reads earlier ones, so every wire goes to the right.
    /// </summary>
    public GraphNodeSnapshot Framed(GraphNodeSnapshot node)
    {
        if (blocks.Count == 0) return node;
        var graph = node.ChildGraph!;
        var definition = GraphNodeDefinition.Find(GraphNodeKind.Comment)!;
        var comments = blocks.Select(block => new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, block.Title, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new("text", "string", System.Text.Json.JsonSerializer.SerializeToElement(block.Text))])).ToArray();
        // The nodes stand in the order of the steps, and the Result is the last one.
        var frames = graph.Nodes.Select((item, at) => (item.Id, Frame: comments[Math.Max(0, blocks.FindLastIndex(block => block.First <= at))].Id)).ToDictionary(item => item.Id, item => item.Frame);
        var nodes = SnapshotLayout.Arrange([.. graph.Nodes, .. comments], graph.Connections, frames);
        var left = 0d;
        foreach (var comment in comments)
        {
            var frame = nodes.Single(item => item.Id == comment.Id);
            var (x, y) = (left - frame.X, -frame.Y);
            nodes = [.. nodes.Select(item => item.Id == frame.Id || frames.GetValueOrDefault(item.Id) == frame.Id ? item with { X = item.X + x, Y = item.Y + y } : item)];
            left += frame.Parameters!.Single(value => value.Id == "width").Value.GetDouble() + 120;
        }
        return node with { ChildGraph = graph with { Nodes = nodes } };
    }

    public uint Add(uint kind, string name, uint[] inputs, float[]? values = null, string? mode = null, uint seed = 1, GpuCurveData? curve = null)
    {
        var op = ProceduralResourceSchema.CreatePixel(kind, 0) with { Name = name, Seed = seed, Id = new Guid(operations.Count + 1, 0x357, 0, 0, 0, 0, 0, 0, 0, 0, look) };
        values?.CopyTo(op.Values, 0);
        if (mode is not null) op = op with { Mode = Array.IndexOf(ProceduralResourceSchema.PixelMode(kind)!.Value.Names, mode) };
        if (curve is not null) op = op with { Curve = curve };
        if (NoiseCard.Has(kind)) op = op with { Stretch = op.Values[0] != op.Values[1] };
        for (var input = 0; input < inputs.Length; ++input) op = ProceduralResourceSchema.WithPixelInput(op, input, inputs[input]);
        operations.Add(op);
        return (uint)operations.Count;
    }
    public uint Curve(string name, uint input, params (double In, double Out)[] keys) =>
        Add(ProceduralResourceSchema.CurveKind, name, [input], curve: Smooth(keys));
    public uint Noise(string name, string kind, uint uv, float across, float up, uint seed, float octaves = 1, float gain = .5f) =>
        Add(ProceduralResourceSchema.NoiseKind, name, [uv], [across, up, 0, 0, octaves, gain], kind, seed);
    public uint Displace(string name, uint picture, uint map, uint mask, float strength, float degrees) =>
        Add(ProceduralResourceSchema.DisplaceKind, name, [picture, map, mask], [strength, degrees]);
    public uint Ramp(string name, uint input, (float At, float Red, float Green, float Blue, float Alpha)[] keys, string between)
    {
        var ramp = Add(ProceduralResourceSchema.ColorRampKind, name, [input], mode: between);
        operations[^1] = PictureColorRamp.Write(operations[^1], keys.Select(key => new PictureColorKey(key.At, key.Red, key.Green, key.Blue, key.Alpha)), operations[^1].Mode);
        return ramp;
    }
    /// <summary>The distance to the edge of these strips, baked; output n is that of set n, output 4 all four.</summary>
    public uint DistanceToLines(string name, uint uv, float reach, IEnumerable<PictureLineStrip> strips, string corners = "sharp")
    {
        var lines = Add(ProceduralResourceSchema.LinesKind, name, [uv], [reach], corners);
        operations[^1] = operations[^1] with { Strips = [.. strips] };
        return lines;
    }
    /// <summary>This picture with an opacity from 0 to 1 (#548): a smooth curve or a sum goes a little further, and the engines keep that.</summary>
    public uint Opaque(uint picture) =>
        Add(ProceduralResourceSchema.ClampKind, "Opacity 0 to 1", [picture, 0, Add(1, "Opacity: at most 1", [], [1000, 1000, 1000, 1])]);
    public ProceduralRecipe Result(uint output, int resolution) =>
        ProceduralResourceSchema.Default("ProceduralTexture") with { Operations = [.. operations], OutputRegister = output, Resolution = resolution };

    /// <summary>Straight lines between the points; `steps`: the value of a point holds until the next one.</summary>
    public uint Lines(string name, uint input, bool steps, params (double In, double Out)[] keys) => Add(ProceduralResourceSchema.CurveKind, name, [input],
        curve: new() { Keys = [.. keys.Select(key => new GpuCurveKey(key.In, key.Out, Interpolation: steps ? 2 : 1))] });

    /// <summary>The value again from 0 to 1 in each whole step: the place inside one of several tiles.</summary>
    public uint Again(string name, uint input) => Add(ProceduralResourceSchema.CurveKind, name, [input], mode: "repeat",
        curve: new() { Keys = [new(0, 0, Interpolation: 1), new(1, 1, Interpolation: 1)] });

    /// <summary>A value that the particle's Update gives to the material by this name (Set Material Param).</summary>
    public uint ParticleValue(string name, int width = 1)
    {
        var value = Add(38, name, []);
        operations[^1] = operations[^1] with { ParameterName = name, ParameterWidth = width };
        return value;
    }

    /// <summary>A texture that a material reads at a place of its own.</summary>
    public uint Texture(string name, uint uv, int slot = 0) => Add(30, name, [uv], [slot]);

    public ProceduralRecipe Material(uint output, string blend) =>
        ProceduralResourceSchema.Default("ProceduralMaterial") with { Operations = [.. operations], OutputRegister = output, Blend = blend, DoubleSided = true };

    // A curve through these points without corners: each slope is that of the line between the neighbours.
    private static GpuCurveData Smooth((double In, double Out)[] keys)
    {
        double Slope(int at)
        {
            var (from, to) = (keys[Math.Max(0, at - 1)], keys[Math.Min(keys.Length - 1, at + 1)]);
            return (to.Out - from.Out) / (to.In - from.In);
        }
        return new() { Keys = [.. keys.Select((key, at) => new GpuCurveKey(key.In, key.Out, Slope(at), Slope(at)))] };
    }
}
