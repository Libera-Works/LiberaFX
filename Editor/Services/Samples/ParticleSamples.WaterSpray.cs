using System.Globalization;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

// #399 Add spray (docs/design/fluid-spray.md): what a right click on a water adds to the effect, and what the sample shows.
public static partial class ParticleSamples
{
    public const string SprayPointsName = "Spray", SprayDropsName = "Spray drops";
    private const int SprayPerPoint = 30, SprayCapacity = 32768;

    /// <summary>Whether <paramref name="node"/> of the effect, at any depth, is a Fluid 3D with water.</summary>
    public static bool IsWater(GraphNodeSnapshot node) => GpuParticleEditorService.IsFluid3D(node.Kind) &&
        GpuParticleEditorService.ReadState(node).Fluid3D?.Model == Fluid3DModel.Water;

    /// <summary>Why the water can have no spray, as a key of the translations; null when it can.</summary>
    public static string? SprayProblem(GraphSnapshot effect, Guid water)
    {
        var waters = Gpu.GpuPointSetSources.ScopeWaters(effect).ToArray();
        if (waters.FirstOrDefault(node => node.Id == water) is not { } found) return "Fluid3D.AddSpray.InGroup";
        if (found.Name.Trim().Length == 0 || found.Name != found.Name.Trim()) return "Fluid3D.AddSpray.NoName";
        return waters.Count(node => node.Name == found.Name) > 1 ? "Fluid3D.AddSpray.SameName" : null;
    }

