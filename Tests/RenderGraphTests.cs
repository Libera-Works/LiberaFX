using LiberaFx.Services.Assets;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Tests;

/// <summary>Render Graph (#94): generic contract, mandatory graph, compilation and fixtures.</summary>
internal static class RenderGraphTests
{
    public static void Run()
    {
        VerifyContracts();
        VerifyDefaultGraph();
        VerifyCompilation();
        VerifyValidation();
        VerifyPackageEmbedding();
        VerifyPersistence();
        RenderGraphOrientationTests.Run();
        VerifyCpuSpriteGpuProgram();
        CpuSpriteGpuCurveTests.Run();
        Console.WriteLine("Render Graph contract, default graph, compilation, validation and persistence checks passed.");
    }

    /// <summary>
    /// #151 2b: a CPU sprite's Render Graph also compiles for the GPU sprite path with CPU semantics: CPU-only inputs
    /// become custom attributes the runtime fills (Seed, ID, Normalized Age, Orientation), and a graph that cannot keep
    /// the CPU meaning (Tangent) returns a reason instead.
    /// </summary>
    private static void VerifyCpuSpriteGpuProgram()
    {
        var (billboard, none) = LiberaFx.Services.Gpu.GpuRenderGraph.CompileCpuRenderer(FacingRenderer(0));
        Require(billboard is not null && none is null && billboard.Inputs.Count == 0 && billboard.Program.Stride == 15,
            $"The default sprite graph runs on the GPU sprite path ({none}).");
        GraphNodeSnapshot ColorFrom(string attribute, params string[] conversions)
        {
            var renderer = Definition("CpuParticleSpriteDraw");
            var graph = RenderGraphSchema.CreateDefault(renderer.Kind);
            var particle = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
            var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
            var nodes = conversions.Select(name => Node(name)).ToArray();
            var edges = new List<GraphConnectionSnapshot> { new(particle.Id, nodes[0].Id, "a", attribute) };
            for (var index = 1; index < nodes.Length; ++index) edges.Add(new(nodes[index - 1].Id, nodes[index].Id, "a", null));
            edges.Add(new(nodes[^1].Id, output.Id, "color", null));
            return new GraphNodeSnapshot(Guid.NewGuid(), renderer.Kind, "Sprite", 0, 0, renderer.PortType, renderer.PortCategory,
                ChildGraph: graph with
                {
                    Nodes = [.. graph.Nodes, .. nodes],
                    Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "color"), .. edges]
                });
        }
        foreach (var (attribute, source, width) in new[] { ("seed", "seed", 1), ("id", "id", 1), ("normalizedAge", "normalizedAge", 1) })
        {
            var (program, reason) = LiberaFx.Services.Gpu.GpuRenderGraph.CompileCpuRenderer(ColorFrom(attribute, "ScalarToVector4", "Vector4ToColor"));
            Require(program is not null && program.Inputs.Count == 1 && program.Inputs[0].Source == source &&
                program.Inputs[0].Width == width && program.Inputs[0].Offset >= 8,
                $"Render Particle {attribute} is uploaded from the CPU particle ({reason}).");
        }
        var (oriented, orientationReason) = LiberaFx.Services.Gpu.GpuRenderGraph.CompileCpuRenderer(ColorFrom("orientation", "Vector4ToColor"));
        Require(oriented is not null && oriented.Inputs.Single().Source == "orientation" && oriented.Inputs[0].Width == 4,
            $"Render Particle Orientation is uploaded normalized from the CPU particle ({orientationReason}).");
        var (tangent, tangentReason) = LiberaFx.Services.Gpu.GpuRenderGraph.CompileCpuRenderer(ColorFrom("tangent", "Vector3ToVector4", "Vector4ToColor"));
        Require(tangent is null && tangentReason is { Length: > 0 }, "Render Particle Tangent keeps a CPU sprite on the CPU path.");
        // #562: random numbers are the CPU's own. Of a noise only a sprite that faces the camera takes the GPU's 32-bit value: it can be evaluated nowhere else.
        foreach (var (kind, faces, runs) in new[] { ("RandomFloat", true, true), ("RandomFloat", false, true), ("GradientNoise", true, true), ("GradientNoise", false, false) })
        {
            var plain = ColorFrom("seed", "ScalarToVector4", "Vector4ToColor");
            var (child, value) = (plain.ChildGraph!, Node(kind));
            var output = child.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
            var wide = child.Nodes.Single(node => node.Kind.Value == "ScalarToVector4");
            var (program, reason) = LiberaFx.Services.Gpu.GpuRenderGraph.CompileCpuRenderer(plain with { ChildGraph = child with
            {
                Nodes = [.. child.Nodes, value],
                Connections = [.. child.Connections.Where(edge => edge.TargetNodeId != wide.Id &&
                    (faces || edge.TargetNodeId != output.Id || edge.TargetPortId is "color" or "position" or "size")), new(value.Id, wide.Id, "a", "value")]
            } });
            Require(program is not null == runs, $"A CPU sprite with {kind} that {(faces ? "faces" : "does not face")} the camera {(runs ? "runs" : "does not run")} on the GPU ({reason}).");
        }
        // #368: Time is the effect's on the GPU path too (render uniform 1), no constant 0.
        var (timed, timedReason) = LiberaFx.Services.Gpu.GpuRenderGraph.CompileCpuRenderer(TimeRenderer("CpuParticleSpriteDraw"));
        Require(timed is not null && LiberaFx.Converter.Gpu.GpuPacketReader.Instructions(Convert.FromBase64String(timed.Program.Base64)).Count(instruction =>
                instruction.Opcode == LiberaFx.Converter.Gpu.GpuInstructionOpcode.ReadUniform &&
                instruction.Aux == (uint)LiberaFx.Converter.Gpu.GpuUniformSlot.Time) == 1,
            $"A CPU sprite's Render Graph reads Time from the render uniform ({timedReason}).");
        // #285 stage 2: a CPU Model Renderer's default graph (Orient Axes from the Orientation and the Draw Matrix)
        // compiles the same way, with the model's six output slots.
        var modelDefinition = Definition("CpuParticleModelDraw");
        var modelRenderer = new GraphNodeSnapshot(Guid.NewGuid(), modelDefinition.Kind, "Model", 0, 0, modelDefinition.PortType,
            modelDefinition.PortCategory, ChildGraph: RenderGraphSchema.CreateDefault(modelDefinition.Kind));
        var (model, modelReason) = LiberaFx.Services.Gpu.GpuRenderGraph.CompileCpuRenderer(modelRenderer);
        Require(model is not null && modelReason is null &&
                model.Program.Outputs.Select(output => output.Id).SequenceEqual(["position", "xAxis", "yAxis", "zAxis", "scale", "color"]) &&
                model.Inputs.Any(input => input.Source == "orientation"),
            $"The default CPU model graph runs on the GPU chain with the model's output slots ({modelReason}).");
    }

    private static GraphNodeDefinition Definition(string typeName) =>
        GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == typeName);

    private static void VerifyContracts()
    {
        foreach (var renderer in GraphNodeDefinition.All.Where(item => item.IsParticleRenderer))
        {
            Require(renderer.RenderGraph is { Outputs.Count: > 0 }, $"Renderer {renderer.QualifiedName} must declare a Render Graph contract.");
            Require(CpuParticleSchema.HasChild(renderer.Kind), $"Renderer {renderer.QualifiedName} must own a child graph.");
        }
        var sprite = Definition("CpuParticleSpriteDraw").RenderGraph!;
        Require(string.Join(",", sprite.Outputs.Select(item => item.Id)) == "position,right,up,size,color",
            "Sprite contract slot order is the runtime order.");
        Require(sprite.Find("position")!.Space == RenderGraphSpace.Position &&
                sprite.Find("right")!.Space == RenderGraphSpace.Direction &&
                sprite.Find("size")!.Space == RenderGraphSpace.Length &&
                sprite.Find("color")!.Space == RenderGraphSpace.None, "Sprite slots declare their host conversion.");
    }

    private static void VerifyDefaultGraph()
    {
        var kind = Definition("CpuParticleSpriteDraw").Kind;
        var graph = RenderGraphSchema.CreateDefault(kind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var effective = DynamicPinSchema.Effective(Definition("RenderOutput"), output.Parameters);
        Require(effective.InputPorts!.Select(port => port.Id).SequenceEqual(["position", "right", "up", "size", "color"]),
            "Render Output pins come from the renderer contract.");
        Require(graph.Connections.Count(edge => edge.TargetNodeId == output.Id) == 5,
            "The default graph wires every output explicitly.");
        // #127: Facing (Camera) -> Roll Axes (angle = Render Particle Rotation) -> Right / Up.
        var facing = graph.Nodes.Single(node => node.Kind.Value == RenderGraphOrientationLowering.FacingKind);
        var roll = graph.Nodes.Single(node => node.Kind.Value == RenderGraphOrientationLowering.RollAxesKind);
        var particle = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        Require(graph.Connections.Any(edge => edge.SourceNodeId == facing.Id && edge.TargetNodeId == roll.Id && edge.TargetPortId == "right") &&
                graph.Connections.Any(edge => edge.SourceNodeId == particle.Id && edge.SourcePortId == "rotation" && edge.TargetNodeId == roll.Id) &&
                graph.Connections.Any(edge => edge.SourceNodeId == roll.Id && edge.SourcePortId == "right" && edge.TargetPortId == "right") &&
                graph.Connections.Any(edge => edge.SourceNodeId == roll.Id && edge.SourcePortId == "up" && edge.TargetPortId == "up"),
            "A sprite faces the camera and rolls by the particle's Rotation.");
        var model = RenderGraphSchema.CreateDefault(Definition("CpuParticleModelDraw").Kind);
        var orient = model.Nodes.Single(node => node.Kind.Value == RenderGraphOrientationLowering.OrientAxesKind);
        Require(model.Connections.Count(edge => edge.SourceNodeId == orient.Id) == 3 &&
                model.Connections.Any(edge => edge.TargetNodeId == orient.Id && edge.TargetPortId == "orientation" && edge.SourcePortId == "orientation") &&
                model.Connections.Any(edge => edge.TargetNodeId == orient.Id && edge.TargetPortId == "matrix" && edge.SourcePortId == "drawMatrix"),
            "A model's axes are Draw Matrix x Orientation.");
        var container = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind);
        var renderer = container.Nodes.Single(node => CpuParticleSchema.IsRenderer(node.Kind));
        Require(renderer.ChildGraph?.Nodes.Any(node => node.Kind.Value == RenderGraphSchema.OutputKind) == true,
            "A new CPU Particle's renderer has a Render Graph.");
    }

    private static GraphNodeSnapshot Renderer(GraphSnapshot? child = null)
    {
        var definition = Definition("CpuParticleSpriteDraw");
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Sprite", 0, 0, definition.PortType,
            definition.PortCategory, ChildGraph: child ?? RenderGraphSchema.CreateDefault(definition.Kind));
    }

    private static void VerifyCompilation()
    {
        var compiled = RenderGraphCompilation.Compile(Renderer());
        Require(compiled.Stride == 3 + 3 + 3 + 2 + 4, "Sprite stride packs its declared widths.");
        Require(compiled.Outputs.Select(item => item.Offset).SequenceEqual([0, 3, 6, 9, 11]), "Output offsets follow the contract order.");
        Require(compiled.Inputs.Count(item => item.Source == RenderGraphInputSource.ViewRow) == 4,
            "The view matrix is sampled as four rows.");
        Require(compiled.Inputs.Where(item => item.Source == RenderGraphInputSource.Particle).Select(item => item.Index).Order()
                .SequenceEqual([0, 3, 4, 10]), "Only used particle attributes are sampled (position, color, size, rotation).");
        Require(BitConverter.ToUInt32(compiled.Binary, 0) == RenderGraphCompilation.Magic, "LFRG magic.");

        // Unconnected outputs use the declared defaults: right/up constants, particle attributes otherwise.
        var empty = RenderGraphSchema.CreateDefault(Definition("CpuParticleSpriteDraw").Kind);
        var output = empty.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var minimal = new GraphSnapshot([output], []);
        var defaults = RenderGraphCompilation.Compile(Renderer(minimal));
        Require(defaults.Inputs.All(item => item.Source == RenderGraphInputSource.Particle) &&
                defaults.Inputs.Select(item => item.Index).Order().SequenceEqual([0, 3, 4]),
            "Unconnected position/size/color default to the particle attribute.");

        // Any ordinary numeric node works: rotate the billboard in its plane by 90 degrees (Right' = Up).
        var custom = RenderGraphSchema.CreateDefault(Definition("CpuParticleSpriteDraw").Kind);
        var axes = custom.Nodes.Single(node => node.Kind.Value == RenderGraphOrientationLowering.FacingKind);
        var outputNode = custom.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var negate = Node("MultiplyVector3", ("b", (object)new double[] { -1, -1, -1 }));
        var rotated = custom with
        {
            Nodes = [.. custom.Nodes, negate],
            Connections = [.. custom.Connections.Where(edge => edge.TargetNodeId != outputNode.Id || edge.TargetPortId is not ("right" or "up")),
                new(axes.Id, outputNode.Id, "right", "up"),
                new(axes.Id, negate.Id, "a", "right"),
                new(negate.Id, outputNode.Id, "up", null)]
        };
        RenderGraphCompilation.Compile(Renderer(rotated));

        // #127: Facing, Roll Axes and Orient Axes lower to vector math on the CPU and the GPU.
        var velocity = RenderGraphCompilation.Compile(FacingRenderer(RenderGraphOrientationLowering.Velocity));
        Require(velocity.Inputs.Any(item => item.Source == RenderGraphInputSource.Particle && item.Index == 2) &&
                velocity.Inputs.Count(item => item.Source == RenderGraphInputSource.ViewProjection) == 1,
            "Velocity facing reads the particle velocity and the view projection.");
        var modelGraph = RenderGraphCompilation.Compile(ModelRenderer());
        Require(modelGraph.Inputs.Any(item => item.Source == RenderGraphInputSource.Particle && item.Index == 11 && item.Width == 4) &&
                modelGraph.Inputs.Count(item => item.Source == RenderGraphInputSource.DrawRow) == 4,
            "The default model graph reads Orientation and the Draw Matrix.");
        foreach (var gpuRenderer in new[] { FacingRenderer(RenderGraphOrientationLowering.Axis, "GpuParticleSpriteRenderer"), ModelRenderer("GpuParticleModelRenderer") })
            LiberaFx.Services.Gpu.GpuRenderGraph.Compile(gpuRenderer, new LiberaFx.Services.Gpu.GpuEditorState());

        var customRead = Node("RenderParticleCustom", ("slot", (object)3));
        var scaled = custom with
        {
            Nodes = [.. custom.Nodes, customRead, Node("ScalarToVector2") with { Id = Guid.Parse("00000000-0000-0000-0000-0000000000a1") }],
            Connections = [.. custom.Connections.Where(edge => edge.TargetPortId != "size"),
                new(customRead.Id, Guid.Parse("00000000-0000-0000-0000-0000000000a1"), "a", null),
                new(Guid.Parse("00000000-0000-0000-0000-0000000000a1"), outputNode.Id, "size", null)]
        };
        var withCustom = RenderGraphCompilation.Compile(Renderer(scaled));
        Require(withCustom.Inputs.Any(item => item.Source == RenderGraphInputSource.ParticleCustom && item.Index == 3),
            "Render Particle Custom samples its declared slot.");

        // #124: Render View's Projection is one host-sampled Float4; graphs that do not read it sample none.
        Require(compiled.Inputs.All(item => item.Source != RenderGraphInputSource.ViewProjection),
            "The default graph does not sample the projection.");
        var projected = RenderGraphCompilation.Compile(ProjectionRenderer());
        Require(projected.Inputs.Count(item => item.Source == RenderGraphInputSource.ViewProjection && item.Width == 4 && item.Index == 0) == 1,
            "Render View Projection samples one Float4.");
        var gpu = LiberaFx.Services.Gpu.GpuRenderGraph.Compile(ProjectionRenderer("GpuParticleSpriteRenderer"), new LiberaFx.Services.Gpu.GpuEditorState());
        var packet = Convert.FromBase64String(gpu.Base64);
        Require(LiberaFx.Converter.Gpu.GpuPacketReader.Instructions(packet).Count(instruction =>
                instruction.Opcode == LiberaFx.Converter.Gpu.GpuInstructionOpcode.ReadUniform &&
                instruction.Aux == (uint)LiberaFx.Converter.Gpu.GpuUniformSlot.ViewProjection) == 1,
            "A GPU Render Graph reads the projection from render uniform 23.");
    }

    private static void VerifyValidation()
    {
        RequireInvalid(() => RenderGraphSchema.Validate(Renderer() with { ChildGraph = null }), "Render Graph is mandatory.");
        var signal = Node("Signal");
        RequireInvalid(() => RenderGraphCompilation.Compile(Renderer(RenderGraphSchema.CreateDefault(Definition("CpuParticleSpriteDraw").Kind) is var g
            ? g with { Nodes = [.. g.Nodes, signal] } : null)), "Signals are rejected in a Render Graph.");
        var twoOutputs = RenderGraphSchema.CreateDefault(Definition("CpuParticleSpriteDraw").Kind);
        var extra = twoOutputs.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind) with { Id = Guid.NewGuid() };
        RequireInvalid(() => RenderGraphSchema.Validate(Renderer(twoOutputs with { Nodes = [.. twoOutputs.Nodes, extra] })),
            "A Render Graph has exactly one Render Output.");
        // #121: a context node outside a Render Graph loads (red frame) but does not compile.
        RequireInvalid(() => NodeAvailability.RequireUsable(new GraphSnapshot([Node("RenderView")], [])),
            "Render View is valid only in a Render Graph.");
    }

    private static GraphSnapshot Effect()
    {
        var definition = Definition("CpuParticle");
        var system = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "CPU", 0, 0, definition.PortType,
            definition.PortCategory, ChildGraph: CpuParticleSchema.CreateChild(definition.Kind));
        return new GraphSnapshot([system], []) { AutoDestroyWhenIdle = false };
    }

    private static void VerifyPackageEmbedding()
    {
        var graph = Effect();
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph));
        var render = JsonNode.Parse(Encoding.UTF8.GetString(package.RootRenderConfiguration))!;
        var draw = render["cpuParticles"]!.AsArray().Single()!;
        Require(!render.ToJsonString().Contains("billboard", StringComparison.OrdinalIgnoreCase), "The billboard flag no longer exists.");
        var binary = Convert.FromBase64String(draw["renderGraph"]!.GetValue<string>());
        Require(BitConverter.ToUInt32(binary, 0) == RenderGraphCompilation.Magic, "Every CPU draw carries its compiled Render Graph.");
        // #127: Rotation and Orientation written by a stage take compiler-assigned channels.
        SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(RenderAttributeEffect()));

        // #127 step 7: every CPU particle / Field / Point Set ribbon carries its Render Graph (with a Normal slot);
        // GPU ribbons evaluate any other graph on the GPU (#128).
        var ribbon = Definition(RibbonRendererSchema.CpuKindName).RenderGraph!;
        Require(string.Join(",", ribbon.Outputs.Select(item => item.Id)) == "position,size,color,normal,widthDirection" &&
                ribbon.Find("normal")!.Space == RenderGraphSpace.Direction, "The ribbon contract adds a Normal and a Width Direction.");
        // #494: a Width Direction that nothing is connected to leaves nothing in the compiled graph.
        static string Written(GraphNodeSnapshot node) => string.Join(",", RenderGraphCompilation.Compile(node).Outputs.Select(item => $"{item.Id}@{item.Offset}"));
        Require(Written(TwistedRibbon()) == "position@0,size@3,color@5,normal@9" &&
                Written(SlantedRibbon()) == "position@0,size@3,color@5,normal@9,widthDirection@12", "Only a connected Width Direction is compiled.");
        var topology = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(LiberaFx.Tests.RouteFixtures.TopologyRibbons()));
        var ribbons = JsonNode.Parse(Encoding.UTF8.GetString(topology.RootRenderConfiguration))!["cpuParticles"]!.AsArray()
            .Where(node => node?["kind"]?.GetValue<string>() == "ribbon" && node["ribbon"]?["topology"] is not null).ToArray();
        Require(ribbons.Length > 0 && ribbons.All(node => node!["renderGraph"]?.GetValue<string>() is { Length: > 0 }),
            "Particle topology ribbons carry a Render Graph.");
        Require(RibbonRendererCompiler.IsDefaultRenderGraph(Definition(RibbonRendererSchema.CpuKindName).Kind, RenderGraphSchema.CreateDefault(Definition(RibbonRendererSchema.CpuKindName).Kind)) &&
                !RibbonRendererCompiler.IsDefaultRenderGraph(Definition(RibbonRendererSchema.CpuKindName).Kind, TwistedRibbon().ChildGraph!),
            "Only the default ribbon graph is pass-through (GPU ribbons skip evaluating it).");
    }

    private static void VerifyPersistence()
    {
        var graph = Effect();
        GraphValidator.ValidateDocument(graph);
        var json = JsonSerializer.Serialize(graph);
        var restored = JsonSerializer.Deserialize<GraphSnapshot>(json)!;
        GraphValidator.ValidateDocument(restored);
        var renderer = restored.Nodes[0].ChildGraph!.Nodes.Single(node => CpuParticleSchema.IsRenderer(node.Kind));
        Require(renderer.ChildGraph!.Nodes.Count == 4, "The Render Graph round-trips through the project format.");
    }

    /// <summary>--render-graph-fixtures: compiled Render Graphs for the native tests.</summary>
    public static void WriteFixtures(string directory)
    {
        Directory.CreateDirectory(directory);
        File.WriteAllBytes(Path.Combine(directory, "SpriteBillboard.lfrg"), RenderGraphCompilation.Compile(Renderer()).Binary);
        var custom = RenderGraphSchema.CreateDefault(Definition("CpuParticleSpriteDraw").Kind);
        var axes = custom.Nodes.Single(node => node.Kind.Value == RenderGraphOrientationLowering.FacingKind);
        var output = custom.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var negate = Node("MultiplyVector3", ("b", (object)new double[] { -1, -1, -1 }));
        var rotated = custom with
        {
            Nodes = [.. custom.Nodes, negate],
            Connections = [.. custom.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId is not ("right" or "up")),
                new(axes.Id, output.Id, "right", "up"),
                new(axes.Id, negate.Id, "a", "right"),
                new(negate.Id, output.Id, "up", null)]
        };
        File.WriteAllBytes(Path.Combine(directory, "SpriteRotated90.lfrg"), RenderGraphCompilation.Compile(Renderer(rotated)).Binary);
        // #109: size = Scalability(0.5, 1, 2, 4, 8); the Core test sets the quality per tier.
        File.WriteAllBytes(Path.Combine(directory, "SpriteScalability.lfrg"),
            RenderGraphCompilation.Compile(ScalabilityTests.ScalableRenderer(Definition("CpuParticleSpriteDraw").Kind)).Binary);
        // #124: color = Render View Projection; the Core test sets perspective and orthographic views.
        File.WriteAllBytes(Path.Combine(directory, "SpriteProjection.lfrg"), RenderGraphCompilation.Compile(ProjectionRenderer()).Binary);
        // #368: sizes that read Time; the Core test sets the time.
        File.WriteAllBytes(Path.Combine(directory, "SpriteTime.lfrg"), RenderGraphCompilation.Compile(TimeRenderer("CpuParticleSpriteDraw")).Binary);
        File.WriteAllBytes(Path.Combine(directory, "SpriteClock.lfrg"), RenderGraphCompilation.Compile(ClockRenderer()).Binary);
        File.WriteAllBytes(Path.Combine(directory, "RibbonTime.lfrg"), RenderGraphCompilation.Compile(TimeRenderer(RibbonRendererSchema.CpuKindName)).Binary);
        // #395: a long life puts the edges of a Smoothstep too far apart.
        File.WriteAllBytes(Path.Combine(directory, "SpriteFarEdges.lfrg"), RenderGraphCompilation.Compile(FarEdgesRenderer()).Binary);
        // #652: the five Random nodes with computed seeds; the Core test gives seeds that are not whole, too large or out of range.
        File.WriteAllBytes(Path.Combine(directory, "SpriteRandom.lfrg"), RenderGraphCompilation.Compile(RandomRenderer()).Binary);
        // #127: Facing Velocity and Axis sprites and the default model (Draw Matrix x Orientation).
        File.WriteAllBytes(Path.Combine(directory, "SpriteVelocityFacing.lfrg"),
            RenderGraphCompilation.Compile(FacingRenderer(RenderGraphOrientationLowering.Velocity)).Binary);
        File.WriteAllBytes(Path.Combine(directory, "SpriteAxisFacing.lfrg"),
            RenderGraphCompilation.Compile(FacingRenderer(RenderGraphOrientationLowering.Axis)).Binary);
        File.WriteAllBytes(Path.Combine(directory, "ModelOrientation.lfrg"), RenderGraphCompilation.Compile(ModelRenderer()).Binary);
        // #127: a ribbon whose Render Graph writes Normal = (0, 1, 0) (the ribbon twists to lie in the XZ plane).
        File.WriteAllBytes(Path.Combine(directory, "RibbonNormal.lfrg"), RenderGraphCompilation.Compile(TwistedRibbon()).Binary);
        // #494: Normal = (0, 1, 0) and Width Direction = (3, 0, 4): the direction wins.
        File.WriteAllBytes(Path.Combine(directory, "RibbonWidthDirection.lfrg"), RenderGraphCompilation.Compile(SlantedRibbon()).Binary);
        // #494: Normal = (0, slot 2, 0) and Size = slot 5 of the particles a ribbon joins.
        File.WriteAllBytes(Path.Combine(directory, "RibbonCustom.lfrg"), RenderGraphCompilation.Compile(CustomRibbon()).Binary);
        // #128: Ribbon Facing toward the camera, and along a fixed axis (0, 0, 1) twisted a quarter turn around the Tangent.
        File.WriteAllBytes(Path.Combine(directory, "RibbonFacingCamera.lfrg"),
            RenderGraphCompilation.Compile(RenderGraphOrientationTests.RibbonFacing(RenderGraphOrientationLowering.RibbonCamera)).Binary);
        File.WriteAllBytes(Path.Combine(directory, "RibbonFacingTwist.lfrg"), RenderGraphCompilation.Compile(
            RenderGraphOrientationTests.RibbonFacing(RenderGraphOrientationLowering.RibbonAxis, [0, 0, 1], Math.PI / 2)).Binary);
        File.WriteAllBytes(Path.Combine(directory, "CpuRenderAttributes.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(RenderAttributeEffect()))));
        var graph = Effect();
        File.WriteAllBytes(Path.Combine(directory, "CpuSpriteRenderGraph.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph))));
    }

    /// <summary>#368: Size = (Time, Time) for a ribbon, (Time, an F-Curve without a Time wire: 0.25 at 0 s to 1 at 1 s) for a sprite.</summary>
    internal static GraphNodeSnapshot TimeRenderer(string rendererType)
    {
        var renderer = Definition(rendererType);
        var graph = RenderGraphSchema.CreateDefault(renderer.Kind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var time = Node("Time");
        var curve = Node("FloatFCurve") with { Curve = new FCurveSnapshot([new(Guid.NewGuid(), 0, .25, 0, 0, CurveInterpolation.Linear), new(Guid.NewGuid(), 1, 1, 0, 0, CurveInterpolation.Linear)]) };
        var size = Node("ComposeVector2");
        var sprite = rendererType == "CpuParticleSpriteDraw";
        return new GraphNodeSnapshot(Guid.NewGuid(), renderer.Kind, renderer.Name, 0, 0, renderer.PortType, renderer.PortCategory,
            ChildGraph: graph with
            {
                Nodes = [.. graph.Nodes, time, size, .. sprite ? new[] { curve } : []],
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "size"),
                    new(time.Id, size.Id, "x"), new((sprite ? curve : time).Id, size.Id, "y"), new(size.Id, output.Id, "size", "value")]
            });
    }

    /// <summary>#562: a sprite with Color = (Effect Age, its real output, the real output of Instance Age, Delta Time), Size = (Instance Normalized Age, Instance Age).</summary>
    internal static GraphNodeSnapshot ClockRenderer(string rendererType = "CpuParticleSpriteDraw")
    {
        var renderer = Definition(rendererType);
        var graph = RenderGraphSchema.CreateDefault(renderer.Kind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var (effect, scope, step, part) = (Node("EffectAge"), Node("InstanceAge"), Node("DeltaTime"), Node("InstanceNormalizedAge"));
        var (four, color, size) = (Node("ComposeVector4"), Node("Vector4ToColor"), Node("ComposeVector2"));
        return new GraphNodeSnapshot(Guid.NewGuid(), renderer.Kind, renderer.Name, 0, 0, renderer.PortType, renderer.PortCategory,
            ChildGraph: graph with
            {
                Nodes = [.. graph.Nodes, effect, scope, step, part, four, color, size],
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId is not ("size" or "color")),
                    new(effect.Id, four.Id, "r", "value"), new(effect.Id, four.Id, "g", "real"), new(scope.Id, four.Id, "b", "real"), new(step.Id, four.Id, "a", "value"),
                    new(four.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color"), new(part.Id, size.Id, "x"), new(scope.Id, size.Id, "y", "value"),
                    new(size.Id, output.Id, "size", "value")]
            });
    }

    /// <summary>#395: a sprite with Size = (Smoothstep(Age, 0, 1 + 1e36 * Life), 0).</summary>
    private static GraphNodeSnapshot FarEdgesRenderer()
    {
        var renderer = Definition("CpuParticleSpriteDraw");
        var graph = RenderGraphSchema.CreateDefault(renderer.Kind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var particle = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        var far = Node("Multiply", ("b", 1e36));
        var high = Node("Add", ("b", 1d));
        var step = Node("Smoothstep", ("b", 0d));
        var size = Node("ComposeVector2");
        return new GraphNodeSnapshot(Guid.NewGuid(), renderer.Kind, renderer.Name, 0, 0, renderer.PortType, renderer.PortCategory,
            ChildGraph: graph with
            {
                Nodes = [.. graph.Nodes, far, high, step, size],
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "size"),
                    new(particle.Id, far.Id, "a", "life"), new(far.Id, high.Id, "a", null), new(particle.Id, step.Id, "a", "age"),
                    new(high.Id, step.Id, "c", null), new(step.Id, size.Id, "x", "value"), new(size.Id, output.Id, "size", "value")]
            });
    }

    /// <summary>#652: Seed = Life, Sample Index = Rotation, Node Seed = Age; the size and the position are random numbers.</summary>
    private static GraphNodeSnapshot RandomRenderer()
    {
        var renderer = Definition("CpuParticleSpriteDraw");
        var graph = RenderGraphSchema.CreateDefault(renderer.Kind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var particle = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        var number = Node("RandomFloat", ("min", -2d), ("max", 3d));
        var whole = Node("RandomInt", ("min", -5d), ("max", 90d));
        var box = Node("RandomVector3", ("min", new double[] { -1, -2, -3 }), ("max", new double[] { 1, 2, 3 }));
        GraphNodeSnapshot[] random = [number, whole, box, Node("RandomUnitSphere"), Node("RandomInSphere")];
        GraphNodeSnapshot[] sums = [Node("AddVector3"), Node("AddVector3")];
        var size = Node("ComposeVector2");
        return new GraphNodeSnapshot(Guid.NewGuid(), renderer.Kind, renderer.Name, 0, 0, renderer.PortType, renderer.PortCategory,
            ChildGraph: graph with
            {
                Nodes = [.. graph.Nodes, .. random, .. sums, size],
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId is not ("size" or "position")),
                    .. random.SelectMany(node => new GraphConnectionSnapshot[] { new(particle.Id, node.Id, "seed", "life"),
                        new(particle.Id, node.Id, "sampleIndex", "rotation"), new(particle.Id, node.Id, "nodeSeed", "age") }),
                    new(number.Id, size.Id, "x", "value"), new(whole.Id, size.Id, "y", "value"), new(size.Id, output.Id, "size", "value"),
                    new(box.Id, sums[0].Id, "a", "value"), new(random[3].Id, sums[0].Id, "b", "value"),
                    new(sums[0].Id, sums[1].Id, "a", null), new(random[4].Id, sums[1].Id, "b", "value"), new(sums[1].Id, output.Id, "position", null)]
            });
    }

    /// <summary>#124: a sprite whose colour is the Render View's Projection (mode, vertical size, aspect, near).</summary>
    internal static GraphNodeSnapshot ProjectionRenderer(string rendererType = "CpuParticleSpriteDraw")
    {
        var graph = RenderGraphSchema.CreateDefault(Definition(rendererType).Kind);
        var view = Node(RenderGraphSchema.ViewKind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var color = Node("Vector4ToColor");
        var renderer = Definition(rendererType);
        return new GraphNodeSnapshot(Guid.NewGuid(), renderer.Kind, "Sprite", 0, 0, renderer.PortType, renderer.PortCategory,
            ChildGraph: graph with
            {
                Nodes = [.. graph.Nodes, view, color],
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "color"),
                    new(view.Id, color.Id, "a", "projection"), new(color.Id, output.Id, "color", null)]
            });
    }

    /// <summary>
    /// #127: the CPU Fountain whose Update writes Rotation = 0.5 and Orientation = (0, 0, 1, 1) (unnormalized on
    /// purpose: storage keeps it, the Render Graph normalizes). The Core test reads them back as Render Particles.
    /// </summary>
    internal static GraphSnapshot RenderAttributeEffect()
    {
        var graph = BundledSamples.Open("CpuFountain");
        var system = graph.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticle");
        var child = system.ChildGraph!;
        var update = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var stage = update.ChildGraph!;
        var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var rotation = Node("Float", ("value", (object)0.5));
        var orientation = Node("FloatX4", ("value", (object)new double[] { 0, 0, 1, 1 }));
        stage = stage with
        {
            Nodes = [.. stage.Nodes, rotation, orientation],
            Connections = [.. stage.Connections, new(rotation.Id, output.Id, "rotation", null), new(orientation.Id, output.Id, "orientation", null)]
        };
        update = update with { ChildGraph = stage };
        system = system with { ChildGraph = child with { Nodes = child.Nodes.Select(node => node.Id == update.Id ? update : node).ToArray() } };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == system.Id ? system : node).ToArray() };
    }

    /// <summary>#127: a Ribbon renderer whose Render Graph writes a constant Normal (0, 1, 0).</summary>
    internal static GraphNodeSnapshot TwistedRibbon()
    {
        var renderer = Definition(RibbonRendererSchema.CpuKindName);
        var graph = RenderGraphSchema.CreateDefault(renderer.Kind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var normal = Node("FloatX3", ("value", (object)new double[] { 0, 1, 0 }));
        return new GraphNodeSnapshot(Guid.NewGuid(), renderer.Kind, "Ribbon", 0, 0, renderer.PortType, renderer.PortCategory,
            ChildGraph: graph with { Nodes = [.. graph.Nodes, normal], Connections = [.. graph.Connections, new(normal.Id, output.Id, "normal", null)] });
    }

    /// <summary>#494: the twisted ribbon with a constant Width Direction (3, 0, 4) beside its Normal.</summary>
    internal static GraphNodeSnapshot SlantedRibbon()
    {
        var twisted = TwistedRibbon();
        var graph = twisted.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var direction = Node("FloatX3", ("value", (object)new double[] { 3, 0, 4 }));
        return twisted with { ChildGraph = graph with { Nodes = [.. graph.Nodes, direction],
            Connections = [.. graph.Connections, new(direction.Id, output.Id, "widthDirection", null)] } };
    }

    internal static GraphNodeSnapshot CustomRibbon()
    {
        var renderer = Definition(RibbonRendererSchema.CpuKindName);
        var graph = RenderGraphSchema.CreateDefault(renderer.Kind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var (up, width) = (Node("RenderParticleCustom", ("slot", (object)2)), Node("RenderParticleCustom", ("slot", (object)5)));
        var (normal, size) = (Node("ComposeVector3"), Node("ScalarToVector2"));
        return new GraphNodeSnapshot(Guid.NewGuid(), renderer.Kind, "Ribbon", 0, 0, renderer.PortType, renderer.PortCategory,
            ChildGraph: graph with { Nodes = [.. graph.Nodes, up, width, normal, size],
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "size"),
                    new(up.Id, normal.Id, "y", null), new(normal.Id, output.Id, "normal", "value"),
                    new(width.Id, size.Id, "a", null), new(size.Id, output.Id, "size", null)] });
    }

    /// <summary>#127: the default sprite graph with its Facing node set to a mode.</summary>
    internal static GraphNodeSnapshot FacingRenderer(int mode, string rendererType = "CpuParticleSpriteDraw")
    {
        var renderer = Definition(rendererType);
        var graph = RenderGraphSchema.CreateDefault(renderer.Kind);
        var parameter = new NodeParameterSnapshot("mode", "enum:4e7d6a10-5c1f-4b7e-9a10-000000000e01", JsonSerializer.SerializeToElement(mode));
        graph = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Kind.Value == RenderGraphOrientationLowering.FacingKind
                ? node with { Parameters = [parameter] } : node).ToArray()
        };
        return new GraphNodeSnapshot(Guid.NewGuid(), renderer.Kind, "Sprite", 0, 0, renderer.PortType, renderer.PortCategory, ChildGraph: graph);
    }

    /// <summary>#127: a model renderer with its default graph (Draw Matrix x Orientation).</summary>
    internal static GraphNodeSnapshot ModelRenderer(string rendererType = "CpuParticleModelDraw")
    {
        var renderer = Definition(rendererType);
        return new GraphNodeSnapshot(Guid.NewGuid(), renderer.Kind, "Model", 0, 0, renderer.PortType, renderer.PortCategory,
            ChildGraph: RenderGraphSchema.CreateDefault(renderer.Kind));
    }

    private static GraphNodeSnapshot Node(string typeName, params (string Id, object Value)[] values)
    {
        var definition = Definition(typeName);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType,
            definition.PortCategory, Parameters: values.Length == 0 ? null : values.Select(item =>
            {
                var parameter = definition.Parameters.Single(candidate => candidate.Id == item.Id);
                return new NodeParameterSnapshot(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(item.Value));
            }).ToArray());
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void RequireInvalid(Action action, string message)
    {
        try
        {
            action();
        }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException)
        {
            return;
        }
        throw new InvalidOperationException(message);
    }
}
