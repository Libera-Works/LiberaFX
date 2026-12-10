using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Tests;

/// <summary>Render Graph (#94): generic contract, mandatory graph, compilation and fixtures.</summary>
internal static class RenderGraphTests
{
    public static void Run(string? fixtureDirectory = null)
    {
        VerifyContracts();
        VerifyDefaultGraph();
        VerifyCompilation();
        VerifyValidation();
        VerifyPackageEmbedding();
        VerifyPersistence();
        if (!string.IsNullOrEmpty(fixtureDirectory))
        {
            WriteFixtures(fixtureDirectory);
        }
        Console.WriteLine("Render Graph contract, default graph, compilation, validation and persistence checks passed.");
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
        var axes = graph.Nodes.Single(node => node.Kind.Value == "MatrixAxes");
        Require(graph.Connections.Any(edge => edge.SourceNodeId == axes.Id && edge.SourcePortId == "xAxis" && edge.TargetPortId == "right") &&
                graph.Connections.Any(edge => edge.SourceNodeId == axes.Id && edge.SourcePortId == "yAxis" && edge.TargetPortId == "up"),
            "Camera billboard uses the view's X/Y axes.");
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
                .SequenceEqual([0, 3, 4]), "Only used particle attributes are sampled (position, color, size).");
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
        var axes = custom.Nodes.Single(node => node.Kind.Value == "MatrixAxes");
        var outputNode = custom.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var negate = Node("MultiplyVector3", ("b", (object)new double[] { -1, -1, -1 }));
        var rotated = custom with
        {
            Nodes = [.. custom.Nodes, negate],
            Connections = [.. custom.Connections.Where(edge => edge.TargetNodeId != outputNode.Id || edge.TargetPortId is not ("right" or "up")),
                new(axes.Id, outputNode.Id, "right", "yAxis"),
                new(axes.Id, negate.Id, "a", "xAxis"),
                new(negate.Id, outputNode.Id, "up", null)]
        };
        RenderGraphCompilation.Compile(Renderer(rotated));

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
        Require(Enumerable.Range(1, packet.Length / 64 - 1).Count(index =>
                BitConverter.ToUInt32(packet, index * 64) == (uint)LiberaGpu.Core.GpuInstructionOpcode.ReadUniform &&
                BitConverter.ToUInt32(packet, index * 64 + 24) == (uint)LiberaGpu.Core.GpuUniformSlot.ViewProjection) == 1,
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
        var package = SpawnableGroupPackage.Compile(graph);
        var render = JsonNode.Parse(Encoding.UTF8.GetString(package.RootRenderConfiguration))!;
        var draw = render["cpuParticles"]!.AsArray().Single()!;
        Require(draw["billboard"] is null, "The hidden fixed billboard flag no longer exists.");
        var binary = Convert.FromBase64String(draw["renderGraph"]!.GetValue<string>());
        Require(BitConverter.ToUInt32(binary, 0) == RenderGraphCompilation.Magic, "Every CPU draw carries its compiled Render Graph.");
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

    public static void WriteFixtures(string directory)
    {
        Directory.CreateDirectory(directory);
        File.WriteAllBytes(Path.Combine(directory, "SpriteBillboard.lfrg"), RenderGraphCompilation.Compile(Renderer()).Binary);
        var custom = RenderGraphSchema.CreateDefault(Definition("CpuParticleSpriteDraw").Kind);
        var axes = custom.Nodes.Single(node => node.Kind.Value == "MatrixAxes");
        var output = custom.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var negate = Node("MultiplyVector3", ("b", (object)new double[] { -1, -1, -1 }));
        var rotated = custom with
        {
            Nodes = [.. custom.Nodes, negate],
            Connections = [.. custom.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId is not ("right" or "up")),
                new(axes.Id, output.Id, "right", "yAxis"),
                new(axes.Id, negate.Id, "a", "xAxis"),
                new(negate.Id, output.Id, "up", null)]
        };
        File.WriteAllBytes(Path.Combine(directory, "SpriteRotated90.lfrg"), RenderGraphCompilation.Compile(Renderer(rotated)).Binary);
        // #109: size = Scalability(0.5, 1, 2, 4, 8); the Core test sets the quality per tier.
        File.WriteAllBytes(Path.Combine(directory, "SpriteScalability.lfrg"),
            RenderGraphCompilation.Compile(ScalabilityTests.ScalableRenderer(Definition("CpuParticleSpriteDraw").Kind)).Binary);
        // #124: color = Render View Projection; the Core test sets perspective and orthographic views.
        File.WriteAllBytes(Path.Combine(directory, "SpriteProjection.lfrg"), RenderGraphCompilation.Compile(ProjectionRenderer()).Binary);
        var graph = Effect();
        File.WriteAllBytes(Path.Combine(directory, "CpuSpriteRenderGraph.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
    }

    /// <summary>#124: a sprite whose colour is the Render View's Projection (mode, vertical size, aspect, near).</summary>
    internal static GraphNodeSnapshot ProjectionRenderer(string rendererType = "CpuParticleSpriteDraw")
    {
        var graph = RenderGraphSchema.CreateDefault(Definition(rendererType).Kind);
        var view = graph.Nodes.First(node => node.Kind.Value == RenderGraphSchema.ViewKind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var color = Node("Vector4ToColor");
        var renderer = Definition(rendererType);
        return new GraphNodeSnapshot(Guid.NewGuid(), renderer.Kind, "Sprite", 0, 0, renderer.PortType, renderer.PortCategory,
            ChildGraph: graph with
            {
                Nodes = [.. graph.Nodes, color],
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "color"),
                    new(view.Id, color.Id, "a", "projection"), new(color.Id, output.Id, "color", null)]
            });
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
