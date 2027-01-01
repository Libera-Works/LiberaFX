using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

/// <summary>
/// #490: the Normal slot of a Procedural Material. Core computes the values: its preview is a ball that the camera sees along the world's Z, with U to the right and
/// V down. The engines draw FresnelFixture's balls and the bump-* effects.
/// </summary>
internal static class NormalSlotTests
{
    private const uint Constant = 1, Radial = 5, Invert = 25, NormalMap = 32, Multiply = 18, Add = 17, Displace = ProceduralResourceSchema.DisplaceKind,
        Fresnel = ProceduralResourceSchema.FresnelKind, Normal = ProceduralResourceSchema.SurfaceNormalKind;
    private static readonly ILookup<Guid, GraphConnectionSnapshot> NoWires = Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId);
    private static readonly float[] Leaning = [.8f, .65f, .8708f, 1];

    public static void Run()
    {
        ShadowNotes();
        Values();
        BothSides();
        Unread();
        Refused();
        Graph();
        Texture();
        Editor();
        Console.WriteLine("The Normal slot passed: pictures and directions, what feeds it, nobody reads it, the graph, Make this a texture, the editor's words.");
    }

    /// <summary>#647: a card that should cast shadows says when its material cannot.</summary>
    private static void ShadowNotes()
    {
        foreach (var renderer in new[] { "cpu-model", "gpu-model", "direct-model", "cpu-metaball", "gpu-metaball", "direct-metaball" })
            foreach (var blend in ProceduralResourceSchema.Blends)
            {
                var graph = MaterialParameterFixtures.Surface(renderer, blend);
                Require(!CastShadows.WithBlendedMaterial(graph).Any(), $"{renderer}, {blend}: nothing to say without shadows.");
                Require(CastShadows.WithBlendedMaterial(MaterialParameterFixtures.WithShadows(graph)).Count() == (blend is "alpha" or "additive" ? 1 : 0), $"{renderer}, {blend}: the note about shadows.");
            }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Normal slot: " + message);
    }

    private static ProceduralPixelOperation Op(uint kind, uint a = 0, uint b = 0, params float[] values)
    {
        var op = ProceduralResourceSchema.CreatePixel(kind, 0) with { InputA = a, InputB = b };
        values.CopyTo(op.Values, 0);
        return op;
    }

    private static ProceduralRecipe Recipe(uint output, uint normal, params ProceduralPixelOperation[] operations) => new() { Operations = operations, OutputRegister = output, NormalRegister = normal };

    private static GraphNodeSnapshot Material(ProceduralRecipe recipe)
    {
        var definition = GraphNodeDefinition.Find(new("ProceduralMaterial"))!;
        return ProceduralGraph.WithRecipe(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory), recipe);
    }

    private static PixelProgram Program(GraphNodeSnapshot material, bool optimise = true) =>
        PixelProgramCompiler.Compile("ProceduralMaterial", ProceduralResourceSchema.ReadEffective(material), material, NoWires, optimise);

    // Through the saved graph, so the wire and the setting are read back too.
    private static float[] Pixel(ProceduralRecipe recipe, float u = .5f, float v = .5f)
    {
        var result = new float[4];
        var material = Material(recipe);
        foreach (var optimise in new[] { false, true })
        {
            using var program = new ProceduralPixelEvaluator(Program(material, optimise).Encode("ProceduralMaterial", recipe), new float[ProceduralPixelEvaluator.ParticleValues]);
            var values = new float[4];
            program.Sample(u, v, 0, values);
            if (optimise) Require(values.Zip(result, (a, b) => Math.Abs(a - b)).Max() < 1e-4f, "the optimised program gives other values.");
            result = values;
        }
        return result;
    }

    private static void Shows(ProceduralRecipe recipe, float u, float v, string what, params float[] wanted)
    {
        var got = Pixel(recipe, u, v);
        Require(wanted.Zip(got, (a, b) => Math.Abs(a - b)).Max() < 1e-3f, $"{what}: {string.Join(' ', got)}, not {string.Join(' ', wanted)}.");
    }

    private static void Values()
    {
        var bumped = Recipe(2, 1, Op(Constant, 0, 0, Leaning), Op(Normal));
        Shows(bumped, .5f, .5f, "a picture that leans right and down", .6f, -.3f, -.7416f);
        Shows(bumped with { NormalRegister = 0 }, .5f, .5f, "no wire", 0, 0, -1);
        Shows(bumped with { NormalInWorld = true, Operations = [Op(Constant, 0, 0, 0, 2, 0, 0), Op(Normal)] }, .5f, .5f, "a direction in the world", 0, 1, 0);
        // At this place the ball's own normal is (0.8, 0, -0.6).
        Shows(Recipe(1, 2, Op(Fresnel, 0, 0, 1), Op(Constant, 0, 0, .5f, .5f, 1, 1)), .9f, .5f, "Fresnel over a flat picture", .4f, .4f, .4f, .4f);
        Shows(Recipe(1, 2, Op(Fresnel, 0, 0, 1), Op(Constant, 0, 0, Leaning)), .5f, .5f, "Fresnel over the bump", .2584f, .2584f, .2584f, .2584f);
        Shows(Recipe(1, 2, Op(Fresnel, 0, 0, 1) with { OfSurface = true }, Op(Constant, 0, 0, Leaning)), .5f, .5f, "Fresnel of the surface itself", 0, 0, 0, 0);
        // The normal belongs to the pixel: a Displace does not move it.
        Shows(Recipe(3, 1, Op(Constant, 0, 0, Leaning), Op(Normal), Op(Displace, 2, 1, .3f)), .5f, .5f, "under a Displace", .6f, -.3f, -.7416f);
        // Radial is the distance from the middle, so one less that is a hill. Its side that falls to the right makes a slope that faces right.
        var height = Pixel(Recipe(4, 3, Op(Radial, 0, 0, .5f, .5f, 2), Op(Invert, 1), Op(NormalMap, 2, 0, 4), Op(Normal)), .7f, .5f);
        var own = Pixel(Recipe(1, 0, Op(Normal)), .7f, .5f);
        Require(height[0] > own[0] + .05f && Math.Abs(height[1]) < 1e-3f, $"a hill leans outwards: {height[0]}, {height[1]} over {own[0]}.");
    }

    // A node that feeds the slot and is shown too has two values: there the surface's own normal, here the bent one.
    private static void BothSides()
    {
        var turned = Op(ProceduralResourceSchema.MaskKind, 1);
        new[] { 2f, 1f, 0f, 3f }.CopyTo(turned.Values, 0);
        // The slot takes (z, y, x) of the surface's normal, so the middle of the ball looks left.
        var both = Recipe(1, 2, Op(Normal), turned) with { NormalInWorld = true };
        Shows(both, .5f, .5f, "Surface Normal on both sides", -1, 0, 0);
        Shows(both with { OutputRegister = 2 }, .5f, .5f, "what feeds the slot, shown", 0, 0, -1);
        // Shared work that looks at no normal is done once.
        var noise = Op(ProceduralResourceSchema.NoiseKind);
        var shared = Program(Material(Recipe(4, 2, noise, Op(NormalMap, 1, 0, 1), Op(Normal), Op(Add, 1, 3))));
        var alone = Program(Material(Recipe(3, 2, noise, Op(NormalMap, 1, 0, 1), Op(Normal))));
        Require(shared.Cost.Noises <= alone.Cost.Noises + 1, $"{shared.Cost.Noises} noises with a shared one, {alone.Cost.Noises} without.");
    }

    // Without a node that looks at the normal the program is the one without the slot, byte for byte.
    private static void Unread()
    {
        var plain = Recipe(3, 0, Op(Radial), Op(Constant, 0, 0, Leaning), Op(Multiply, 1, 1));
        string Bytes(ProceduralRecipe recipe) => Convert.ToBase64String(Program(Material(recipe)).Encode("ProceduralMaterial", recipe));
        Require(Bytes(plain) == Bytes(plain with { NormalRegister = 2 }), "a slot that nobody reads costs nothing.");
        var itself = Recipe(1, 0, Op(Normal) with { OfSurface = true }, Op(Constant, 0, 0, Leaning));
        Require(Bytes(itself) == Bytes(itself with { NormalRegister = 2 }) && Bytes(itself) == Bytes(itself with { Operations = [Op(Normal), itself.Operations[1]] }), "the surface itself needs no slot.");
        Require(ProceduralPixelCompilation.Compile(plain with { NormalRegister = 2 }) is { NormalRegister: 0, Operations.Length: 2 }, "the nodes of an unread slot are left out.");
        Require(ProceduralPixelCompilation.Compile(itself with { NormalRegister = 2, Operations = [Op(Normal), itself.Operations[1]] }) is { NormalRegister: 2, Operations.Length: 2 }, "the nodes of the slot stay.");
    }

    private static void Refused()
    {
        var recipe = Recipe(1, 1, Op(Constant, 0, 0, Leaning));
        ProceduralResourceSchema.Validate(recipe, "ProceduralMaterial");
        foreach (var (bad, kind) in new[] { (recipe, "ProceduralTexture"), (recipe with { NormalRegister = 2 }, "ProceduralMaterial") })
        {
            var refused = false;
            try { ProceduralResourceSchema.Validate(bad, kind); }
            catch (InvalidDataException) { refused = true; }
            Require(refused, kind + " accepted a Normal that it cannot have.");
        }
    }

    private static void Graph()
    {
        var recipe = Recipe(2, 1, Op(Constant, 0, 0, Leaning), Op(Fresnel) with { OfSurface = true }) with { NormalInWorld = true };
        var read = ProceduralResourceSchema.ReadEffective(Material(recipe));
        Require(read is { NormalRegister: 1, NormalInWorld: true } && read.Operations[1].OfSurface, "the graph keeps the wire and both choices.");
        var graph = Material(recipe with { NormalInWorld = false, Operations = [recipe.Operations[0], Op(Fresnel)] }).ChildGraph!;
        Require(graph.Nodes.All(node => node.Parameters?.Any(value => value.Id is ProceduralPixelGraph.NormalIsParameter or "normal") != true), "what is as it starts is not saved.");
        // The picture of one node: a reader has the slot, a node that feeds it has not.
        var bumped = Material(Recipe(2, 1, Op(Constant, 0, 0, Leaning), Op(Normal)));
        var ids = ProceduralResourceSchema.ReadEffective(bumped).Operations.Select(op => op.Id).ToArray();
        Require(ProceduralResourceSchema.ReadEffective(ProceduralGraph.Showing(bumped, ids[1])).NormalRegister != 0 &&
            ProceduralResourceSchema.ReadEffective(ProceduralGraph.Showing(bumped, ids[0])).NormalRegister == 0, "the picture of a node.");
        // A noise preset puts nodes around the noise; the slot follows its picture.
        var noise = Recipe(2, 1, Op(ProceduralResourceSchema.NoiseKind), Op(Normal));
        var preset = NoisePresets.Apply(noise, 0, NoisePresets.Ids[^1]);
        Require(PixelSource.Row(preset.NormalRegister) == preset.Operations.Length - 1, "the slot reads the preset's picture.");
    }

    private static void Texture()
    {
        var hills = Op(ProceduralResourceSchema.NoiseKind) with { Mode = NoiseCard.Fbm };
        // The hills are shown and bend the normal, which only a later edit reads.
        var material = Material(Recipe(1, 2, hills, Op(NormalMap, 1, 0, 1)));
        var split = PictureTexture.Of(material, Guid.NewGuid()) ?? throw new InvalidOperationException("Normal slot: the picture can be a texture.");
        var kept = ProceduralResourceSchema.ReadEffective(split.Material);
        Require(kept.NormalRegister != 0 && kept.Operations[PixelSource.Row(kept.NormalRegister) - 1].Kind == NormalMap && kept.Operations.Length == 3, "the slot stays in the material.");
        var ids = split.Material.ChildGraph!.Nodes.Concat(split.Texture.ChildGraph!.Nodes).Select(node => node.Id).ToArray();
        Require(ids.Distinct().Count() == ids.Length, "a node in both graphs has an id for each.");
    }

    private static void Editor()
    {
        GraphSnapshot Of(ProceduralRecipe recipe) => Material(recipe).ChildGraph!;
        var read = Of(Recipe(2, 1, Op(Constant, 0, 0, Leaning), Op(Fresnel)));
        Require(NormalSlot.Unread(read) is null && NormalSlot.Unread(Of(Recipe(1, 0, Op(Constant)))) is null, "nothing to say.");
        Require(NormalSlot.Unread(Of(Recipe(2, 1, Op(Constant, 0, 0, Leaning), Op(Fresnel) with { OfSurface = true }))) is not null &&
            NormalSlot.Unread(Of(Recipe(1, 2, Op(Constant), Op(Fresnel)))) is not null, "a slot that nothing looks at.");
        Require(NormalSlot.SeeTheSurface(Of(Recipe(1, 2, Op(Constant), Op(Fresnel)))).Count() == 1 && !NormalSlot.SeeTheSurface(read).Any(), "a node that feeds the slot.");
        // The words are in the problem list and on the cards, and a file with the slot can be saved.
        var draw = MaterialParameterFixtures.RendererGraph("cpu-metaball", Recipe(2, 1, Op(Constant, 0, 0, Leaning), Op(Normal)));
        Require(NormalSlot.WithoutUv(draw).Count() == 1, "metaballs have no UV.");
        Require(NormalSlot.WithoutUv(MaterialParameterFixtures.RendererGraph("gpu-metaball", Recipe(2, 1, Op(Constant, 0, 0, Leaning), Op(Normal)))).Count() == 1, "GPU metaballs have none either.");
        Require(!NormalSlot.WithoutUv(MaterialParameterFixtures.RendererGraph("cpu-metaball", Recipe(2, 1, Op(Constant), Op(Normal)) with { NormalInWorld = true })).Any() &&
            !NormalSlot.WithoutUv(MaterialParameterFixtures.RendererGraph("cpu-sprite", Recipe(2, 1, Op(Constant), Op(Normal)))).Any(), "a direction needs no UV, and a sprite has one.");
        foreach (var world in new[] { false, true })
        {
            var ball = new GraphWorkspaceViewModel(new UndoRedoManager());
            ball.InitializeFromSnapshot(FresnelFixture.Create(FresnelFixture.BentMaterial(world)));
            using (var project = new MemoryStream()) new ProjectFileService().SaveAsync(project, ball).GetAwaiter().GetResult();
            SpawnableGroupPackage.Compile(ball.CreateSnapshot());
        }
    }
}
