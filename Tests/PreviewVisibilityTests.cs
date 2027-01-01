using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Native;
using LiberaFx.Services.Samples;
using LiberaFx.Models.Commands;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Tests;

/// <summary>The eye and the solo switch of the preview for what the GPU draws: it goes on running and is not drawn, as CPU particles do.</summary>
internal static class PreviewVisibilityTests
{
    private static readonly HashSet<Guid> None = [];

    public static void Run()
    {
        var wrong = new List<string>();
        foreach (var part in new[] { Particles, Fluids, FluidOnARibbon })
            try { part(); }
            catch (Exception error) when (error is InvalidOperationException or InvalidDataException) { wrong.Add($"{part.Method.Name}: {error.Message}"); }
        Require(wrong.Count == 0, string.Join("\n", wrong));
        Console.WriteLine("Preview visibility PASS: GPU particles, GPU ribbons and fluids that are muted or not soloed run on and are not drawn.");
    }

    private static void Particles()
    {
        var graph = ParticleSamples.Create("GpuFireworks");
        var all = Nodes(graph).ToArray();
        var ribbon = all.First(node => RibbonRendererSchema.Is(node.Kind));
        var card = all.Single(node => node.ChildGraph?.Nodes.Any(child => child.Id == ribbon.Id) == true);
        Require(RunsOnSetting.OnGpu(card), "The sample's ribbon draws GPU particles.");
        var shown = Compile(graph, None, None);
        var (sprites, ribbons) = Draws(shown, card.Id);
        Require(sprites > 0 && ribbons > 0, $"The system has both kinds of renderers: {sprites}, {ribbons}");

        var muted = Compile(graph, [card.Id], None);
        Require(Draws(muted, card.Id) == (0, 0), "A muted GPU system draws nothing: " + Draws(muted, card.Id));
        Require(Others(muted, card.Id) == Others(shown, card.Id), "The other systems are drawn.");
        Require(Runs(muted) == Runs(shown), "A muted GPU system is born and placed as before.");

        Require(Draws(Compile(graph, [ribbon.Id], None), card.Id) == (sprites, 0), "A muted GPU ribbon alone is gone.");
        var solo = Compile(graph, None, [ribbon.Id]);
        Require(Ribbons(solo, card.Id) == Ribbons(shown, card.Id), "The ribbon looks the same without the sprite beside it.");
        Require(Draws(solo, card.Id) == (0, ribbons) && Others(solo, card.Id) == 0, "Only the soloed ribbon is drawn.");
        solo = Compile(graph, None, [card.Id]);
        Require(Draws(solo, card.Id) == (sprites, ribbons) && Others(solo, card.Id) == 0, "A soloed GPU system is drawn with all of its renderers, and alone.");
    }

    private static void Fluids()
    {
        var smoke = ParticleSamples.Create("FluidSmoke");
        var flat = Nodes(smoke).Single(node => GpuParticleEditorService.IsFluid(node.Kind));
        JsonNode Flat(SpawnableGroupPackage package) => Programs(package)["fluidPrograms"]!.AsArray().Single()!;
        Require(Flat(Compile(smoke, None, None))["automaticPlane"]?.GetValue<bool>() != false, "The fluid is drawn.");
        Require(Flat(Compile(smoke, [flat.Id], None))["automaticPlane"]?.GetValue<bool>() == false, "A muted Fluid 2D has no plane.");

        var thick = ParticleSamples.Create("Fluid3DSmoke");
        var volume = Nodes(thick).Single(node => GpuParticleEditorService.IsFluid3D(node.Kind));
        JsonNode Settings(SpawnableGroupPackage package) => Programs(package)["fluid3DPrograms"]!.AsArray().Single()!["settings"]!;
        bool Unseen(JsonNode settings) => new[] { "absorption", "emission", "colorA", "foam" }.All(name => settings[name]!.GetValue<double>() == 0);
        Require(!Unseen(Settings(Compile(thick, None, None))) && Unseen(Settings(Compile(thick, [volume.Id], None))), "A muted Fluid 3D takes no light and gives none.");
    }

    // The picture of the fluid has nowhere to go: Core refuses a package that names a draw it does not have.
    private static void FluidOnARibbon()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var (fluids, producer) = LocalFieldTestGraphs.AddFluid(workspace);
        var drawn = workspace.CreateDirectRibbonNode([new("assetPath", "string", JsonSerializer.SerializeToElement("/Game/LiberaTests/UnusedTexture.UnusedTexture"))], out var ribbon);
        Require(workspace.TryConnectNodes(workspace.CreateNode(new("RibbonPointList")), drawn, out _, targetPortId: RibbonRendererSchema.PointsPin(ribbon)), "The ribbon needs points.");
        GpuParticleEditorService.Apply(fluids, producer.Id, [new() { Action = "fluid-consumer-bind", GeneratedConsumer = new(ribbon, "assetPath") }], requireValid: true);
        var graph = RibbonTestGraphs.Direct(workspace.CreateSnapshot());
        var package = Compile(graph, [ribbon], None);
        Require(Programs(package)["generatedDrawBindings"] is null, "No picture for a draw that is hidden.");
        Require(Programs(package)["fluidPrograms"]!.AsArray().Single()!["automaticPlane"]?.GetValue<bool>() == false, "The fluid does not show up by itself in place of the ribbon.");
        Compile(graph, [producer.Id], None);
    }

    private static SpawnableGroupPackage Compile(GraphSnapshot graph, HashSet<Guid> muted, HashSet<Guid> solo)
    {
        var package = SpawnableGroupPackage.Compile(graph, options: new VfxCompileOptions { HiddenPreviewNodeIds = PreviewVisibilityFilter.ComputeHiddenIds(graph, muted, solo) });
        GpuMemoryCheck.Require(SpawnableGroupPackageBinary.Serialize(package), package, "Preview visibility"); // Core reads it
        return package;
    }

    private static JsonNode Programs(SpawnableGroupPackage package) => JsonNode.Parse(package.RootGpuPrograms)!;

    private static (int Sprites, int Ribbons) Draws(SpawnableGroupPackage package, Guid card)
    {
        var delivery = Programs(package)["programs"]!.AsArray().Single(program => program!["nodeId"]!.GetValue<Guid>() == card)!["delivery"]!;
        return (delivery["rendererBindings"]!.AsArray().Count, (delivery["topologyDraws"] as JsonArray)?.Count(draw => draw!["publishOnly"]?.GetValue<bool>() != true) ?? 0);
    }

    private static string Ribbons(SpawnableGroupPackage package, Guid card) => Programs(package)["programs"]!.AsArray()
        .Single(program => program!["nodeId"]!.GetValue<Guid>() == card)!["delivery"]!["topologyDraws"]!.ToJsonString();

    private static int Others(SpawnableGroupPackage package, Guid card) => Programs(package)["programs"]!.AsArray()
        .Select(program => program!["nodeId"]!.GetValue<Guid>()).Where(id => id != card).Sum(id => Draws(package, id).Sprites + Draws(package, id).Ribbons);

    private static string Runs(SpawnableGroupPackage package)
    {
        var render = JsonNode.Parse(package.RootRenderConfiguration)!.AsObject();
        return string.Join("\n", render.Where(item => item.Key.StartsWith("gpu", StringComparison.Ordinal)).Select(item => item.Key + item.Value?.ToJsonString()));
    }

    private static IEnumerable<GraphNodeSnapshot> Nodes(GraphSnapshot graph) => graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? [node, .. Nodes(child)] : new[] { node });

    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
