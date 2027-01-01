using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

/// <summary>
/// #420 several renderers in one CPU Particle or Direct Draw, written by --effect-node-fixtures.
/// many-renderers.lfxp is a picture for the engines (beside scope-draws.lfxp, seen from above), still, without a Signal:
///   "Two sprites" (z = 3): a red square of 2 m at x = -1 and a green one of 1 m at x = 1.5;
///   "Sprite and model" (z = -2): a red square of 2 m at x = -1 and a blue box of 1 m at x = 1.5.
/// many-renderers-gpu.lfxp (#562) is the same picture from cards that run on the GPU, with a card that has no renderer; trail-lights-gpu.lfxp is the
/// sample CpuTrailLights the same way (a sprite, a ribbon and a light in one card).
/// many-renderers-owner.lfxp and many-renderers-owner-gpu.lfxp: the same picture, drawn by the Owner Matrix (units.py); in the others nothing follows
/// the owner. Each shape is a system of its own there: the Position that a card gives is a place in the world, which no owner moves.
/// many-renderers-kinds.lfxp is for Core: two renderers of every kind in one system, once in a CPU Particle and once in a
/// Direct Draw.
/// </summary>
internal static class ManyRenderersFixture
{
    public const string File = "many-renderers.lfxp", KindsFile = "many-renderers-kinds.lfxp", GpuFile = "many-renderers-gpu.lfxp", GpuSampleFile = "trail-lights-gpu.lfxp",
        OwnerFile = "many-renderers-owner.lfxp", OwnerGpuFile = "many-renderers-owner-gpu.lfxp";
    public const double SecondX = 1.5, SpritesZ = 3, ModelZ = -2;
    public static readonly string[] Kinds =
        ["CpuParticleSpriteDraw", "CpuParticleModelDraw", "CpuParticleMetaballRenderer", DecalRenderer.TypeName, LightRenderer.TypeName];
    private static readonly double[] Red = [1, 0, 0, 1], Green = [0, 1, 0, 1], Blue = [0, 0, 1, 1];

    public static void Write(string directory)
    {
        var picture = Picture();
        foreach (var (file, graph) in new[] { (File, Picture()), (KindsFile, AllKinds()),
                     (OwnerFile, ByOwner()), (OwnerGpuFile, OnGpu(ByOwner())),
                     (GpuFile, OnGpu(picture with { Nodes = [.. picture.Nodes, Particles("No renderer", ModelZ)] })),
                     (GpuSampleFile, OnGpu(Services.Samples.ParticleSamples.Create(Services.Samples.ParticleSamples.CpuTrailLights))) })
        {
            GraphValidator.ValidateDocument(graph);
            System.IO.File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        }
    }

    private static GraphNodeSnapshot Card(string kind, double[] color, string sizePort, double[] size, double? z)
    {
        var card = NewCard(kind);
        card = ScopeDrawsFixture.Output(card, "color", FinishFixtures.Node("Color", FinishFixtures.Parameter("value", "color", color)));
        card = ScopeDrawsFixture.Output(card, sizePort,
            FinishFixtures.Node(size.Length == 2 ? "FloatX2" : "FloatX3", FinishFixtures.Parameter("value", size.Length == 2 ? "vector2" : "vector3", size)));
        return z is not { } row ? card
            : ScopeDrawsFixture.Output(card, "position", FinishFixtures.Node("FloatX3", FinishFixtures.Parameter("value", "vector3", new[] { SecondX, 0, row })));
    }

    public static GraphSnapshot Picture()
    {
        var box = Box();
        var sprites = Particles("Two sprites", SpritesZ,
            Card(Kinds[0], Red, "size", [2, 2], null), Card(Kinds[0], Green, "size", [1, 1], SpritesZ));
        var model = Card(Kinds[1], Blue, "scale", [1, 1, 1], ModelZ);
        var mixed = Particles("Sprite and model", ModelZ, Card(Kinds[0], Red, "size", [2, 2], null), model);
        return new GraphSnapshot([box, sprites, mixed], [ModelWire(box, mixed, model)]) { AutoDestroyWhenIdle = false }.Alike();
    }

