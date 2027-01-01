using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;

namespace LiberaFx.Services.Preview;

/// <summary>The value of one line of a Code node at a time of the timeline.</summary>
internal interface ILineValue : IDisposable
{
    double[]? At(double seconds);
}

/// <summary>
/// #612: what a line of a Code node gives in the graph of a picture. Core calculates it with the program that the picture would have for it. A pixel has a value and a picture has not, so only a line
/// that is the same for every pixel has one: nothing that reads the UV, a texture, the last picture, the surface or a particle.
/// </summary>
internal sealed class PictureValue : ILineValue
{
    private static readonly HashSet<PixelStepKind> OfAPixel =
    [
        PixelStepKind.TextureSample, PixelStepKind.LastPicture, PixelStepKind.SpriteFlipbook, PixelStepKind.SpriteFlipbookUv, PixelStepKind.SpriteTime, PixelStepKind.DepthFade, PixelStepKind.CameraFade,
        PixelStepKind.Particle, PixelStepKind.ParticleParam, PixelStepKind.Fresnel, PixelStepKind.SurfaceNormal, PixelStepKind.BendNormal, PixelStepKind.ExposureCompensation, PixelStepKind.PixelSize
    ];
    private readonly ProceduralPixelEvaluator _program;
    private readonly int _width;

    private PictureValue(ProceduralPixelEvaluator program, int width) => (_program, _width) = (program, width);

    /// <param name="level">The graph of the text. An input has the value that stands in the text.</param>
    public static PictureValue? Create(GraphSnapshot level, Guid node, string? port)
    {
        try
        {
            var type = GraphPolymorphism.Resolve(level).GetValueOrDefault(node)?.GetOutputPortType(port);
            level = RerouteLowering.Lower(level with { Code = null, Nodes = [.. level.Nodes, Make("GroupOutputVector4", Result)], Connections = [.. level.Connections.Where(wire => wire.TargetNodeId != Result), new(node, Result, null, port)] });
            var into = level.Connections.ToLookup(wire => wire.TargetNodeId);
            var needed = new HashSet<Guid>();
            var open = new Stack<Guid>([Result]);
            while (open.TryPop(out var id))
                if (needed.Add(id)) foreach (var wire in into[id]) open.Push(wire.SourceNodeId);
            var card = Make("GraphGroup", Guid.NewGuid()) with { ChildGraph = new([.. level.Nodes.Where(item => needed.Contains(item.Id)).Select(item => item with { ExpressionOwner = null })], [.. level.Connections.Where(wire => needed.Contains(wire.TargetNodeId))]) };
            var end = Make(ProceduralPixelGraph.ResultKind, Guid.NewGuid());
            var picture = Make("ProceduralMaterial", Guid.NewGuid()) with { ChildGraph = new([card, end], [new(card.Id, end.Id, "color", GroupBoundarySchema.OutputPortId(Result))]) };
            var recipe = ProceduralPixelProgram.Recipe(picture);
            var program = PixelProgramCompiler.Compile("ProceduralMaterial", recipe, picture, Array.Empty<GraphConnectionSnapshot>().ToLookup(wire => wire.TargetNodeId));
            if (!IsOne(program)) return null;
            return new(new(program.Encode("ProceduralMaterial", recipe), new float[ProceduralPixelEvaluator.ParticleValues]), type switch { "Float" or "Int32" or "Bool" => 1, "FloatX2" => 2, "FloatX3" => 3, _ => 4 });
        }
        // What is wrong with the picture is said by itself.
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or KeyNotFoundException or ArgumentException or DllNotFoundException or EntryPointNotFoundException) { return null; }
    }

    private static readonly Guid Result = new("b6a53b7f-1d0e-4c53-8f5c-6d2f0d6f7a41");

    private static GraphNodeSnapshot Make(string kind, Guid id) => GraphNodeDefinition.Find(new(kind)) is { } own ? new(id, own.Kind, own.Name, 0, 0, own.PortType, own.PortCategory)
        : throw new InvalidOperationException($"There is no node {kind}.");

    // The program starts with the UV in a register. One that is read before a step has written it is the UV.
    private static bool IsOne(PixelProgram program)
    {
        var written = new HashSet<int>();
        bool IsUv(int source) => source >= 0 && source != PixelProgram.NoInput && !written.Contains(source);
        foreach (var step in program.Steps)
        {
            if (OfAPixel.Contains(step.Kind) || IsUv(step.A) || IsUv(step.B) || IsUv(step.C) || IsUv(step.D)) return false;
            written.Add(step.Destination);
        }
        return !IsUv(program.Output);
    }

    public double[]? At(double seconds)
    {
        var rgba = new float[4];
        try { _program.Sample(0, 0, double.IsFinite(seconds) ? seconds : 0, rgba); }
        catch (InvalidDataException) { return null; }
        return [.. rgba.Take(rgba.Distinct().Count() == 1 ? 1 : _width).Select(value => (double)value)];
    }

    public void Dispose() => _program.Dispose();
}
