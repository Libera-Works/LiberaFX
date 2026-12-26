using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Samples;
using LiberaFx.Tests;
using System.Text.Json.Nodes;
using System.Text.Json;

// Engine comparison (#144): the packages and the shared spec the engine-side comparisons read
// (Tools/Benchmarks/Unity, Tools/Benchmarks/Unreal). Every package is the graph of the CpuFountain sample with the values that
// it had until #368, so that new measurements can be compared with old ones;
// the simulation variants only change the container's rate and capacity, so the benchmark is the sample.
//   engine-fountain-visual.lfxp      the sample as shipped
//   engine-fountain-sim-1/8/10/32/64/128/1k/10k  the same graph emitting for about that many live particles
//                                    (8 to 128, #394: from which size on preparing the particles of all effects together pays)
//   engine-fountain-cubes[-opaque][-sorted]  #394: a turned cube for each particle, blended as alpha or opaque, unsorted or by depth
//   engine-fountain-cubes-engine  the same with an Engine Material (builtin:unlit-color)
//   engine-fountain-points-<N>x<1|1k>  #256: ONE effect drawing N fountains at the N points of the shared name
//                                    LiberaComparison/Fountains (External Points, From = Shared name), each emitting
//                                    for ~1 or ~1,000 live particles: the point-passing column of the scaling comparison
//   engine-fountain-signals-1/1k     #394: ONE effect whose Spawnable Group "Fountain" holds the whole sim-1 / sim-1k; the
//                                    game's signal "Fountain" with a position starts one more instance there, which
//                                    never ends: the column "signals" of the scaling comparison
//   engine-fountain-particle-color-1k.lfxp  #265: sim-1k whose Procedural Material's colour is a per-particle
//                                    value (Spawn's random direction in Custom 0-2, linked to a material
//                                    Parameter): a batch that loses its members' material values draws differently
//   engine-fountain-time-1k.lfxp     #300: sim-1k whose Procedural Material's colour is half the effect's local time and whose
//                                    Render Graph sizes the sprites by Time (#368):
//                                    effects of different ages share one draw and must each keep their own time
//   engine-fountain-template.lfxp    #151 stage 0: the engine's Fountain template rebuilt at 10000/s
//                                    (EngineComparisonTemplateFixture)
//   engine-fountain-scroll-1k.lfxp   #300: sim-1k whose Procedural Material is a noise that scrolls with the effect's local
//                                    time, the usual reason a material reads it (timings)
//   engine-fountain-spec.json        the sample's values (lifetime, size, colour, velocity, gravity, curves, rates)
//                                    that the engine-native fountains are built from
internal static class EngineComparisonFixtures
{
    private static GraphSnapshot Fountain()
    {
        var root = new ParticleSamples.Builder();
        root.System(true, 0, 300, 3, [.2, .65, 1, 1]);
        return ParticleSamples.Place(root.Graph with { AutoDestroyWhenIdle = false }, "CpuFountain");
    }

