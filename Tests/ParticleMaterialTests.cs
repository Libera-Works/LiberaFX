using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Sprite;

namespace LiberaFx.Tests;

internal static class ParticleMaterialTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
    private static NodeParameterSnapshot Param(string name, string type, object value) =>
        new(name, type, JsonSerializer.SerializeToElement(value));
    private static GraphNodeSnapshot Node(string kind, params NodeParameterSnapshot[] parameters)
    {
        var d = GraphNodeDefinition.Find(new(kind))!;
        return RenderGraphSchema.WithDefault(new(Guid.NewGuid(), d.Kind, d.Name, 0, 0, d.PortType, d.PortCategory, Parameters: parameters));
    }
    internal static void Run()
    {
        var draw = GraphNodeDefinition.Find(new("CpuParticleSpriteDraw"))!;
        Require(draw.Parameters.Where(p => !p.Hidden).Select(p => p.Id).SequenceEqual([ParticleSort.ParameterId,
                ParticleSort.MethodParameterId, ParticleSort.CellsParameterId, ParticleSort.BucketsParameterId, "frameBlend", "drawScale", RenderTargets.BlendParameterId,
                .. RendererBounds.ParameterIds]),
            "Sprite Draw must expose only the sort, frame blending, scale, the Slot blend override and the bounds; material is its only input and alone decides the blending (#342).");
        var material = Node("ProceduralMaterial");
        var system = Node("CpuParticle") with { ChildGraph = CpuParticleSchema.CreateChild(new("CpuParticle")) };
        var boundary = system.ChildGraph.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleInputMaterial");
        var spawn = system.ChildGraph.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleSpawn");
        var output = spawn.ChildGraph!.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleAttributesOutput");
        var scalar = Node("CpuParticleSetMaterial", Param("parameterName", "string", "A"), Param("value", "float", .25));
        var vector = Node("CpuParticleSetMaterial", Param("type", "string", "FloatX3"), Param("parameterName", "string", "B"), Param("value", "vector3", new[] { .1, .2, .3 }));
        spawn = spawn with { ChildGraph = spawn.ChildGraph with
        {
            Nodes = [.. spawn.ChildGraph.Nodes, scalar, vector],
            Connections = [.. spawn.ChildGraph.Connections, new(output.Id, scalar.Id, "signal", "then"), new(scalar.Id, vector.Id, "signal", "then")]
        } };
        system = system with { ChildGraph = system.ChildGraph with
        {
            Nodes = system.ChildGraph.Nodes.Select(n => n.Id == spawn.Id ? spawn : n).ToArray()
        } };
        ProceduralPixelOperation Read(string name, int width) => ProceduralResourceSchema.CreatePixel(38, 0) with { ParameterName = name, ParameterWidth = width };
        var recipe = new ProceduralRecipe
        {
            Operations = [Read("A", 1), Read("B", 3), ProceduralResourceSchema.CreatePixel(17, 1) with { InputB = 2 }],
            OutputRegister = 3
        };
        GraphSnapshot Graph(ProceduralRecipe r) => new([ProceduralPixelGraph.WithRecipe(material, r), system],
            [new(material.Id, system.Id, CpuParticleSchema.PortId(boundary.Id), "value")]);
        var graph = Graph(recipe);
        var package = SpawnableGroupPackage.Compile(graph);
        if (Environment.GetEnvironmentVariable("LIBERAFX_PARTICLE_MATERIAL_FIXTURES") is { } fixtureDirectory)
        {
            Directory.CreateDirectory(fixtureDirectory);
            File.WriteAllBytes(Path.Combine(fixtureDirectory, "Named.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
            WriteRenderFixture(fixtureDirectory);
        }
        else
        {
            // The fixtures carry their own checks (Sprite editor Apply keeps a Procedural Material): build them anyway.
            var scratch = Directory.CreateTempSubdirectory("liberafx-particle-material-").FullName;
            try { WriteRenderFixture(scratch); } finally { Directory.Delete(scratch, true); }
        }
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        var root = render.RootElement;
        var descriptor = root.GetProperty("cpuParticles")[0];
        Require(!descriptor.TryGetProperty("flipbook", out _) && descriptor.GetProperty("proceduralMaterial").GetGuid() == material.Id,
            "Draw must use the explicit material without a legacy flipbook descriptor.");
        Require(root.GetProperty("proceduralResources").EnumerateArray().All(resource => !resource.TryGetProperty("recipe", out _)),
            "The steps of a material are in its definition only (#589).");
        var reads = PixelProgramCompilerTests.ParticleParams(root.GetProperty("proceduralResources")[0].GetProperty("definition").GetBytesFromBase64())
            .OrderBy(values => values[1]).ToArray();
        Require(reads.Length == 2 && reads[0][..3].SequenceEqual([0f, 0f, 1f]) && reads[1][..3].SequenceEqual([0f, 1f, 3f]),
            "Named scalar and Vector3 must occupy x and yzw in the same block.");
        var restored = SpawnableGroupPackage.Compile(JsonSerializer.Deserialize<GraphSnapshot>(JsonSerializer.Serialize(graph))!);
        Require(restored.CpuPrograms.SequenceEqual(package.CpuPrograms) && SpawnablePackageBinaryTests.SameRender(restored.RootRenderConfiguration, package.RootRenderConfiguration),
            "Packing and generated node IDs must remain stable across saves.");
        try
        {
            SpawnableGroupPackage.Compile(Graph(recipe with { Operations = [Read("A", 2)], OutputRegister = 1 }));
            throw new Exception("Conflicting parameter widths were accepted.");
        }
        catch (InvalidDataException) { }
        try
        {
            SpawnableGroupPackage.Compile(Graph(recipe with { Operations = [Read("A", 1), Read("Nobody", 1), ProceduralResourceSchema.CreatePixel(17, 1) with { InputB = 2 }] }));
            throw new Exception("A particle value that nothing writes was a silent 0.");
        }
        catch (InvalidDataException error) when (error.Message.Contains("'Nobody' has no link") && error.Message.Contains("Renderer")) { }
        // A step that the picture does not use reads nothing.
        SpawnableGroupPackage.Compile(Graph(recipe with { Operations = [.. recipe.Operations, Read("Nobody", 1)] }));
        var age = ProceduralResourceSchema.CreatePixel(33, 0);
        var scale = ProceduralResourceSchema.CreatePixel(1, 0) with { Values = [4, 4, 4, 4, 0, 0, 0, 0, 0, 0, 0, 0] };
        var multiply = ProceduralResourceSchema.CreatePixel(18, 1) with { InputB = 2 };
        var flipbook = ProceduralResourceSchema.CreatePixel(39, 0) with { InputB = 3, Values = [2, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0] };
        var flipRecipe = new ProceduralRecipe { Operations = [age, scale, multiply, flipbook], OutputRegister = 4 };
        using var flipRender = JsonDocument.Parse(SpawnableGroupPackage.Compile(Graph(flipRecipe)).RootRenderConfiguration);
        var flipSteps = PixelProgramCompilerTests.StepKinds(flipRender.RootElement.GetProperty("proceduralResources")[0].GetProperty("definition").GetBytesFromBase64());
        Require(flipSteps.Contains(LiberaFx.Converter.Cpu.PixelStepKind.FlipbookUv) && flipSteps.Contains(LiberaFx.Converter.Cpu.PixelStepKind.Particle),
            "Pruning must preserve the FlipbookUV phase input and its particle age dependency.");
        WithoutAMaterial();
        TypeOfTheCard();
        Console.WriteLine("Particle material packing, type checks and FlipbookUV compilation passed.");
        ParticleMaterialBindingTests.Run();
    }
    /// <summary>#647: sprites without a material share one plain Procedural Material, and a wired one keeps its own; metaballs get one with a light from the camera.</summary>
    private static void WithoutAMaterial()
    {
        GraphNodeSnapshot System() => Node("CpuParticle") with { ChildGraph = CpuParticleSchema.CreateChild(new("CpuParticle")) };
        static bool IsMaterial(GraphNodeSnapshot node) => ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial";
        GraphNodeSnapshot first = System(), second = System(), wired = System(), own = Node("ProceduralMaterial");
        var pin = CpuParticleSchema.PortId(wired.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleInputMaterial").Id);
        var graph = new GraphSnapshot([own, first, second, wired], [new(own.Id, wired.Id, pin, "value")]);
        var lowered = PlainMaterials.Lower(graph);
        var plain = lowered.Nodes.Single(node => IsMaterial(node) && node.Id != own.Id);
        Require(lowered.Connections.Where(edge => edge.SourceNodeId == plain.Id).Select(edge => edge.TargetNodeId).ToHashSet().SetEquals([first.Id, second.Id]) &&
            lowered.Connections.Count(edge => edge.TargetNodeId == wired.Id) == 1, "Only the sprites without a material get the plain one, and they share it.");
        Require(JsonSerializer.Serialize(PlainMaterials.Lower(lowered)) == JsonSerializer.Serialize(lowered) &&
            JsonSerializer.Serialize(PlainMaterials.Lower(graph)) == JsonSerializer.Serialize(lowered), "The plain material is the same each time, and is not added twice.");
        Require(graph.Nodes.Count(IsMaterial) == 1, "The author's graph stays as it is.");
        var slots = PlainMaterials.Lower(RenderTargetTests.CpuSample(out _, material: false));
        Require(ProceduralResourceSchema.ReadEffective(slots.Nodes.Single(IsMaterial)).Operations.Single().Kind == (uint)PictureKind.ParticleColor,
            "In a render target slot no engine multiplies by the particle's colour: the plain sprite writes it itself.");
        foreach (var sample in new[] { "CpuMetaball", "GpuMetaball", "DirectMetaball" })
        {
            var metaballs = PlainMaterials.Lower(DirectDrawSchema.Lower(RunsOnLowering.Lower(BundledSamples.Open(sample))));
            var look = ProceduralResourceSchema.ReadEffective(metaballs.Nodes.Single(IsMaterial));
            Require(look.Blend == "opaque" && look.Operations.Length == 2 && look.Operations[1].Values[2] == .3f, sample + ": the plain metaball is opaque and has a light from the camera.");
        }
    }
    /// <summary>#361: one card with a Type; another type takes the value and the wire of the old one away, and one undo brings both back.</summary>
    private static void TypeOfTheCard()
    {
        Require(GraphNodeDefinition.AuthoringCore.Where(node => node.TypeName.StartsWith("CpuParticleSetMaterial", StringComparison.Ordinal))
            .Select(node => node.TypeName).SequenceEqual(["CpuParticleSetMaterial"]), "Set Material Param is one card.");
        Require(GraphNodeDefinition.AuthoringCore.Where(node => node.TypeName.StartsWith("CpuParticleReadById", StringComparison.Ordinal))
            .Select(node => node.TypeName).SequenceEqual(["CpuParticleReadById"]), "Read Particle By ID is one card.");
        var history = new LiberaFx.Models.Commands.UndoRedoManager();
        var graph = new LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel(history);
        var particle = graph.CreateNode(GraphNodeDefinition.Find(new("CpuParticle"))!.Kind);
        Require(graph.EnterGraph(particle) && graph.EnterGraph(graph.Nodes.Single(node => node.Definition.TypeName == "CpuParticleUpdate")), "The Update stage opens.");
        var card = graph.CreateNode(GraphNodeDefinition.Find(new("CpuParticleSetMaterial"))!.Kind);
        var number = graph.CreateNode(GraphNodeKind.Float);
        void Set(string id, object value) => graph.SetParameter(card, id, JsonSerializer.SerializeToElement(value));
        Set("value", .5);
        Require(graph.TryConnectNodes(number, card, out var error, "value"), error ?? "");
        bool Wired() => graph.Connections.Any(edge => edge.Target == card && edge.TargetPortId == "value");
        bool Has(string type) => card.Parameters!.Any(parameter => parameter.Id == "value" && parameter.Type == type);
        Require(Wired() && Has("float") && card.Definition.GetInputPortType("value") == "Float", "A new card writes one number.");
        var before = graph.CreateSnapshot();
        Set("type", "FloatX3");
        Require(!Wired() && !Has("float") && card.Definition.GetInputPortType("value") == "FloatX3", "Another type takes the old value and its wire away.");
        Set("value", new[] { 1d, 2, 3 });
        Require(Has("vector3"), "The value has the card's type.");
        history.Undo(); history.Undo();
        Require(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "One undo of the type brings the value and the wire back.");
        try { ParticleMaterialWriteSchema.TypeOf([Param("type", "string", "Matrix")]); throw new Exception("A material parameter of an unknown type was accepted."); }
        catch (InvalidDataException) { }
    }
    private static void WriteRenderFixture(string directory)
    {
        var system = Node("CpuParticle", Param("capacity", "int", 8), Param("burst", "int", 2), Param("rate", "float", 0d));
        var child = CpuParticleSchema.CreateChild(system.Kind);
        var spawn = child.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleSpawn");
        var update = child.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleUpdate");
        var boundary = child.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleInputMaterial");
        var entry = Node("CpuParticleStageEvent"); var output = Node("CpuParticleAttributesOutput");
        var id = Node("CpuParticleId"); var x = Node("Multiply", Param("b", "float", 1.2));
        var offset = Node("Subtract", Param("b", "float", 1.8));
        var compose = Node("ComposeVector4"); var position = Node("Vector4ToVector3");
        var size = Node("FloatX2", Param("value", "vector2", new[] { .8, .8 }));
        var life = Node("Float", Param("value", "float", 5d));
        var brightness = Node("Multiply", Param("b", "float", .5));
        var bias = Node("Subtract", Param("b", "float", .25));
        var write = Node("CpuParticleSetMaterial", Param("parameterName", "string", "Brightness"));
        spawn = spawn with { ChildGraph = new([entry, output, id, x, offset, compose, position, size, life, brightness, bias, write],
        [new(entry.Id, output.Id, "signal", "then"), new(output.Id, write.Id, "signal", "then"),
            new(id.Id, x.Id, "a", "value"), new(x.Id, offset.Id, "a"), new(offset.Id, compose.Id, "r"),
            new(compose.Id, position.Id, "a", "value"), new(position.Id, output.Id, "position"),
            new(size.Id, output.Id, "size"), new(life.Id, output.Id, "life"),
            new(id.Id, brightness.Id, "a", "value"), new(brightness.Id, bias.Id, "a"), new(bias.Id, write.Id, "value")]) };
        update = update with { ChildGraph = new([Node("CpuParticleStageEvent")], []) };
        system = system with { ChildGraph = child with { Nodes = child.Nodes.Select(n => n.Id == spawn.Id ? spawn : n.Id == update.Id ? update : n).ToArray() } };
        var recipe = new ProceduralRecipe { Operations = [ProceduralResourceSchema.CreatePixel(38, 0) with { ParameterName = "Brightness" }], OutputRegister = 1 };
        var material = ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial"), recipe);
        var graph = new GraphSnapshot([system, material], [new(material.Id, system.Id, CpuParticleSchema.PortId(boundary.Id), "value")]);
        File.WriteAllBytes(Path.Combine(directory, "TwoParticles.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        var packedValue = Node("ComposeVector4");
        var packedWriter = Node("CpuParticleSetAttribute", Param("attribute", "string", "Packed"), Param("type", "string", "FloatX4")) with { Id = write.Id };
        var packedSpawn = spawn with { ChildGraph = spawn.ChildGraph! with
        {
            Nodes = spawn.ChildGraph!.Nodes.Select(n => n.Id == write.Id ? packedWriter : n).Append(packedValue).ToArray(),
            Connections = spawn.ChildGraph.Connections.Where(e => e.TargetNodeId != write.Id || e.TargetPortId != "value")
                .Concat([new(bias.Id, packedValue.Id, "b"), new(packedValue.Id, write.Id, "value", "value")]).ToArray()
        } };
        var linked = ParticleAttributeFixtures.With(system with { ChildGraph = system.ChildGraph! with
        {
            Nodes = system.ChildGraph!.Nodes.Select(n => n.Id == spawn.Id ? packedSpawn : CpuParticleSchema.IsRenderer(n.Kind)
                ? n with { Parameters = [new(ParticleMaterialBindings.ParameterId, "string", ParticleMaterialBindings.Write(null,
                    [new(recipe.Operations[0].Id, ParticleAttributeFixtures.Pin("Packed"), 0, "Z")]))] } : n).ToArray()
        } }, ("Packed", "FloatX4"));
        File.WriteAllBytes(Path.Combine(directory, "RendererLinked.lfxp"), SpawnableGroupPackageBinary.Serialize(
            SpawnableGroupPackage.Compile(graph with { Nodes = [linked, material] })));
        var highSpawn = spawn with { ChildGraph = spawn.ChildGraph! with
        {
            Nodes = spawn.ChildGraph!.Nodes.Where(n => n.Id != write.Id).ToArray(),
            Connections = spawn.ChildGraph.Connections.Where(e => e.TargetNodeId != write.Id && e.SourceNodeId != write.Id)
                .Append(new(bias.Id, output.Id, ParticleAttributeFixtures.Pin("Dissolve"))).ToArray()
        } };
        var highSystem = ParticleAttributeFixtures.With(system with { ChildGraph = system.ChildGraph! with
        {
            Nodes = system.ChildGraph!.Nodes.Select(n => n.Id == spawn.Id ? highSpawn : CpuParticleSchema.IsRenderer(n.Kind)
                ? n with { Parameters = [new(ParticleMaterialBindings.ParameterId, "string", ParticleMaterialBindings.Write(null,
                    [new(recipe.Operations[0].Id, ParticleAttributeFixtures.Pin("Dissolve"), 0, "X")]))] } : n).ToArray()
        } }, [.. ParticleAttributeFixtures.Floats(63), ("Dissolve", "Float")]);
        File.WriteAllBytes(Path.Combine(directory, "HighCustomSlot.lfxp"), SpawnableGroupPackageBinary.Serialize(
            SpawnableGroupPackage.Compile(graph with { Nodes = [highSystem, material] })));
        var manyRecipe = ManyParameterRecipe();
        var manyMaterial = ProceduralPixelGraph.WithRecipe(material, manyRecipe);
        var manySystem = highSystem with { ChildGraph = highSystem.ChildGraph! with
        {
            Nodes = highSystem.ChildGraph!.Nodes.Select(n => CpuParticleSchema.IsRenderer(n.Kind)
                ? n with { Parameters = [new(ParticleMaterialBindings.ParameterId, "string", ParticleMaterialBindings.Write(null,
                    manyRecipe.Operations.Where(op => op.Kind == 38).Select((op, i) => new ParticleMaterialBinding(op.Id, ParticleAttributeFixtures.Pin(i == 19 ? "Dissolve" : $"Value {i}"), 0, "X")).ToArray()))] } : n).ToArray()
        } };
        File.WriteAllBytes(Path.Combine(directory, "DynamicCustom.lfxp"), SpawnableGroupPackageBinary.Serialize(
            SpawnableGroupPackage.Compile(graph with { Nodes = [manySystem, manyMaterial] })));
        WriteSpriteFlipbookFixture(directory, system, spawn, x, offset, write, boundary);
    }
    // One CPU sprite at the origin playing two cells (left half 0-1 s, right half 1-2 s) with a Procedural
    // Material that reads the renderer's flipbook (sprite-materials.md): color = (current cell u, frame count
    // * 0.25, 0.25, 1). Engines check that red rises from about 0.25 to 0.75 and green is 0.5.
    private static void WriteSpriteFlipbookFixture(string directory, GraphNodeSnapshot system, GraphNodeSnapshot spawn,
        GraphNodeSnapshot spread, GraphNodeSnapshot offset, GraphNodeSnapshot write, GraphNodeSnapshot boundary)
    {
        var centred = spawn with { ChildGraph = spawn.ChildGraph! with
        {
            Nodes = spawn.ChildGraph!.Nodes.Where(n => n.Id != write.Id)
                .Select(n => n.Id == offset.Id || n.Id == spread.Id ? n with { Parameters = [Param("b", "float", 0d)] } : n).ToArray(),
            Connections = spawn.ChildGraph.Connections.Where(e => e.TargetNodeId != write.Id && e.SourceNodeId != write.Id).ToArray()
        } };
        var one = system with
        {
            Parameters = [Param("capacity", "int", 8), Param("burst", "int", 1), Param("rate", "float", 0d)],
            ChildGraph = system.ChildGraph! with { Nodes = system.ChildGraph!.Nodes.Select(n => n.Id == spawn.Id ? centred : n).ToArray() }
        };
        float[] Values(params float[] head) => [.. head, .. new float[12 - head.Length]];
        var cell = ProceduralResourceSchema.CreatePixel(44, 0) with { Values = Values(0) };
        var count = ProceduralResourceSchema.CreatePixel(45, 0) with { Values = Values(2) };
        var quarter = ProceduralResourceSchema.CreatePixel(1, 0) with { Values = Values(.25f, .25f, .25f, .25f) };
        var green = ProceduralResourceSchema.CreatePixel(18, 2) with { InputB = 3 };
        var opaque = ProceduralResourceSchema.CreatePixel(1, 0) with { Values = Values(1, 1, 1, 1) };
        var color = ProceduralResourceSchema.CreatePixel(42, 1) with { InputB = 4 };
        color = ProceduralResourceSchema.WithPixelInput(ProceduralResourceSchema.WithPixelInput(color, 2, 3), 3, 5);
        var recipe = new ProceduralRecipe { Operations = [cell, count, quarter, green, opaque, color], OutputRegister = 6 };
        ProceduralResourceSchema.Validate(recipe, "ProceduralMaterial");
        var material = ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial"), recipe);
        var workspace = new LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel(new LiberaFx.Models.Commands.UndoRedoManager()) { AutoDestroyWhenIdle = false };
        var empty = workspace.CreateSnapshot();
        workspace.History.Execute(new LiberaFx.Models.Commands.ReplaceGraphSnapshotCommand(workspace, empty, empty with
        {
            Nodes = [one, material],
            Connections = [new(material.Id, one.Id, CpuParticleSchema.PortId(boundary.Id), "value")]
        }));
        var left = new SpriteAnimationCell(Guid.NewGuid(), "Left", 0, 0, 32, 32);
        var right = new SpriteAnimationCell(Guid.NewGuid(), "Right", 32, 0, 32, 32);
        var sequence = new SpriteAnimationData
        {
            TextureWidth = 64, TextureHeight = 32, Fps = 1, Loop = false, Cells = [left, right],
            Frames = [new(Guid.NewGuid(), left.Id, 1), new(Guid.NewGuid(), right.Id, 1)], StartFrame = 0, EndFrame = 1
        };
        var asset = new LiberaFx.Services.Assets.EngineAsset("/Game/LiberaTests/SpriteFlipbookSheet.SpriteFlipbookSheet", "Sheet", "texture", "Unreal");
        LiberaFx.Services.Sprite.ParticleSpriteAuthoring.Apply(workspace, workspace.GetNode(one.Id), asset, sequence, null);
        var snapshot = workspace.CreateSnapshot();
        Require(snapshot.Nodes.Count == 2 && snapshot.Connections.Any(e => e.SourceNodeId == material.Id),
            "Applying a sprite animation keeps the wired Procedural Material.");
        var package = SpawnableGroupPackage.Compile(snapshot);
        using (var json = JsonDocument.Parse(package.RootRenderConfiguration))
        {
            var particle = json.RootElement.GetProperty("cpuParticles")[0];
            Require(particle.GetProperty("material").GetString() == "builtin:procedural-material" &&
                particle.TryGetProperty("spriteAnimation", out _), "The sprite delivers its procedural material and its flipbook.");
        }
        File.WriteAllBytes(Path.Combine(directory, "SpriteFlipbook.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
    }
    internal static ProceduralRecipe ManyParameterRecipe()
    {
        var ops = Enumerable.Range(0, 20).Select(i => ProceduralResourceSchema.CreatePixel(38, 0) with { ParameterName = $"Value{i:D2}" }).ToList();
        for (var group = 0u; group < 5; ++group)
        {
            var compose = ProceduralResourceSchema.CreatePixel(42, group * 4 + 1) with { InputB = group * 4 + 2 };
            compose = ProceduralResourceSchema.WithPixelInput(compose, 2, group * 4 + 3);
            ops.Add(ProceduralResourceSchema.WithPixelInput(compose, 3, group * 4 + 4));
        }
        var channel = ProceduralResourceSchema.CreatePixel(28, 25); var channelValues = (float[])channel.Values.Clone(); channelValues[0] = 3;
        ops.Add(channel with { Values = channelValues });
        var fold = ProceduralResourceSchema.CreatePixel(42, 21) with { InputB = 22 };
        fold = ProceduralResourceSchema.WithPixelInput(fold, 2, 23);
        ops.Add(ProceduralResourceSchema.WithPixelInput(fold, 3, 24));
        ops.Add(ProceduralResourceSchema.CreatePixel(17, 27) with { InputB = 26 });
        return new() { Operations = ops.ToArray(), OutputRegister = (uint)ops.Count };
    }
}