    /// <summary>
    /// The effect with spray for one of its waters: the Event Points of the water in the Attribute Graph, and a GPU particle whose
    /// drops are born at them, fall, and end where they are back in the water. Everything is ordinary cards that can be changed.
    /// </summary>
    public static GraphSnapshot AddSpray(GraphSnapshot effect, Guid water, out Guid drops)
    {
        if (SprayProblem(effect, water) is { } problem) throw new InvalidOperationException(Settings.LocalizationService.Shared.Get(problem));
        var source = Gpu.GpuPointSetSources.ScopeWaters(effect).Single(node => node.Id == water);
        var fluid = GpuParticleEditorService.ReadState(source).Fluid3D!;
        var cell = Math.Min(fluid.DomainWidth / fluid.Width, Math.Min(fluid.DomainHeight / fluid.Height, fluid.DomainDepth / fluid.Depth));
        var set = ShapeCards.FreeName(SprayPointsName, PointSetTable.Names(effect));
        var name = ShapeCards.FreeName(SprayDropsName, WorldFieldTable.ScopeParticleSystems(effect).Select(node => node.Name));

        // The points.
        effect = GraphLayers.Ensure(effect, GraphLayer.Attribute, out var layer);
        var shapes = layer.ChildGraph ?? new([], []);
        var below = shapes.Nodes.Count == 0 ? 0 : shapes.Nodes.Max(node => node.Y) + 420;
        var cards = new Builder();
        var points = cards.Add(PointSetTable.EventsKind, set, ("system", "string", source.Name), ("events", "string", PointSetTable.SprayEventsValue));
        cards.Wire(points, cards.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", set)), "model", "points");
        var added = cards.Graph;
        shapes = shapes with
        {
            Nodes = [.. shapes.Nodes, .. added.Nodes.Select(node => node with { Y = node.Y + below })],
            Connections = [.. shapes.Connections, .. added.Connections]
        };

        // The drops.
        var (program, groups) = SprayProgram(source.Name, set, cell);
        var state = new GpuEditorState { Program = program, RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) } };
        var emission = ParticleEmission.Create(Guid.NewGuid(), 0, 0) with { ChildGraph = Emission(0, set, SprayPerPoint) };
        var root = new Builder();
        var made = root.AddChild("GpuParticle", name, new([emission, .. groups], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        root.Change(made, node => node with { ChildGraph = GpuRenderGraph.Synchronize(node.ChildGraph, state, made) });
        root.Change(made, node => node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes.Select(item =>
            GpuRenderGraph.IsRenderer(item.Kind) ? item with { ChildGraph = WithStretch(RenderGraphPresets.Apply(item.Kind, null, RenderGraphPresets.StretchBySpeed), .6) } : item)] } });
        root.WireGpu(root.AddProcedural("ProceduralMaterial", ShapeCards.FreeName("Drop material", effect.Nodes.Select(node => node.Name)), DropMaterial), made);
        added = Project.SnapshotLayout.ArrangeAll(root.Graph);
        var visible = effect.Nodes.Where(node => !GraphLayers.IsHidden(node.Kind)).ToArray();
        var (left, top) = visible.Length == 0 ? (0d, 0d) : (visible.Min(node => node.X), visible.Max(node => node.Y) + 420);
        var (addedLeft, addedTop) = (added.Nodes.Min(node => node.X), added.Nodes.Min(node => node.Y));
        drops = made;
        return effect with
        {
            Nodes = [.. effect.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = shapes } : node),
                .. added.Nodes.Select(node => node with { X = node.X - addedLeft + left, Y = node.Y - addedTop + top })],
            Connections = [.. effect.Connections, .. added.Connections]
        };
    }

    public const string SpraySampleName = "Fluid3DSpray";

    /// <summary>The sample: a jet of water that falls into a pool for six seconds, and what Add spray makes of it.</summary>
    private static GraphSnapshot SpraySample()
    {
        var root = new Builder();
        var settings = Fluid3DPresets.Create(Fluid3DModel.Water) with
        {
            DomainWidth = 2, DomainHeight = 2, DomainDepth = 2, PressureIterations = 30, SourceY = .8f, SourceRadius = .2f, SourceVelocityY = -3, SourceSeconds = 6
        };
        var water = root.Add("Fluid3D", "Fluid 3D water", (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(new GpuEditorState { Fluid3D = settings }, GpuParticleEditorService.Json)));
        root.Comment("Fluid3DSpray · the spray of water\n" +
            "A jet falls into a pool for 6 seconds. Where its water meets slower water, the surface throws drops: Event Points in the Attribute Graph, and the GPU particle Spray drops, " +
            "whose drops end when they are back in the water. Both were made by a right click on the water, Add spray. When the jet stops, the drops stop by themselves. Preview: 60 FPS, frames 0–600.\n" +
            "6 秒間、水が池に落ちます。落ちてきた水が遅い水にぶつかる所で、水面がしぶきを飛ばします。Attribute Graph の Event Points と、GPU パーティクル Spray drops です。" +
            "しずくは水に戻ると消えます。どちらも、水を右クリックして「しぶきを追加」で作りました。");
        // A fluid never idles, and the drops end long before it.
        var graph = SampleOwnerWiring.MoveProviders(root.Graph with { AutoDestroyWhenIdle = false });
        return AddSpray(graph, water, out _);
    }

    // Most drops are small and slow, a few are large or fast. They leave as a cone around the point's direction. Their sizes go with
    // the cells of the water, so a large pool gets large drops.
    private static (GpuProgram Program, GraphNodeSnapshot[] Groups) SprayProgram(string water, string set, double cell)
    {
        string Metres(double cells) => Math.Max(1e-4, cells * cell).ToString("0.#####", CultureInfo.InvariantCulture);
        var spawn = GpuDsl.Compile($$"""
            let at = pointSetSample("{{set}}:vertex", floor(spawnIndex / {{SprayPerPoint}}));
            let speed = pointSetRead("UV1", at).x;
            let away = float3(random(@Seed, 1u), random(@Seed, 2u), random(@Seed, 3u)) - float3(0.5, 0.5, 0.5);
            let small = random(@Seed, 4u);
            let slow = random(@Seed, 5u);
            @Position = pointSetRead("Position", at) + away * {{Metres(1)}};
            @Velocity = (pointSetRead("Normal", at) + away * 1.1) * speed * lerp(0.45, 0.85, slow * slow);
            @Lifetime = 2.5;
            @Size = float2(1, 1) * lerp({{Metres(.16)}}, {{Metres(.64)}}, small * small * small);
            @Color = float4(0.86, 0.94, 1, lerp(0.55, 0.9, small));
            """, "spawn", KernelStage.Spawn);
        var update = new KernelCards(GpuDsl.Compile("""
            @Velocity = (@Velocity + float3(0, -9.81, 0) * dt) * exp(dt * -0.4);
            @Position += @Velocity * dt;
            """, "update", KernelStage.Update), water + "." + set);
        // The name of the water can have any letters, so it does not go through the text of the kernel.
        GpuWorldFields.TryParse("Water:density", out _, out var selector);
        var density = update.Node(new() { Id = "water", Op = GpuOp.WorldField, Type = GpuWorldFields.Type(selector), Inputs = [update.Written("Position")], Resource = water, ComponentIndex = selector });
        update.Write("Lifetime", update.Module("endInWater", CpuParticleModuleLibrary.EndInWaterId, [], ("Density", density), ("Life", update.Attribute("Lifetime", GpuType.Float)))("Life"));
        return (GpuSamples.CreateEmitter(SprayCapacity) with { Id = "spray", InitialBurst = 0, SpawnRate = 0, Kernels = [spawn, update.Kernel] }, [.. update.Groups]);
    }

    // A round dot with a soft rim.
    private static ProceduralRecipe DropMaterial => ProceduralResourceSchema.Default("ProceduralMaterial") with
    {
        Operations = [Pixel(5, 0, 0, [.5f, .5f, 2]), Pixel(25, 1, 0, []), Pixel(27, 2, 0, [0, 0, 0, 0, 1, 1, 1, 1, .02f, .4f]), Pixel(24, 3, 0, []),
            Pixel(1, 0, 0, [1, 1, 1, 1]), Pixel(29, 5, 4, [])],
        OutputRegister = 6, Blend = "alpha", DoubleSided = true
    };
}