    public static void Write(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Use an absolute new isolated fixture directory.");
        Directory.CreateDirectory(directory);
        var graph = Fountain();
        var container = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        var nodes = All(graph).ToArray();
        double[] Values(string name, string parameter)
        {
            var value = nodes.Single(node => node.Name == name).Parameters!.Single(item => item.Id == parameter).Value;
            return value.ValueKind == JsonValueKind.Array ? value.EnumerateArray().Select(item => item.GetDouble()).ToArray() : [value.GetDouble()];
        }
        var lifetime = Values("Particle lifetime", "value")[0];
        var rate = container.Parameters!.Single(item => item.Id == "rate").Value.GetDouble();
        var fade = nodes.Single(node => node.Name == "Fade out curve");
        var spec = new JsonObject
        {
            ["lifetime"] = lifetime,
            ["size"] = Values("Glow diameter", "value")[0],
            ["color"] = Array(Values("Initial tint", "value")),
            ["velocityBase"] = Array(Values("Upward velocity", "b")),
            ["velocitySpread"] = Array(Values("Spread", "b")),
            ["gravity"] = Array(Values("Velocity + gravity", "acceleration")),
            ["alphaCurve"] = Array(CurveKeys(fade)),
            ["visualRate"] = rate,
            ["rate10"] = 10 / lifetime,
            ["rate1k"] = 1000 / lifetime,
            ["rate10k"] = 10000 / lifetime,
        };
        File.WriteAllText(Path.Combine(directory, "engine-fountain-spec.json"), spec.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
        File.WriteAllBytes(Path.Combine(directory, "engine-fountain-visual.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        foreach (var (label, live) in new[] { ("1", 1), ("8", 8), ("10", 10), ("32", 32), ("64", 64), ("128", 128), ("1k", 1000), ("10k", 10000) })
        {
            var variant = graph with { Nodes = graph.Nodes.Select(node => node.Id != container.Id ? node : node with { Parameters =
            [
                .. node.Parameters!.Where(item => item.Id is not "rate" and not "capacity"),
                new("rate", "float", JsonSerializer.SerializeToElement(live / lifetime)),
                new("capacity", "int", JsonSerializer.SerializeToElement(Math.Max(64, live * 2))),
            ] }).ToArray() };
            File.WriteAllBytes(Path.Combine(directory, $"engine-fountain-sim-{label}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(variant)));
            if (label is "1" or "1k") WriteSignalled(Path.Combine(directory, $"engine-fountain-signals-{label}.lfxp"), variant, container.Id);
            if (label == "1k")
                File.WriteAllBytes(Path.Combine(directory, "engine-fountain-particle-color-1k.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(WithParticleColor(variant))));
            if (label == "1k")
                File.WriteAllBytes(Path.Combine(directory, "engine-fountain-time-1k.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(WithTimeColor(variant))));
            if (label == "1k")
                File.WriteAllBytes(Path.Combine(directory, "engine-fountain-scroll-1k.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(WithScrollingNoise(variant))));
        }
        foreach (var (name, sort, blend) in new[] { ("cubes", ParticleSort.None, "alpha"), ("cubes-sorted", "ViewDepth", "alpha"),
            ("cubes-opaque", ParticleSort.None, "opaque"), ("cubes-opaque-sorted", "ViewDepth", "opaque"), ("cubes-engine", ParticleSort.None, "") })
            File.WriteAllBytes(Path.Combine(directory, $"engine-fountain-{name}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(WithCubes(graph, container.Id, sort, blend))));
        var saved = SharedPointNames.Current;
        SharedPointNames.Current = [new SharedPointName(PointsId, PointsName, [])];
        try
        {
            foreach (var count in new[] { 10, 100, 500 })
                foreach (var (label, live) in new[] { ("1", 1), ("1k", 1000) })
                {
                    var points = FromSharedPoints(graph, container.Id, count * live / lifetime, Math.Max(64, count * live * 2));
                    GraphValidator.ValidateDocument(points);
                    File.WriteAllBytes(Path.Combine(directory, $"engine-fountain-points-{count}x{label}.lfxp"),
                        SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(points)));
                }
        }
        finally { SharedPointNames.Current = saved; }
        File.WriteAllBytes(Path.Combine(directory, "engine-fountain-template.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(EngineComparisonTemplateFixture.Create(graph))));
    }

    // #394: about 60 cubes in place of the sprites, turned and stretched, with the sample's Procedural Material blended as asked
    // (alpha: the order
    // of the draws shows in the picture (Libera.Runtime.ModelBatching)), or with an Engine Material when blend is empty.
    static GraphSnapshot WithCubes(GraphSnapshot graph, Guid container, string sort, string blend)
    {
        var system = graph.Nodes.Single(node => node.Id == container);
        var child = system.ChildGraph!;
        var sprite = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw");
        var draw = Node("CpuParticleModelDraw", "Cubes", (ParticleSort.ParameterId, "string", sort)) with { Id = sprite.Id };
        var output = draw.ChildGraph!.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var values = new[] { ("xAxis", new[] { 0.8, 0.6, 0 }), ("yAxis", new[] { -0.6, 0.8, 0 }), ("zAxis", new[] { 0, 0, 1.0 }), ("scale", new[] { 0.12, 0.3, 0.2 }) }
            .Select(item => (Port: item.Item1, Node: Node("FloatX3", item.Item1, ("value", "vector3", item.Item2)))).ToArray();
        draw = draw with { ChildGraph = draw.ChildGraph with
        {
            Nodes = [.. draw.ChildGraph.Nodes, .. values.Select(item => item.Node)],
            Connections = [.. draw.ChildGraph.Connections.Where(edge => edge.TargetNodeId != output.Id || values.All(item => item.Port != edge.TargetPortId)),
                .. values.Select(item => new GraphConnectionSnapshot(item.Node.Id, output.Id, item.Port, GraphNodeDefinition.Find(item.Node.Kind)!.OutputPorts?.FirstOrDefault()?.Id))],
        } };
        var input = Node("CpuParticleInputModel", "Model");
        var model = Node("EngineModel", "Cube", ("assetPath", "string", "/Engine/BasicShapes/Cube.Cube"));
        var changed = system with
        {
            Parameters = [.. system.Parameters!.Where(item => item.Id is not "rate" and not "capacity"),
                new("rate", "float", JsonSerializer.SerializeToElement(60.0)), new("capacity", "int", JsonSerializer.SerializeToElement(256))],
            ChildGraph = child with
            {
                Nodes = [.. child.Nodes.Where(node => node.Id != sprite.Id), draw, input],
                Connections = [.. child.Connections, new(input.Id, draw.Id, "model", "value")],
            },
        };
        var procedural = graph.Nodes.Single(node => node.Kind.Value == "ProceduralMaterial");
        var material = blend.Length != 0
            ? procedural with { Parameters = [.. procedural.Parameters!.Where(item => item.Id != "blend"), new("blend", "string", JsonSerializer.SerializeToElement(blend))] }
            : Node("EngineMaterial", "Material", ("materialSchema", "string", RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, "builtin:unlit-color", "Cube material",
                [new("Color", "vector", JsonSerializer.SerializeToElement(new[] { 1d, 1, 1, 1 }))])]))) with { Id = procedural.Id };
        return graph with
        {
            Nodes = [.. graph.Nodes.Where(node => node.Id != container && node.Id != procedural.Id), material, changed, model],
            Connections = [.. graph.Connections.Where(edge => blend.Length != 0 || edge.TargetNodeId != procedural.Id),
                new(model.Id, container, CpuParticleSchema.PortId(input.Id), "value")],
        };
    }

    // #256: the shared name the point-passing fixtures read; the engine publishes N points under it.
    internal const string PointsName = "LiberaComparison/Fountains";
    internal static readonly Guid PointsId = new("25600000-0000-0000-0000-000000000001");
    const string PointsSet = "Fountains";

    // The sample with its particles born at a random point of the shared name instead of at the emitter (Spawn:
    // Point Set Sample on the vertices → Point Set Read Position), the rate and capacity for every fountain.
    static GraphSnapshot FromSharedPoints(GraphSnapshot graph, Guid container, double rate, int capacity)
    {
        GraphSnapshot Rewire(GraphSnapshot current)
        {
            var nodes = current.Nodes.Select(node => node with
            {
                ChildGraph = node.ChildGraph is { } child ? Rewire(child) : null,
                Parameters = node.Id != container ? node.Parameters :
                [
                    .. node.Parameters!.Where(item => item.Id is not "rate" and not "capacity"),
                    new("rate", "float", JsonSerializer.SerializeToElement(rate)),
                    new("capacity", "int", JsonSerializer.SerializeToElement(capacity)),
                ],
            }).ToList();
            var edges = current.Connections.ToList();
            var emitter = nodes.SingleOrDefault(node => node.Name == "Emitter position");
            if (emitter is null) return current with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
            var wire = edges.Single(edge => edge.SourceNodeId == emitter.Id && edge.TargetPortId == "position");
            edges.Remove(wire);
            var sample = Node("PointSetSample", "A fountain's point", ("pointSet", "string", PointsSet), ("domain", "string", "vertex"));
            var read = Node("PointSetRead", "Its position");
            nodes.Add(sample);
            nodes.Add(read);
            edges.Add(new(sample.Id, read.Id, "location", "location"));
            edges.Add(new(read.Id, wire.TargetNodeId, "position", "Position"));
            return current with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
        }
        var rewired = Rewire(graph);
        var external = Node(PointSetTable.ExternalPointsKind, "Every fountain", ("source", "string", "shared"),
            ("shared", "string", PointsId.ToString("D")), ("sharedName", "string", PointsName));
        var output = Node(PointSetTable.OutputKind, "Point Set", ("name", "string", PointsSet));
        var layer = Node(GraphLayers.AttributeLayerKind, "Attribute Graph") with
        {
            ChildGraph = new([external, output], [new(external.Id, output.Id, "model", "points")]),
        };
        return rewired with { Nodes = [.. rewired.Nodes, layer] };
    }

    // #394: the sample as one Spawnable Group. Its emitter is the instance's own place, which the signal's position gives.
    internal const string SignalName = "Fountain";

    static void WriteSignalled(string path, GraphSnapshot graph, Guid container)
    {
        var place = Node("InstanceMatrix", "Its place");
        var group = Node("SpawnableGroup", "Fountain") with
        {
            ChildGraph = graph with
            {
                Nodes = [.. graph.Nodes, place],
                // In place of the owner's matrix, which is the whole effect's.
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != container || edge.TargetPortId != "emitterMatrix"),
                    new(place.Id, container, "emitterMatrix", "value")],
            },
        };
        var positionSignal = GraphNodeDefinition.All.Single(item => item.Kind.Value == "InputSignal").Parameters.Single(item => item.Id == "valueType").Type;
        var signal = Node("InputSignal", "Fountain", ("name", "string", SignalName), ("valueType", positionSignal, 7)); // 7: Position
        var transform = Node("Transform", "The signal's position");
        var root = new GraphSnapshot([signal, transform, group],
        [
            new(signal.Id, group.Id, "spawn", "then"),
            new(signal.Id, transform.Id, "position", "value"),
            new(transform.Id, group.Id, "instanceMatrix", "value"),
        ]) { AutoDestroyWhenIdle = false };
        GraphValidator.ValidateDocument(root);
        var package = SpawnableGroupPackage.Compile(root);
        if (package.Templates is not [{ InstanceMatrixInput: not null }])
            throw new InvalidOperationException("The signalled fountain is one Spawnable Group that reads its Instance Matrix.");
        File.WriteAllBytes(path, SpawnableGroupPackageBinary.Serialize(package));
    }

    // #265: a per-particle value the material reads from the per-particle material values (the buffer a batch
    // gathers from its members), in both engines: Spawn writes the random direction it already draws to a custom attribute,
    // the sprite renderer links it to the material's Parameter "Tint", and the material's colour is (Tint.xyz,
    // texture alpha). Particle Color is not enough: Unity draws it from the instance colour, not that buffer.
    static readonly Guid TintId = new("26500000-0000-0000-0000-000000000002");

    static GraphSnapshot WithParticleColor(GraphSnapshot graph)
    {
        var recipe = new ProceduralRecipe
        {
            Operations =
            [
                new() { Id = new("26500000-0000-0000-0000-000000000001"), Kind = 30 }, // Texture Sample
                ProceduralResourceSchema.CreatePixel(38, 0) with { Id = TintId, ParameterName = "Tint", ParameterWidth = 3 },
            ],
            OutputRegister = 1,
            OutputChannels =
            [
                new() { Register = 2, Channel = 0 }, new() { Register = 2, Channel = 1 },
                new() { Register = 2, Channel = 2 }, new() { Register = 1, Channel = 3 },
            ],
        };
        GraphSnapshot Rewrite(GraphSnapshot current) => current with { Nodes = current.Nodes.Select(node =>
        {
            var child = node.ChildGraph is { } nested ? Rewrite(nested) : null;
            if (CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn" && child is not null) child = WriteCustom(child);
            node = node with { ChildGraph = child };
            if (CpuParticleSchema.IsContainer(node.Kind)) return ParticleAttributeFixtures.With(node, ("Direction", "FloatX3"));
            if (node.Kind.Value == "ProceduralMaterial")
                return ProceduralPixelGraph.WithRecipe(node, recipe);
            if (node.Kind.Value == "CpuParticleSpriteDraw")
                return node with { Parameters = [.. (node.Parameters ?? []).Where(item => item.Id != ParticleMaterialBindings.ParameterId),
                    new(ParticleMaterialBindings.ParameterId, "string", ParticleMaterialBindings.Write(null, [new(TintId, ParticleAttributeFixtures.Pin("Direction"), 0, "XYZ")]))] };
            return node;
        }).ToArray() };
        return Rewrite(graph);
    }

    // Every colour channel = local time x 0.5 (below 1 for the first two seconds); alpha = the texture's.
    static GraphSnapshot WithTimeColor(GraphSnapshot graph)
    {
        var half = ProceduralResourceSchema.CreatePixel(1, 0) with { Id = new("30000000-0000-0000-0000-000000000003"), Values = [.5f, .5f, .5f, 1, 0, 0, 0, 0, 0, 0, 0, 0] };
        var recipe = new ProceduralRecipe
        {
            Operations =
            [
                new() { Id = new("30000000-0000-0000-0000-000000000001"), Kind = 30 }, // Texture Sample
                ProceduralResourceSchema.CreatePixel(2, 0) with { Id = new("30000000-0000-0000-0000-000000000002") }, // Time
                half,
                ProceduralResourceSchema.CreatePixel(18, 2) with { Id = new("30000000-0000-0000-0000-000000000004"), InputB = 3 }, // Multiply
            ],
            OutputRegister = 1,
            OutputChannels =
            [
                new() { Register = 4, Channel = 0 }, new() { Register = 4, Channel = 1 },
                new() { Register = 4, Channel = 2 }, new() { Register = 1, Channel = 3 },
            ],
        };
        return SizedByTime(WithMaterial(graph, recipe));
    }

    // #368: the sprite's Render Graph makes every sprite 0.4 to 1 times its size in the first 1.2 seconds, by Time.
    static GraphSnapshot SizedByTime(GraphSnapshot graph) => graph with { Nodes = graph.Nodes.Select(node =>
    {
        node = node with { ChildGraph = node.ChildGraph is { } nested ? SizedByTime(nested) : null };
        if (node.Kind.Value != "CpuParticleSpriteDraw") return node;
        var render = RenderGraphSchema.WithDefault(node).ChildGraph!;
        var output = render.Nodes.Single(item => item.Kind.Value == RenderGraphSchema.OutputKind);
        var particle = render.Connections.Single(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "size");
        var (time, grow, clamp, both, size) = (Node("Time", "Seconds"), Node("Mad", "Growth", ("b", "float", .5), ("c", "float", .4)),
            Node("Saturate", "At most its size"), Node("ScalarToVector2", "Both sides"), Node("MultiplyVector2", "Size"));
        return node with { ChildGraph = render with
        {
            Nodes = [.. render.Nodes, time, grow, clamp, both, size],
            Connections = [.. render.Connections.Where(edge => edge != particle), particle with { TargetNodeId = size.Id, TargetPortId = "a" },
                new(time.Id, grow.Id, "a"), new(grow.Id, clamp.Id, "a", "value"), new(clamp.Id, both.Id, "a", "value"),
                new(both.Id, size.Id, "b"), new(size.Id, output.Id, "size")],
        } };
    }).ToArray() };

    // Every colour channel = a noise of 4 x 4 cells that scrolls by one cell a second; alpha = the texture's.
    static GraphSnapshot WithScrollingNoise(GraphSnapshot graph)
    {
        var noise = ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.NoiseKind, 0); // scale (x, y), whole turns (x, y); the last value is seconds
        return WithMaterial(graph, new ProceduralRecipe
        {
            Operations =
            [
                new() { Id = new("30000000-0000-0000-0000-000000000005"), Kind = 30 }, // Texture Sample
                noise with { Id = new("30000000-0000-0000-0000-000000000006"), Mode = NoiseCard.Value, Values = [4, 4, 0, 1, .. noise.Values.Skip(4).Take(7), 4] },
            ],
            OutputRegister = 1,
            OutputChannels =
            [
                new() { Register = 2, Channel = 0 }, new() { Register = 2, Channel = 1 },
                new() { Register = 2, Channel = 2 }, new() { Register = 1, Channel = 3 },
            ],
        });
    }

    static GraphSnapshot WithMaterial(GraphSnapshot graph, ProceduralRecipe recipe)
    {
        GraphSnapshot Rewrite(GraphSnapshot current) => current with { Nodes = current.Nodes.Select(node =>
        {
            node = node with { ChildGraph = node.ChildGraph is { } nested ? Rewrite(nested) : null };
            return node.Kind.Value != "ProceduralMaterial" ? node : ProceduralPixelGraph.WithRecipe(node, recipe);
        }).ToArray() };
        return Rewrite(graph);
    }

    // Spawn: the random direction → the custom attribute Direction.
    static GraphSnapshot WriteCustom(GraphSnapshot spawn)
    {
        var output = spawn.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var direction = spawn.Nodes.Single(node => node.Name == "Deterministic random direction");
        return spawn with { Connections = [.. spawn.Connections, new(direction.Id, output.Id, ParticleAttributeFixtures.Pin("Direction"), "value")] };
    }

    static GraphNodeSnapshot Node(string kind, string name, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.All.SingleOrDefault(item => item.Kind.Value == kind) ?? GraphNodeDefinition.All.Single(item => item.TypeName == kind);
        return RenderGraphSchema.WithDefault(new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType,
            definition.PortCategory, Parameters: values.Select(value =>
                new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value))).ToArray()));
    }

    static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) =>
        graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? [node, .. All(child)] : new[] { node });

    static JsonArray Array(IEnumerable<double> values) => new(values.Select(value => (JsonNode)JsonValue.Create(value)!).ToArray());

    // The fade curve's (time, value) keys; the sample's curve is linear.
    static IEnumerable<double> CurveKeys(GraphNodeSnapshot curve)
    {
        var snapshot = curve.Curve ?? throw new InvalidDataException("Fade out curve has no keys.");
        foreach (var key in snapshot.Keys) { yield return key.TimeSeconds; yield return key.Value; }
    }
}
