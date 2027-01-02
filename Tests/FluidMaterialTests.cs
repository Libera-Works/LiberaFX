using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Assets;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

/// <summary>#488 (docs/design/fluid-fields.md section 12): a Procedural Material reads the picture of a Fluid 2D.</summary>
internal static class FluidMaterialTests
{
    private const uint Texture = 30, Flipbook = 43, Ball = 5, Invert = 25;
    private const int Width = 32, Height = 16;

    public static void Run()
    {
        Package();
        Pixels();
        Bends();
        Refused();
        WhereTheFluidIsOff();
        WithoutAFluid();
        Console.WriteLine("Fluid in a Procedural Material passed: package, place and colour of the picture, direction of the bend, refusals, quality, unchanged materials.");
    }

    /// <summary>An effect with one fluid and one still sprite with <paramref name="recipe"/>; each output goes to one texture of the material.</summary>
    internal static GraphSnapshot Effect(ProceduralRecipe recipe, Fluid2DSettings settings, IReadOnlyList<string?> outputs, out Guid material, out Guid fluid) =>
        Effect(ProceduralPixelGraph.WithRecipe(RenderTargetTests.RingMaterial() with { Name = "Flame" }, recipe, ownStages: false), settings, outputs, out material, out fluid);

    /// <summary>The same with a Procedural Material of its own graph.</summary>
    internal static GraphSnapshot Effect(GraphNodeSnapshot node, Fluid2DSettings settings, IReadOnlyList<string?> outputs, out Guid material, out Guid fluid)
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var (_, producer) = LocalFieldTestGraphs.AddFluid(workspace);
        var drawn = RenderTargetTests.DirectSample(out _, null, node);
        var graph = workspace.CreateSnapshot();
        graph = graph with { Nodes = [.. graph.Nodes, .. drawn.Nodes], Connections = [.. graph.Connections, .. drawn.Connections], AutoDestroyWhenIdle = false };
        (material, fluid) = (node.Id, producer.Id);
        var target = node.Id;
        return Change(graph, producer.Id, state => state with
        {
            Fluid2D = settings,
            GeneratedConsumers = [.. outputs.Select((output, slot) => (output, slot)).Where(item => item.output is not null).Select(item => new GpuGeneratedTextureConsumer(target, "texture" + item.slot, item.output!))]
        });
    }

    internal static GraphSnapshot Change(GraphSnapshot graph, Guid fluid, Func<GpuEditorState, GpuEditorState> change) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.Id == fluid ? CardEmission.WithState(node, change(GpuParticleEditorService.ReadState(node)))
            : node.ChildGraph is { } child ? node with { ChildGraph = Change(child, fluid, change) } : node)]
    };

    internal static ProceduralRecipe Recipe(params ProceduralPixelOperation[] steps) => ProceduralResourceSchema.Default("ProceduralMaterial") with
    {
        Operations = steps, OutputRegister = (uint)steps.Length, OutputChannels = null, Blend = "additive"
    };

    internal static ProceduralPixelOperation Step(uint kind, uint a = 0, uint b = 0, string? mode = null, params float[] values)
    {
        var step = ProceduralResourceSchema.CreatePixel(kind, a) with { InputB = b };
        if (mode is not null) step = step with { Mode = Array.IndexOf(ProceduralResourceSchema.PixelMode(kind)!.Value.Names, mode) };
        values.CopyTo(step.Values, 0);
        return step;
    }

    internal static Fluid2DSettings Settings => new() { Width = Width, Height = Height };

    private static JsonElement Compile(GraphSnapshot graph, out JsonElement programs)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        programs = JsonDocument.Parse(package.RootGpuPrograms).RootElement.Clone();
        return JsonDocument.Parse(package.RootRenderConfiguration).RootElement.Clone();
    }

    private static JsonElement Resource(JsonElement render, Guid id) => render.GetProperty("proceduralResources").EnumerateArray().Single(resource => resource.GetProperty("nodeId").GetGuid() == id);

    private static void Package()
    {
        var graph = Effect(Recipe(Step(Texture), Step(Texture, values: 1), Step(Texture, values: 2), Step(17, 1, 2), Step(17, 4, 3)), Settings, ["DyeOutput", "ColorOutput", "FieldOutput"], out var material, out var fluid);
        var render = Compile(graph, out var programs);
        var textures = Resource(render, material).GetProperty("textures").GetRawText();
        // The straight colour is made from the dye, so the two are one texture.
        Require(textures == $"[{{\"slot\":0,\"producerNodeId\":\"{fluid:D}\",\"outputId\":\"DyeOutput\"}},{{\"slot\":1,\"producerNodeId\":\"{fluid:D}\",\"outputId\":\"FieldOutput\"}}]", "The textures of the material: " + textures);
        Require(!programs.TryGetProperty("generatedDrawBindings", out var draws) || draws.ValueKind == JsonValueKind.Null || draws.GetArrayLength() == 0, "A material is not a draw with a generated texture.");
        Require(!programs.GetProperty("fluidPrograms")[0].GetProperty("automaticPlane").GetBoolean(), "A fluid that a material shows does not draw its own plane.");
        Require(GpuProgramDeliveryService.DrawTextureTargets(graph).Where(target => target.NodeId == material).Select(target => target.ParameterId).SequenceEqual(["texture0", "texture1", "texture2"]),
            "The fluid offers the textures of the material.");
    }

    // The program with a fluid whose cells hold what `cell` says, as the engines hand it over: row 0 is the lowest.
    internal static float[] Sample(GraphSnapshot graph, Guid material, float u, float v, Func<int, float, float, float[]> cell)
    {
        var packet = Convert.FromBase64String(Resource(Compile(graph, out _), material).GetProperty("definition").GetString()!);
        ProceduralPixelEvaluator.SampleTexture sampler = (_, slot, across, up, result) =>
        {
            Require(across >= .5f / Width - 1e-6f && across <= 1 - .5f / Width + 1e-6f && up >= .5f / Height - 1e-6f && up <= 1 - .5f / Height + 1e-6f, $"A place outside the cells: {across} {up}.");
            Marshal.Copy(cell((int)slot, across, up), 0, result, 4);
            return 0;
        };
        using var program = new ProceduralPixelEvaluator(packet, new float[ProceduralPixelEvaluator.ParticleValues]);
        var rgba = new float[4];
        program.Sample(u, v, 0, rgba, Marshal.GetFunctionPointerForDelegate(sampler));
        GC.KeepAlive(sampler);
        return rgba;
    }

    private static void Pixels()
    {
        var field = Effect(Recipe(Step(Texture)), Settings, ["FieldOutput"], out var material, out _);
        // V counts downwards in a picture, and the first row of a fluid is the lowest.
        Near(Sample(field, material, .25f, .125f, (_, across, up) => [across, up, 0, 0]), [.25f, .875f, 0, 0], "The upper left of the picture is the upper left of the fluid");
        Near(Sample(field, material, .75f, 1, (_, across, up) => [across, up, 0, 0]), [.75f, .5f / Height, 0, 0], "The lowest place is the middle of the lowest cells");
        Near(Sample(field, material, .5f, .5f, (_, _, _) => [-3, -40, 7, 2]), [-3, -40, 7, 2], "The numbers of a field come as they are, with their sign");
        Near(Sample(Effect(Recipe(Step(Texture)), Settings, ["DyeOutput"], out material, out _), material, .5f, .5f, (_, _, _) => [.2f, .1f, .05f, .25f]), [.2f, .1f, .05f, .25f], "The dye is the colour times its opacity");
        var colour = Effect(Recipe(Step(Texture)), Settings, ["ColorOutput"], out material, out _);
        Near(Sample(colour, material, .5f, .5f, (_, _, _) => [.2f, .1f, .05f, .25f]), [.8f, .4f, .2f, .25f], "The colour has straight opacity");
        Near(Sample(colour, material, .5f, .5f, (_, _, _) => [0, 0, 0, 0]), [0, 0, 0, 0], "Where nothing is, the colour is black");
    }

    // A small ball in the middle: with a flow to the right and upwards it is seen to the right and above, and the other way round.
    private static void Bends()
    {
        var graph = Effect(Recipe(Step(Ball, 0, 0, null, .5f, .5f, 8), Step(Invert, 1), Step(Texture), Step(ProceduralResourceSchema.DisplaceKind, 2, 3, "velocity", .1f)), Settings, ["FieldOutput"], out var material, out _);
        foreach (var (x, y) in new[] { (2f, 0f), (-2f, 0f), (0f, 2f), (0f, -2f), (2f, 1f), (-1f, -2f) })
        {
            // Strength .1: 2 metres a second move it by a fifth of the picture.
            float At(float u, float v) => Sample(graph, material, u, v, (_, _, _) => [x, y, 0, 0])[0];
            var there = At(.5f + x * .1f, .5f - y * .1f);
            Require(there > .95f && At(.5f, .5f) < .05f && At(.5f - x * .1f, .5f + y * .1f) < .05f, $"A flow of ({x}, {y}) moves the picture with it: {there}.");
        }
        Require(Sample(graph, material, .5f, .5f, (_, _, _) => [0, 0, 0, 0])[0] > .95f, "A still fluid moves nothing.");
        // In the editor no fluid runs: the picture is that of a still one.
        byte[] Preview(params ProceduralPixelOperation[] steps) =>
            ProceduralTexturePreview.Render(ProceduralPixelGraph.WithRecipe(RenderTargetTests.RingMaterial(), Recipe(steps), ownStages: false), 0, CancellationToken.None, 32).Pixels;
        ProceduralPixelOperation[] ball = [Step(Ball, 0, 0, null, .5f, .5f, 8), Step(Invert, 1)];
        var moved = Preview([.. ball, Step(Texture), Step(ProceduralResourceSchema.DisplaceKind, 2, 3, "velocity", .1f)]);
        var different = Preview(ball).Zip(moved).Count(pair => pair.First != pair.Second);
        Require(different == 0, $"The preview shows the picture in its place: {different} bytes differ.");
    }

    private static void Refused()
    {
        var recipe = Recipe(Step(Texture));
        void No(GraphSnapshot graph, string what, params string[] words)
        {
            try { SpawnableGroupPackage.Compile(graph); }
            catch (Exception error) when (error is InvalidDataException or GpuValidationException)
            {
                Require(words.All(word => error.Message.Contains(word, StringComparison.Ordinal)), $"{what}: '{error.Message}'");
                return;
            }
            throw new InvalidOperationException(what + " must be refused.");
        }
        No(Effect(Recipe(Step(Flipbook)), Settings, ["FieldOutput"], out _, out _), "A Sprite Flipbook on a fluid", "'Flame'", "cells");
        No(Effect(recipe, Settings, [null, "FieldOutput"], out _, out _), "A texture that no node reads", "'Flame'", "texture1");
        No(Effect(recipe, Settings, [null], out _, out _), "A texture with nothing on it", "'Flame'", "texture0");
        var wired = Effect(recipe, Settings, ["FieldOutput"], out var material, out var fluid);
        var picture = ProceduralPixelGraph.WithRecipe(RenderTargetTests.RingMaterial() with { Id = Guid.NewGuid(), Name = "Picture", Kind = new("ProceduralTexture"), PortType = "ProceduralTexture" },
            ProceduralResourceSchema.Default("ProceduralTexture"), ownStages: false);
        No(wired with { Nodes = [.. wired.Nodes, picture], Connections = [.. wired.Connections, new(picture.Id, material, "texture0", "value")] }, "A wire and a fluid on one pin", "'Flame'", "wire");
        var state = GpuParticleEditorService.ReadState(LocalFieldTestGraphs.Find(wired, fluid));
        var second = LocalFieldTestGraphs.Find(wired, fluid) with { Id = Guid.NewGuid(), Name = "Second fluid" };
        No(wired with { Nodes = [.. wired.Nodes.Select(node => node.Kind == GraphLayers.LocalFieldKind ? node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, CardEmission.WithState(second, state)] } } : node)] },
            "Two fluids on one pin", "'Flame'", "another fluid");
    }

    // #391: a flame whose wind is off is still a flame. Without the colour of the fluid there is nothing to show.
    private static void WhereTheFluidIsOff()
    {
        foreach (var output in new[] { "FieldOutput", "DyeOutput", "ColorOutput" })
        {
            var graph = Effect(Recipe(Step(Texture)), Settings, [output], out _, out var fluid);
            var off = DrawLevelsEdits.SetFeatureLevelOn(DrawLevelsEdits.SetTierOn(graph, fluid, 0, false), fluid, 1, false);
            var render = Compile(off, out _);
            Require(render.GetProperty(DrawLevelsLowering.StopsProperty).GetArrayLength() == 1, "The fluid stops.");
            var stays = !render.TryGetProperty(DrawLevelsLowering.Property, out _);
            Require(stays == (output == "FieldOutput"), $"A material that reads {output} of a fluid that is off is {(stays ? "" : "not ")}drawn.");
            Require(FluidUse.Of(graph).Count == (output == "FieldOutput" ? 0 : 1), $"{output}: the cards that need the fluid.");
        }
    }

    private static void WithoutAFluid()
    {
        // Only the marked nodes know of a fluid: the others keep their recipe and program.
        var recipe = Recipe(Step(Texture));
        Require(FluidPicture.Reading(recipe.Operations[0].Values) is null, "A Procedural Texture is read as before.");
        var node = ProceduralPixelGraph.WithRecipe(RenderTargetTests.RingMaterial(), recipe, ownStages: false);
        var program = PixelProgramCompiler.Compile("ProceduralMaterial", ProceduralPixelCompilation.Compile(recipe), node, Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId));
        Require(program.Steps.Length == 1, "One step reads a texture.");
    }

    private static void Near(float[] actual, float[] expected, string what) =>
        Require(actual.Zip(expected).All(pair => MathF.Abs(pair.First - pair.Second) <= 1e-4f * Math.Max(1, MathF.Abs(pair.Second))), $"{what}: {string.Join(' ', actual)}, not {string.Join(' ', expected)}.");

    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
