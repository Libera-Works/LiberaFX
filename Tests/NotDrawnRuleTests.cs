using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Procedural;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #391 (docs/design/target-renderers.md §4): the features that a node needs because of its wires or settings. Part of --not-drawn.
internal static class NotDrawnRuleTests
{
    private const string Sprite = "CpuParticleSpriteDraw", Model = "CpuParticleModelDraw", CpuDecal = "CpuParticleDecalRenderer";

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Not drawn, rules: " + message);
    }

    private static GraphNodeSnapshot Node(string typeName, GraphSnapshot? child = null, params (string Id, object Value)[] values)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == typeName);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: child,
            Parameters: [.. values.Select(value => new NodeParameterSnapshot(value.Id, "", JsonSerializer.SerializeToElement(value.Value)))]);
    }

    public static void Run()
    {
        foreach (var feature in RendererNeeds.RuleFeatures) EngineFeatures.Require(feature, "a rule");
        Renderers();
        Materials();
        Fluids();
        SceneDepth();
        RunsOn();
        Textures();
        Editing();
    }

    // The needs of a card alone, inside an owner whose Material pin has this material.
    private static string[] Needs(string card, GraphNodeSnapshot? material = null, bool reroute = false, IReadOnlySet<Guid>? fluids = null, params (string Id, object Value)[] values)
    {
        var node = Node(card, null, values);
        var input = Node("CpuParticleInputMaterial");
        var child = new GraphSnapshot([node, input], [new(input.Id, node.Id, RendererInputs.MaterialPort, "value")]);
        var owner = Node(card.StartsWith("Gpu", StringComparison.Ordinal) ? "GpuParticle" : "CpuParticle", child);
        var pin = CpuParticleSchema.PortId(input.Id);
        var between = Node("Reroute");
        var level = material is null ? new GraphSnapshot([owner], [])
            : reroute ? new([owner, material, between], [new(material.Id, between.Id, "value", "value"), new(between.Id, owner.Id, pin, "value")])
            : new([owner, material], [new(material.Id, owner.Id, pin, "value")]);
        var scope = fluids is null ? RendererNeedsScope.Empty : RendererNeedsScope.Empty with { FluidTargets = fluids, Key = "f;" };
        return [.. RendererNeeds.Of(node, child, scope.Enter(owner, level))];
    }

    private static void Same(string what, string[] found, params string[] expected) =>
        Require(found.Order().SequenceEqual(expected.Order()), $"{what} needs {string.Join(", ", found)}, not {string.Join(", ", expected)}.");

    private static void Renderers()
    {
        Same("a sprite on the screen", Needs(Sprite), "cpuSprites");
        Same("a soft sprite", Needs(Sprite, values: ("softDistance", 0.5)), "cpuSprites", "depthFade");
        Same("a sprite whose soft distance is 0", Needs(Sprite, values: ("softDistance", 0)), "cpuSprites");
        Same("a soft sprite with a material", Needs(Sprite, Node("ProceduralMaterial"), values: ("softDistance", 0.5)), "cpuSprites");
        var before = RenderTargets.Current;
        try
        {
            RenderTargets.Current = [.. RenderTargets.DefaultSlots, RenderTargets.DefaultSlots[0] with { Name = "Mask" }];
            Same("a sprite in a slot of the game", Needs(Sprite, values: (RenderTargets.ParameterId, "Mask")), "cpuSprites", "renderTargets");
            Same("a model in a slot of the game", Needs(Model, values: (RenderTargets.ParameterId, "Mask")), "cpuModels", "renderTargetModels");
            Same("a sprite in the Distortion slot", Needs(Sprite, values: (RenderTargets.ParameterId, "Distortion")), "cpuSprites", "renderTargets", "distortion");
        }
        finally { RenderTargets.Current = before; }
    }

    private static void Materials()
    {
        foreach (var card in new[] { "GpuParticleMetaballRenderer", "GpuParticleRibbonRenderer" })
        {
            Same(card, Needs(card), "gpuParticles");
            Same(card + " with a Procedural Material", Needs(card, Node("ProceduralMaterial")), "gpuParticles");
            Same(card + " with an Engine Material", Needs(card, Node("EngineMaterial")), "gpuParticles", "gpuSurfaceMaterials");
            Same(card + " with an Engine Material behind a Reroute", Needs(card, Node("EngineMaterial"), reroute: true), "gpuParticles", "gpuSurfaceMaterials");
        }
        Same("a GPU sprite with an Engine Material", Needs("GpuParticleSpriteRenderer", Node("EngineMaterial")), "gpuParticles");

        // The same graph inside two owners: only one of them has the material, so the answer must not be shared.
        TargetRenderers.Current = [new("Godot/compatibility"), new("Unity/builtin")];
        var judge = new RendererJudge(RendererJudge.For(EngineTargets.All)!.Renderers);
        var (decal, input) = (Node(CpuDecal), Node("CpuParticleInputMaterial"));
        var child = new GraphSnapshot([decal, input], [new(input.Id, decal.Id, RendererInputs.MaterialPort, "value")]);
        var (one, two, material) = (Node("CpuParticle", child), Node("CpuParticle", child), Node("EngineMaterial"));
        var level = new GraphSnapshot([one, two, material], [new(material.Id, one.Id, CpuParticleSchema.PortId(input.Id), "value")]);
        var scope = RendererNeedsScope.Empty with { FluidTargets = new HashSet<Guid> { material.Id }, Key = "f;" };
        string[] Missing(GraphNodeSnapshot owner) => [.. judge.In(judge.Inside(owner, level, scope).Missing).Select(renderer => renderer.Id).Order()];
        Require(Missing(one).SequenceEqual(["Godot/compatibility", "Unity/builtin"]) && Missing(two).SequenceEqual(["Unity/builtin"]) && Missing(one).Length == 2,
            $"a graph in two owners has one answer: {string.Join(", ", Missing(one))} / {string.Join(", ", Missing(two))}.");
        TargetRenderers.Current = [];
    }

    private static void Fluids()
    {
        var material = Node("EngineMaterial");
        Same("a decal with a fluid's texture", Needs(CpuDecal, material, fluids: new HashSet<Guid> { material.Id }), "decals", "decalFluidTextures");
        Same("a decal without one", Needs(CpuDecal, material, fluids: new HashSet<Guid> { Guid.NewGuid() }), "decals");
        // The fluid names what shows it in its own state, wherever it stands.
        var state = GpuParticleEditorService.ReadState(Node("Fluid2D")) with { GeneratedConsumers = [new(material.Id, "texture0")] };
        var fluid = GpuParticleEditorService.WithState(Node("Fluid2D"), state);
        var root = new GraphSnapshot([material, Node("GraphGroup", new GraphSnapshot([fluid], []))], []);
        var scope = RendererNeedsScope.Of(root);
        Same("a material with a fluid's texture", [.. RendererNeeds.Of(material, root, scope)], "fluids");
        Require(RendererNeeds.Of(Node("EngineMaterial"), root, scope).Count == 0, "another material needs the fluid too.");
        Require(ReferenceEquals(RendererNeedsScope.Of(new GraphSnapshot([material], [])), RendererNeedsScope.Empty), "an effect without a fluid has a scope of its own.");
    }

    private static void SceneDepth()
    {
        var plain = Node("GpuParticle");
        var state = GpuParticleEditorService.ReadState(plain);
        var kernel = state.Program.Kernels[0];
        var reading = state with { Program = state.Program with { Kernels = [kernel with { Nodes = [.. kernel.Nodes, new() { Id = "depth", Op = LiberaFx.Converter.Gpu.GpuOp.SceneDepth, Type = LiberaFx.Converter.Gpu.GpuType.Float }] }, .. state.Program.Kernels.Skip(1)] } };
        var node = GpuParticleEditorService.WithState(plain, reading);
        Same("a GPU particle", [.. RendererNeeds.Of(plain, new([plain], []), RendererNeedsScope.Empty)], "gpuParticles");
        Same("a GPU particle that reads Scene Depth", [.. RendererNeeds.Of(node, new([node], []), RendererNeedsScope.Empty)], "gpuParticles", "sceneDepth");
    }

    // #562: the switch of the card decides, and the graph inside is the same object on both sides.
    private static void RunsOn()
    {
        GraphNodeSnapshot Card(int place, GraphSnapshot child) => Node("CpuParticle", child) with
        {
            Parameters = [new(RunsOnSetting.ParameterId, RunsOnSetting.ParameterType, System.Text.Json.JsonSerializer.SerializeToElement(place))]
        };
        var (ribbon, decal, input, material) = (Node("CpuParticleRibbonRenderer"), Node(CpuDecal), Node("CpuParticleInputMaterial"), Node("EngineMaterial"));
        var child = new GraphSnapshot([ribbon, decal, input], [new(input.Id, ribbon.Id, RendererInputs.MaterialPort, "value")]);
        var (cpu, gpu) = (Card(RunsOnSetting.Cpu, child), Card(RunsOnSetting.Gpu, child));
        var level = new GraphSnapshot([cpu, gpu, material], [new(material.Id, cpu.Id, CpuParticleSchema.PortId(input.Id), "value"), new(material.Id, gpu.Id, CpuParticleSchema.PortId(input.Id), "value")]);
        string[] Of(GraphNodeSnapshot node, GraphNodeSnapshot? owner = null) => [.. RendererNeeds.Of(node, owner is null ? level : child, owner is null ? RendererNeedsScope.Empty : RendererNeedsScope.Empty.Enter(owner, level))];
        Same("a card on the CPU", Of(cpu));
        Same("a card on the GPU", Of(gpu), "gpuParticles");
        Same("a ribbon of a card on the CPU", Of(ribbon, cpu), "cpuRibbons");
        Same("a ribbon of a card on the GPU", Of(ribbon, gpu), "gpuParticles", "gpuSurfaceMaterials");
        Same("a decal of a card on the GPU", Of(decal, gpu), "gpuParticles", "decals");
        Require(RendererNeedsScope.Empty.Enter(cpu, level).Key != RendererNeedsScope.Empty.Enter(gpu, level).Key, "a graph in a card on the CPU and in one on the GPU has one answer.");
    }

    private static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) =>
        graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? All(child).Prepend(node) : [node]);

    // A texture of a bundled sample that moves, and one that does not. Core says which.
    private static (GraphNodeSnapshot Moving, GraphNodeSnapshot Still) SampleTextures()
    {
        var textures = Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj").Order(StringComparer.Ordinal)
            .SelectMany(path => All(EffectNodeAssets.Load(path).Root)).Where(node => node.Kind.Value == "ProceduralTexture").ToArray();
        foreach (var texture in textures) TextureMotion.Check(texture);
        return (textures.First(TextureMotion.UsesTime), textures.First(texture => !TextureMotion.UsesTime(texture) && All(texture.ChildGraph!).All(node => node.Kind.Value != "ImageTime")));
    }

    private static void Textures()
    {
        var (moving, still) = SampleTextures();
        GraphSnapshot Level(GraphNodeSnapshot texture, bool wired)
        {
            var value = Node("Float");
            return new([texture, value], wired ? [new(value.Id, texture.Id, "any", "value")] : []);
        }
        Same("a still texture", [.. RendererNeeds.Of(still, Level(still, false), RendererNeedsScope.Empty)], "stillTextures");
        Same("a texture with a connected input", [.. RendererNeeds.Of(still, Level(still, true), RendererNeedsScope.Empty)], "movingTextures");
        Same("a texture with time", [.. RendererNeeds.Of(moving, Level(moving, false), RendererNeedsScope.Empty)], "movingTextures");
        // Until Core has answered for an edited graph, the texture keeps its last answer.
        var edited = moving with { ChildGraph = moving.ChildGraph! with { } };
        var version = TextureMotion.Version;
        Require(TextureMotion.UsesTime(edited), "an edited texture lost its answer.");
        TextureMotion.Check(edited);
        Require(TextureMotion.Version == version, "the same answer counts as a new one.");
        TextureMotion.Check(moving with { ChildGraph = still.ChildGraph! with { } });
        Require(TextureMotion.Version == version + 1, "another answer is not told.");
    }

    // The card in the editor: grey when Core has answered, with the consequence and the advice.
    private static void Editing()
    {
        var (moving, _) = SampleTextures();
        TargetRenderers.Current = [new("Godot/compatibility")];
        var texture = moving with { Id = Guid.NewGuid(), ChildGraph = moving.ChildGraph! with { } };
        var group = Node("GraphGroup", new GraphSnapshot([texture], []));
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(new GraphSnapshot([group], []));
        graph.RefreshTypeDiagnostics();
        Dispatcher.UIThread.RunJobs();
        for (var wait = 0; wait < 200 && !graph.GetNode(group.Id).IsNotDrawn; wait++)
        {
            Thread.Sleep(20);
            Dispatcher.UIThread.RunJobs();
        }
        var owner = graph.GetNode(group.Id).NotDrawn;
        Require(owner is { Inside: { Count: 1 } inside } && !inside.Stops.IsZero, "a texture that moves does not show through its group.");
        graph.EnterScopeGraph([group.Id]);
        var text = LiberaFx.Services.Settings.LocalizationService.Shared;
        Require(graph.GetNode(texture.Id).NotDrawn?.Text is { } said && said.Contains(text.Get("EngineThen.effectDoesNotStart"), StringComparison.Ordinal) &&
            said.Contains(text.Get("EngineWhy.movingTexture"), StringComparison.Ordinal), "the texture does not say what happens and what to do.");
        TargetRenderers.Current = [];
    }
}