    private static GraphSnapshot ByOwner()
    {
        var (owner, box, model) = (FinishFixtures.Node("OwnerMatrix"), Box(), Card(Kinds[1], Blue, "scale", [1, 1, 1], null));
        var boxes = ParticlesAt("Model", SecondX, ModelZ, model);
        GraphNodeSnapshot[] systems = [Particles("Large sprite", SpritesZ, Card(Kinds[0], Red, "size", [2, 2], null)),
            ParticlesAt("Small sprite", SecondX, SpritesZ, Card(Kinds[0], Green, "size", [1, 1], null)),
            Particles("Large sprite beside the model", ModelZ, Card(Kinds[0], Red, "size", [2, 2], null)), boxes];
        return new GraphSnapshot([box, owner, .. systems], [ModelWire(box, boxes, model),
            .. systems.Select(system => new GraphConnectionSnapshot(owner.Id, system.Id, "drawMatrix", "value"))]) { AutoDestroyWhenIdle = false }.Alike();
    }

    public static GraphSnapshot OnGpu(GraphSnapshot graph)
    {
        foreach (var card in RunsOnTests.Cards(graph).ToArray()) RunsOnTests.Switch(graph, card, out graph);
        return graph;
    }

    public static GraphSnapshot AllKinds()
    {
        var box = Box();
        var owner = FinishFixtures.Node("OwnerMatrix");
        var nodes = new List<GraphNodeSnapshot> { box, owner };
        var edges = new List<GraphConnectionSnapshot>();
        foreach (var kind in Kinds)
        {
            var cards = new[] { NewCard(kind), NewCard(kind) };
            var directCards = new[] { NewCard(kind), NewCard(kind) };
            var cpu = Particles("CPU " + kind, 0, cards);
            var direct = Direct("Direct " + kind, directCards);
            nodes.AddRange([cpu, direct]);
            edges.Add(new(owner.Id, direct.Id, "drawMatrix", "value"));
            if (kind != Kinds[1]) continue;
            edges.AddRange(cards.Select(card => ModelWire(box, cpu, card)));
            edges.AddRange(directCards.Select(card => ModelWire(box, direct, card)));
        }
        return new GraphSnapshot(nodes, edges) { AutoDestroyWhenIdle = false }.Alike();
    }

    public static GraphNodeSnapshot Direct(string name, params GraphNodeSnapshot[] cards)
    {
        var parts = cards.Select(card => RendererInputs.Create(card)).ToArray();
        return FinishFixtures.Node(DirectDrawSchema.KindName) with
        {
            Name = name, ChildGraph = new([.. cards, .. parts.SelectMany(part => part.Item1)], [.. parts.SelectMany(part => part.Item2)])
        };
    }

    /// <summary>A CPU Particle of one still particle at (-1, 0, z), drawn by every card.</summary>
    public static GraphNodeSnapshot Particles(string name, double z, params GraphNodeSnapshot[] cards) => ParticlesAt(name, -1, z, cards);

    private static GraphNodeSnapshot ParticlesAt(string name, double x, double z, params GraphNodeSnapshot[] cards)
    {
        var system = ScopeDrawsFixture.Cpu(name, Kinds[0], z, 1, middle: x);
        var stages = system.ChildGraph!.Nodes.Where(node => CpuParticleSchema.IsStage(node.Kind)).ToArray();
        if (stages.Length != 2) throw new InvalidOperationException("A CPU Particle has a Spawn and an Update stage.");
        var parts = cards.Select(card => RendererInputs.Create(card)).ToArray();
        return system with
        {
            ChildGraph = new([.. stages, .. cards, .. parts.SelectMany(part => part.Item1)], [.. parts.SelectMany(part => part.Item2)])
        };
    }

    public static GraphNodeSnapshot NewCard(string kind)
    {
        var card = RenderGraphSchema.WithDefault(FinishFixtures.Node(kind));
        return kind == Kinds[0] ? card with { Parameters = [FinishFixtures.Parameter("assetPath", "string", "builtin:white")] } : card;
    }

    private static GraphNodeSnapshot Box() => ProceduralGraph.WithRecipe(FinishFixtures.Node("ProceduralModel"), new() { Shape = 15 });

    private static GraphConnectionSnapshot ModelWire(GraphNodeSnapshot box, GraphNodeSnapshot system, GraphNodeSnapshot card) =>
        new(box.Id, system.Id, RendererInputs.OuterPin(system.ChildGraph, card.Id, RendererInputs.ModelPort)!, "value");
}
