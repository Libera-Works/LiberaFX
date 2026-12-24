using System.Globalization;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

/// <summary>
/// placed-pictures.txt and its packages (--effect-node-fixtures): pairs of plays that must give the same picture. Unreal's
/// Libera.Runtime.PlacedPictures, Unity's LiberaPlacedPicturesVerification and Godot's placed_pictures_smoke draw them.
///   #377 a bundled effect with Point Sets, topologies or constraints: alone, its owner at <see cref="Place"/>, and in an Effect
///        node whose Matrix is that place, the owner at the origin. EffectNodePlayTests compares the CPU particles of such plays.
///   #408 the half transparent trail of one GPU particle, near the origin and 1000 m away on X and Z: far-ribbon placed there by
///        its Effect node, far-points simulated there, so that its points themselves have large coordinates. A pixel that two
///        neighbouring pieces both leave out or both draw is a dot in the ribbon.
/// Lines: "case NAME STEPS METRES X Y Z" (the height of the picture and where it looks, from where the effect stands), then two of
/// "play FILE OWNER(X Y Z) STANDS(X Y Z) GPU..." (Unity binds each GPU Particle by its node id). In the effect's axes and metres.
/// </summary>
internal static class PlacedPicturesFixture
{
    public const string List = "placed-pictures.txt";
    private static readonly double[] Origin = [0, 0, 0], Place = [30, 2, -20], Far = [1000, 0, 1000];

    private static readonly (string Sample, int Steps, double Metres, double[] Look)[] Samples =
    [
        ("DirectRubberBand", 60, 3, [0, -0.1, 0]),   // a Point Set whose points a constraint holds, joined by a topology
        ("CpuGlowTrails", 90, 5, [0, 1, 0]),         // particles along a Point Set's curve, and their trails
        ("CpuConstraintRope", 90, 3, [-1, -0.4, 0]),
        ("CpuConstraintCloth", 90, 2.4, [0, -0.1, 0]),
        ("GpuPointSetBand", 90, 6, [0.8, 1.8, 0])    // GPU particles on a Point Set
    ];

    public static void Write(string directory)
    {
        var lines = new List<string>();
        void Play(string file, GraphSnapshot graph, double[] owner, double[] stands)
        {
            File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
            lines.Add(string.Join(' ', [$"play {file}", .. owner.Concat(stands).Select(Text), .. ScopeDrawsFixture.GpuIds(graph).Select(id => id.ToString("D"))]));
        }
        void Case(string name, int steps, double metres, double[] look) =>
            lines.Add(string.Join(' ', ["case", name, Text(steps), Text(metres), .. look.Select(Text)]));

        var trail = Memory("far-ribbon.lfxproj", Trail(Origin));
        Case("far-ribbon", 90, 3.6, Origin);
        Play("far-ribbon-near.lfxp", EffectNodePlayTests.At(trail, EffectNodePlayTests.Translation(Origin)), Origin, Origin);
        Play("far-ribbon-far.lfxp", EffectNodePlayTests.At(trail, EffectNodePlayTests.Translation(Far)), Origin, Far);
        Case("far-points", 90, 3.6, Origin);
        Play("far-points-near.lfxp", Trail(Origin), Origin, Origin);
        Play("far-points-far.lfxp", Trail(Far), Origin, Far);
        foreach (var (sample, steps, metres, look) in Samples)
        {
            var effect = EffectNodeAssets.Load(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", sample + ".lfxproj"));
            effect = effect with { Root = (effect.Root with { WarmupTime = 0, AutoDestroyWhenIdle = false }).Alike() };
            Case(sample, steps, metres, look);
            Play(sample + "-alone.lfxp", effect.Root, Place, Place);
            Play(sample + "-placed.lfxp", EffectNodePlayTests.At(effect, EffectNodePlayTests.Translation(Place)), Origin, Place);
        }
        File.WriteAllLines(Path.Combine(directory, List), lines);
    }

    private static string Text(double value) => value.ToString(CultureInfo.InvariantCulture);
    private static EffectNodeAssets.LoadedEffect Memory(string file, GraphSnapshot graph) => new(Path.GetFullPath(file), graph, "1", []);

    // One GPU particle on a winding way around a place, a trail of 80 points 0.24 m wide.
    private static GraphSnapshot Trail(double[] around)
    {
        var state = new GpuEditorState();
        state = state with
        {
            ResourceAssetPaths = state.Program.Resources.ToDictionary(resource => resource.Id, _ => "builtin:white"),
            Program = state.Program with
            {
                Capacity = 1, InitialBurst = 1, SpawnRate = 0,
                Kernels =
                [
                    GpuDsl.Compile($"@Position = float3({Text(around[0])}, {Text(around[1])}, {Text(around[2])}); @Velocity = float3(0, 0, 0); @Lifetime = 1000; @Size = float2(0.06, 0.06); @Color = float4(0.9, 0.6, 0.3, 0.5);",
                        "spawn", KernelStage.Spawn),
                    GpuDsl.Compile($"@Position = float3({Text(around[0])} + 1.3 * sin(2.1 * @Age), {Text(around[1])} + 1.2 * sin(3.3 * @Age + 0.5), {Text(around[2])} + 0.5 * cos(1.7 * @Age));", "update", KernelStage.Update)
                ]
            }
        };
        var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == "GpuParticle");
        var id = Guid.NewGuid();
        var particle = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "Trail", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, 1)], [])));
        var rule = FinishFixtures.Node(TopologyLayer.TrailKind.Value, FinishFixtures.Parameter("points", "int", 80),
            FinishFixtures.Parameter("maxAge", "float", 1.2), FinishFixtures.Parameter("tailWidth", "float", 1), FinishFixtures.Parameter("tailAlpha", "float", 1));
        // An effect that never reads its owner stands at the world origin, wherever its Effect node is.
        var owner = FinishFixtures.Node("OwnerMatrix");
        return Around(RibbonTestGraphs.Direct(TopologyLayerTests.GpuParticles(rule, 1, new GraphSnapshot([owner, particle], [new(owner.Id, id, "drawMatrix", "value")]))), around);
    }

    // The Fixed boxes of the renderers stand around the place.
    private static GraphSnapshot Around(GraphSnapshot graph, double[] place) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node =>
        {
            var parameters = node.Parameters ?? [];
            if (parameters.Any(item => item.Id == RendererBounds.ModeParameterId))
                parameters = [.. parameters.Where(item => item.Id != RendererBounds.CenterParameterId),
                    FinishFixtures.Parameter(RendererBounds.CenterParameterId, "vector3", place)];
            return node with { Parameters = parameters, ChildGraph = node.ChildGraph is { } child ? Around(child, place) : null };
        })]
    };
}
