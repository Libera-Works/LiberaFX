using System.Globalization;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Language;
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
        var addedPoints = cards.Graph;
        shapes = shapes with
        {
            Nodes = [.. shapes.Nodes, .. addedPoints.Nodes.Select(node => node with { Y = node.Y + below })],
            Connections = [.. shapes.Connections, .. addedPoints.Connections]
        };

        // The drops.
        var added = Project.SnapshotLayout.ArrangeAll(SprayDrops(source.Name, set, cell, name, ShapeCards.FreeName("Drop material", effect.Nodes.Select(node => node.Name)), out var made));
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
    private static GraphSnapshot SprayDrops(string water, string set, double cell, string drops, string material, out Guid made)
    {
        string Metres(double cells) => Math.Max(1e-4, cells * cell).ToString("0.#####", CultureInfo.InvariantCulture);
        var graph = Cards($$"""
            ## main
            `Spray drops` = particles(`Particle Input Material`: `Drop material`, runsOn: .Gpu, capacity: {{SprayCapacity}})
            `Drop material` = material(resolution: 256, blend: 'alpha', emission: 1, doubleSided: true)
            ## Spray drops
            emission = emission()
            gpuSpriteRenderer = particle.spriteRenderer(material: `Particle Input Material`)
            `Particle Input Material` : input Material
            spawn = particle.spawn()
            update = particle.update()
            ## Spray drops/emission
            emissionStart = emissionStart()
            on emissionStart {
              initialBurst = burst(value: 0)
            }
            emitterRate = emitterRate(rate: 0)
            add = emitterRate + initialBurst
            output `Spawn requests` = requestedTotal
            eventsSoFar = pointSet.count(pointSet: {{Words.Text(set)}}, domain: 'events')
            perEvent = eventsSoFar * {{SprayPerPoint}}
            requestedTotal = add + perEvent
            ## Spray drops/gpuSpriteRenderer
            renderParticle = render.particle()
            render.output(position: renderParticle, right: rollAxes, up: rollAxes.up, size: multiplyVector2, color: renderParticle.color)
            facing = render.facing(mode: .Velocity)
            rollAxes = render.rollAxes(right: facing, up: facing.up, angle: renderParticle.rotation)
            lengthVector3 = lengthVector3(renderParticle.velocity)
            multiply = lengthVector3 * 0.6
            add = multiply + 1
            composeVector4 = vector4(1, add, 1, 1)
            vector4ToVector2 = vector4ToVector2(composeVector4)
            multiplyVector2 = renderParticle.size * vector4ToVector2
            ## Spray drops/spawn
            spawn = particle.stageEvent()
            on spawn {
              particle.write(position: toTheEmitter, velocity: multiply8, color: toColor, size: multiply4, life: scalar)
            }
            random = randomScalar(seed: particleAttributes.seed, sampleIndex: 4)
            particleAttributes = particle.read()
            lerp = lerp(0.55, 0.9, random)
            composeVector4 = vector4(0.86, 0.94, 1, lerp)
            toColor = vector4ToColor(composeVector4)
            scalar = 2.5
            spray = pointSet.sample(index: floor, pointSet: {{Words.Text(set)}}, domain: 'vertex')
            spawnIndex = particle.spawnIndex()
            divide = spawnIndex / {{SprayPerPoint}}
            floor = floor(divide)
            readPointAttributes = pointSet.read(location: spray)
            random2 = randomScalar(seed: particleAttributes.seed, sampleIndex: 1)
            random3 = randomScalar(seed: particleAttributes.seed, sampleIndex: 2)
            random4 = randomScalar(seed: particleAttributes.seed, sampleIndex: 3)
            composeVector3 = vector3(random2, random3, random4)
            subtract = subtractVector3(composeVector3, (0.5, 0.5, 0.5))
            multiply = multiplyVector3(subtract, ({{Metres(1)}}, {{Metres(1)}}, {{Metres(1)}}))
            add = readPointAttributes + multiply
            toTheEmitter = transformPoint(matrix: emitterInput, point: add)
            emitterInput = particle.emitterInput()
            multiply2 = random * random
            multiply3 = multiply2 * random
            lerp2 = lerp({{Metres(.16)}}, {{Metres(.64)}}, multiply3)
            multiply4 = multiplyVector2((1, 1), toVector2)
            toVector2 = scalarToVector2(lerp2)
            multiply5 = multiplyVector3(subtract, (1.1, 1.1, 1.1))
            add2 = readPointAttributes.Normal + multiply5
            break = breakVector2(readPointAttributes.UV1)
            multiply6 = add2 * toVector3
            toVector3 = scalarToVector3(break)
            random5 = randomScalar(seed: particleAttributes.seed, sampleIndex: 5)
            multiply7 = random5 * random5
            lerp3 = lerp(0.45, 0.85, multiply7)
            multiply8 = multiply6 * toVector3_2
            toVector3_2 = scalarToVector3(lerp3)
            ## Spray drops/update
            update = particle.stageEvent()
            on update {
              particle.write(position: add2, velocity: multiply3, life: particleAttributes.life)
            }
            particleAttributes = particle.read()
            multiply = multiplyVector3((0, -9.81, 0), toVector3)
            toVector3 = scalarToVector3(particleAttributes.stepDelta)
            add = particleAttributes.velocity + multiply
            multiply2 = particleAttributes.stepDelta * -0.4
            exp = exp(multiply2)
            multiply3 = add * toVector3_2
            toVector3_2 = scalarToVector3(exp)
            multiply4 = multiply3 * toVector3
            add2 = particleAttributes + multiply4
            `In Water` = particle.worldField(position: add2, field: {{Words.Text(water)}})
            ## Drop material
            imageRadial = image.radial(centerU: 0.5, centerV: 0.5, scale: 2)
            imageInvert = image.invert(imageRadial)
            imageColorRamp = image.colorRamp(imageInvert, startRed: 0, startGreen: 0, startBlue: 0, startAlpha: 0, endRed: 1, endGreen: 1, endBlue: 1, endAlpha: 1, lower: 0.02, upper: 0.4)
            imageSaturate = image.saturate(imageColorRamp)
            imageConstant = image.constant(red: 1, green: 1, blue: 1, alpha: 1)
            imageAlphaMask = image.alphaMask(color: imageConstant, mask: imageSaturate)
            image.result(color: imageAlphaMask)
            """);
        var id = made = graph.Nodes.Single(node => node.Name == SprayDropsName).Id;
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.Id != id ? node with { Name = material } : node with
        {
            Name = drops,
            ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes.Select(card => card.ChildGraph?.Nodes.Any(IsInWater) == true ? card with { ChildGraph = EndingInWater(card.ChildGraph!) } : card)] }
        })] };
    }

    private static bool IsInWater(GraphNodeSnapshot node) => node.Name == "In Water";

    // The life goes through the module End in Water of the library.
    private static GraphSnapshot EndingInWater(GraphSnapshot update)
    {
        var end = StandardModuleInstance.Create(CpuParticleModuleLibrary.EndInWaterId, Guid.NewGuid(), null, 0, 0);
        var field = update.Nodes.Single(IsInWater);
        var life = update.Connections.Single(edge => edge.TargetPortId == "life");
        return update with
        {
            Nodes = [.. update.Nodes, end.Node],
            Connections = [.. update.Connections.Where(edge => edge != life), life with { TargetNodeId = end.Node.Id, TargetPortId = end.In("Life") },
                new(field.Id, end.Node.Id, end.In("Density"), "density"), life with { SourceNodeId = end.Node.Id, SourcePortId = end.Out("Life") }]
        };
    }
}
