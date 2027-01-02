using System.Globalization;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Gpu;

/// <summary>#399 Add spray and Add foam (docs/design/fluid-spray.md): what a right click on a water adds to the effect.</summary>
public static class WaterSpray
{
    public const string PointsName = "Spray", DropsName = "Spray drops";
    private const int PerPoint = 30, Capacity = 32768, FoamCapacity = 8192;
    /// <summary>The standard module End in Water (Editor/Assets/Modules).</summary>
    private static readonly Guid EndInWaterModule = new("29000000-0000-4000-8000-00000000002c");
    public const string FoamPointsName = "Foam", FoamName = "Foam patches";
    /// <summary>The standard module Stay on Water.</summary>
    public static readonly Guid StayOnWaterModule = new("39900000-0000-4000-8000-000000000001");

    /// <summary>Whether <paramref name="node"/> of the effect, at any depth, is a Fluid 3D with water.</summary>
    public static bool IsWater(GraphNodeSnapshot node) => GpuParticleEditorService.IsFluid3D(node.Kind) &&
        GpuParticleEditorService.ReadState(node).Fluid3D?.Model == Fluid3DModel.Water;

    /// <summary>Why the water can have no spray and no foam, as a key of the translations; null when it can.</summary>
    public static string? Problem(GraphSnapshot effect, Guid water)
    {
        var waters = GpuPointSetSources.ScopeWaters(effect).ToArray();
        if (waters.FirstOrDefault(node => node.Id == water) is not { } found) return "Fluid3D.AddSpray.InGroup";
        if (found.Name.Trim().Length == 0 || found.Name != found.Name.Trim()) return "Fluid3D.AddSpray.NoName";
        return waters.Count(node => node.Name == found.Name) > 1 ? "Fluid3D.AddSpray.SameName" : null;
    }

    /// <summary>
    /// The effect with spray for one of its waters: the Event Points of the water in the Attribute Graph, and a GPU particle whose
    /// drops are born at them, fall, and end where they are back in the water. Or with foam: patches that lie on the water. Everything is ordinary cards that can be changed.
    /// </summary>
    public static GraphSnapshot Add(GraphSnapshot effect, Guid water, out Guid drops, bool foam = false)
    {
        if (Problem(effect, water) is { } problem) throw new InvalidOperationException(Settings.LocalizationService.Shared.Get(problem));
        var source = GpuPointSetSources.ScopeWaters(effect).Single(node => node.Id == water);
        var fluid = GpuParticleEditorService.ReadState(source).Fluid3D!;
        var cell = Math.Min(fluid.DomainWidth / fluid.Width, Math.Min(fluid.DomainHeight / fluid.Height, fluid.DomainDepth / fluid.Depth));
        var set = ShapeCards.FreeName(foam ? FoamPointsName : PointsName, PointSetTable.Names(effect));
        var name = ShapeCards.FreeName(foam ? FoamName : DropsName, WorldFieldTable.ScopeParticleSystems(effect).Select(node => node.Name));

        // The points.
        effect = GraphLayers.Ensure(effect, GraphLayer.Attribute, out var layer);
        var shapes = layer.ChildGraph ?? new([], []);
        var below = shapes.Nodes.Count == 0 ? 0 : shapes.Nodes.Max(node => node.Y) + 420;
        var points = Card(PointSetTable.EventsKind, set, 0, ("system", source.Name), ("events", foam ? PointSetTable.FoamEventsValue : PointSetTable.SprayEventsValue));
        if (foam) points = points with { Parameters = [.. points.Parameters!.Where(item => item.Id is not ("amount" or "fromSpeed")), Number("amount", 3000), Number("fromSpeed", .3)] };
        var output = Card(PointSetTable.OutputKind, "Point Set", 300, ("name", set));
        shapes = shapes with
        {
            Nodes = [.. shapes.Nodes, points with { Y = below }, output with { Y = below }],
            Connections = [.. shapes.Connections, new(points.Id, output.Id, "model", "points")]
        };

        // The drops.
        var material = ShapeCards.FreeName(foam ? "Foam material" : "Drop material", effect.Nodes.Select(node => node.Name));
        var added = Project.SnapshotLayout.ArrangeAll(Named(foam ? Foam(source.Name, set, cell) : Drops(source.Name, set, cell), foam ? FoamName : DropsName, name, material, out var made));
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

    private static NodeParameterSnapshot Number(string id, double value) => new(id, "float", JsonSerializer.SerializeToElement(value));

    private static GraphNodeSnapshot Card(string kind, string name, double x, params (string Id, string Value)[] values)
    {
        var definition = GraphNodeDefinition.Find(new(kind))!;
        return RenderGraphSchema.WithDefault(new(Guid.NewGuid(), definition.Kind, name, x, 0, definition.PortType, definition.PortCategory,
            Parameters: [.. values.Select(value => new NodeParameterSnapshot(value.Id, "string", JsonSerializer.SerializeToElement(value.Value)))]));
    }

    /// <summary>The graphs of a text in which a line "## path" starts the graph of that path. Each reading has ids of its own.</summary>
    private static GraphSnapshot Cards(string text)
    {
        var file = new EffectFile { AssetId = Guid.NewGuid() };
        foreach (var part in text.ReplaceLineEndings("\n").Split("## ", StringSplitOptions.RemoveEmptyEntries))
        {
            var lines = part.TrimEnd().Split('\n');
            file.Graphs.Add(lines[0], new() { Code = [.. lines[1..]] });
        }
        var read = EffectReader.ReadToOpen(file);
        if (read.Problems.Count > 0) throw new InvalidOperationException("The text of the spray or the foam is wrong: " + read.Problems[0]);
        return read.Graph with { AssetId = null, Lines = null };
    }

    // Most drops are small and slow, a few are large or fast. They leave as a cone around the point's direction. Their sizes go with
    // the cells of the water, so a large pool gets large drops.
    private static GraphSnapshot Drops(string water, string set, double cell)
    {
        string Metres(double cells) => Text(cells, cell);
        return Cards($$"""
            ## main
            `Spray drops` = particles(`Particle Input Material`: `Drop material`, runsOn: .Gpu, capacity: {{Capacity}})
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
            perEvent = eventsSoFar * {{PerPoint}}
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
            divide = spawnIndex / {{PerPoint}}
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
    }

    private static string Text(double cells, double cell) => Math.Max(1e-4, cells * cell).ToString("0.#####", CultureInfo.InvariantCulture);

    // Few large patches, which lie flat on the water, not many small ones: they lie on each other, and every layer makes the water whiter. A patch is dense where it is born.
    // Round holes open in it with its age, and what is left between them at the end are threads.
    private static GraphSnapshot Foam(string water, string set, double cell)
    {
        string Metres(double cells) => Text(cells, cell);
        return Cards($$"""
            ## main
            `Foam patches` = particles(`Particle Input Material`: `Foam material`, runsOn: .Gpu, capacity: {{FoamCapacity}})
            `Foam material` = material(resolution: 256, blend: 'alpha', emission: 1, doubleSided: true)
            ## Foam patches
            emission = emission()
            gpuSpriteRenderer = particle.spriteRenderer(material: `Particle Input Material`)
            `Particle Input Material` : input Material
            spawn = particle.spawn()
            update = particle.update()
            ## Foam patches/emission
            emissionStart = emissionStart()
            on emissionStart {
              initialBurst = burst(value: 0)
            }
            emitterRate = emitterRate(rate: 0)
            add = emitterRate + initialBurst
            output `Spawn requests` = requestedTotal
            eventsSoFar = pointSet.count(pointSet: {{Words.Text(set)}}, domain: 'events')
            perEvent = eventsSoFar * 1
            requestedTotal = add + perEvent
            ## Foam patches/gpuSpriteRenderer
            renderParticle = render.particle()
            render.output(position: renderParticle, right: rollAxes, up: rollAxes.up, size: renderParticle.size, color: renderParticle.color)
            rollAxes = render.rollAxes(right: (1, 0, 0), up: (0, 0, 1), angle: renderParticle.rotation)
            ## Foam patches/spawn
            spawn = particle.stageEvent()
            on spawn {
              particle.write(position: toTheEmitter, velocity: withTheWater, color: toColor, size: toVector2, life: life, rotation: turned)
            }
            particleAttributes = particle.read()
            random = randomScalar(seed: particleAttributes.seed, sampleIndex: 1)
            random2 = randomScalar(seed: particleAttributes.seed, sampleIndex: 2)
            random3 = randomScalar(seed: particleAttributes.seed, sampleIndex: 3)
            composeVector4 = vector4(0.93, 0.97, 1, 0.9)
            toColor = vector4ToColor(composeVector4)
            life = lerp(1.5, 3.5, random)
            lerp = lerp({{Metres(3)}}, {{Metres(7)}}, random2)
            toVector2 = scalarToVector2(lerp)
            turned = random3 * 6.2831853
            foam = pointSet.sample(index: floor, pointSet: {{Words.Text(set)}}, domain: 'vertex')
            spawnIndex = particle.spawnIndex()
            floor = floor(spawnIndex)
            readPointAttributes = pointSet.read(location: foam)
            toTheEmitter = transformPoint(matrix: emitterInput, point: readPointAttributes)
            emitterInput = particle.emitterInput()
            break = breakVector2(readPointAttributes.UV1)
            toVector3 = scalarToVector3(break)
            withTheWater = readPointAttributes.Normal * toVector3
            ## Foam patches/update
            update = particle.stageEvent()
            on update {
              particle.write(position: moved, velocity: `In Water`.velocity, life: inTheBox)
            }
            particleAttributes = particle.read()
            toVector3 = scalarToVector3(particleAttributes.stepDelta)
            way = `In Water`.velocity * toVector3
            moved = particleAttributes + way
            inTheBox = particleAttributes.life * `In Water`.inside
            `In Water` = particle.worldField(field: {{Words.Text(water)}})
            ## Foam material
            imageParticleSeed = image.particleSeed()
            ownPlaceInTheNoise = image.warpUV(offset: imageParticleSeed, amplitude: 9, center: 0.5)
            aPartOfALargeNoise = image.transformUV(uv: ownPlaceInTheNoise, scaleU: 0.125, scaleV: 0.125, offsetU: 0, offsetV: 0, angle: 0, centerU: 0, centerV: 0)
            fromTheHole = image.noise(uv: aPartOfALargeNoise, scaleU: 32, scaleV: 32, turnsU: 0, turnsV: 0, octaves: 1, gain: 0.5, noiseDistance: .Euclidean, angle: 0, frequency: 2, spread: 0, seconds: 10, noise: 'worleyF1', stretch: false, seed: 1)
            imageParticleNormalizedAge = image.particleNormalizedAge()
            holeGrows = image.linear(uv: imageParticleNormalizedAge, directionU: 1, directionV: 0, offset: -0.3)
            outsideTheHole = fromTheHole - holeGrows
            softEdgeOfTheHole = image.smoothstep(outsideTheHole, lower: 0, upper: 0.3)
            imageRadial = image.radial(centerU: 0.5, centerV: 0.5, scale: 2)
            imageInvert = image.invert(imageRadial)
            roundPatch = image.smoothstep(imageInvert, lower: 0, upper: 0.5)
            patchWithHoles = roundPatch * softEdgeOfTheHole
            imageConstant = image.constant(red: 1, green: 1, blue: 1, alpha: 1)
            imageAlphaMask = image.alphaMask(color: imageConstant, mask: patchWithHoles)
            image.result(color: imageAlphaMask)
            """);
    }

    // The cards of a text with names that are free in the effect, and the module of the library between the water and the particle.
    private static GraphSnapshot Named(GraphSnapshot graph, string made, string name, string material, out Guid id)
    {
        var found = id = graph.Nodes.Single(node => node.Name == made).Id;
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.Id != found ? node with { Name = material } : node with
        {
            Name = name,
            ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes.Select(card => card.ChildGraph?.Nodes.Any(IsInWater) != true ? card
                : card with { ChildGraph = made == FoamName ? StayingOnWater(card.ChildGraph!) : EndingInWater(card.ChildGraph!) })] }
        })] };
    }

    // The velocity of the water goes through the module Stay on Water of the library.
    private static GraphSnapshot StayingOnWater(GraphSnapshot update)
    {
        var stay = StandardModuleInstance.Create(StayOnWaterModule, Guid.NewGuid(), null, 0, 0);
        var field = update.Nodes.Single(IsInWater);
        return update with
        {
            Nodes = [.. update.Nodes, stay.Node],
            Connections = [.. update.Connections.Select(edge => edge.SourceNodeId == field.Id && edge.SourcePortId == "velocity"
                    ? edge with { SourceNodeId = stay.Node.Id, SourcePortId = stay.Out("Velocity") } : edge),
                new(field.Id, stay.Node.Id, stay.In("Water Velocity"), "velocity"), new(field.Id, stay.Node.Id, stay.In("Density"), "density")]
        };
    }

    private static bool IsInWater(GraphNodeSnapshot node) => node.Name == "In Water";

    // The life goes through the module End in Water of the library.
    private static GraphSnapshot EndingInWater(GraphSnapshot update)
    {
        var end = StandardModuleInstance.Create(EndInWaterModule, Guid.NewGuid(), null, 0, 0);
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
