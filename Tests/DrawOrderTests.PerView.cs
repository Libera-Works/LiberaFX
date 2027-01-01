using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Views.Gpu;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #285 engine fixtures for per-camera evaluation (docs/design/camera-views.md "Per-view evaluation"), written by
// --draw-order-fixtures next to the draw order fixtures.
public static partial class DrawOrderTests
{
    /// <summary>
    /// #285 per-view.lfxp: one 1 m Direct Draw sprite (a CPU sprite) at the owner whose Render Graph colours it by the
    /// camera: red when the Render View's position X (effect space) is at least 0, green below. Engine tests look from two
    /// Game cameras on either side of effect X at once: each must see its own colour (one red, one green). Before #285
    /// both saw the colour of the one camera the graph ran for.
    /// </summary>
    public const string PerViewFixture = "per-view.lfxp";

    /// <summary>#285 per-view-gpu.lfxp: the same camera colour on the default GPU Particle's sprites.</summary>
    public const string PerViewGpuFixture = "per-view-gpu.lfxp";

    /// <summary>#285 per-view-gpu-ribbon.lfxp: the same camera colour on the GPU ribbons of TwinFixtures.GpuGlowTrails.</summary>
    public const string PerViewGpuRibbonFixture = "per-view-gpu-ribbon.lfxp";

    /// <summary>
    /// #285 per-view-ribbon.lfxp: the same camera colour on the Direct Draw's list ribbon (DirectDrawTests.Sample "ribbon"),
    /// camera-facing: a CPU ribbon. per-view-chain-ribbon.lfxp: the same on CurveFixtures.FaceCamera (a CPU Particle
    /// drawn as a Chain ribbon: a particle topology).
    /// </summary>
    public const string PerViewRibbonFixture = "per-view-ribbon.lfxp";
    public const string PerViewChainRibbonFixture = "per-view-chain-ribbon.lfxp";

    /// <summary>
    /// #285 per-view-model.lfxp: a Direct Draw of the engine cube at the owner whose Render Graph scales it by the camera:
    /// full size when the Render View's position X (effect space) is at least 0, nothing below. A camera on the one side
    /// sees the cube while one on the other side sees none.
    /// </summary>
    public const string PerViewModelFixture = "per-view-model.lfxp";

    /// <summary>
    /// #300 per-view-model-wired.lfxp: the same cube with an Engine Material (builtin:unlit-color) whose Color is wired to a
    /// red value: the material object is the effect's own, and every view's copy of the draw uses that one.
    /// </summary>
    public const string PerViewWiredModelFixture = "per-view-model-wired.lfxp";

    /// <summary>
    /// #571 per-view-camera-box.lfxp: the wired cube at (1, 2, 3) in the world, wherever the effect stands, without the camera scale, so
    /// that every view shares one draw, with a Camera box of
    /// 10 m half size: a camera near the cube has it in its box, one 40 m away has not.
    /// </summary>
    public const string PerViewCameraBoxFixture = "per-view-camera-box.lfxp";

    /// <summary>#285 per-view-metaball.lfxp: the DirectMetaball sample's surface at the owner, its Radius the same camera scale.</summary>
    public const string PerViewMetaballFixture = "per-view-metaball.lfxp";

    /// <summary>#566 per-view-slot-metaball.lfxp: that surface under the Distortion slot: one texture for every camera, so it follows one camera.</summary>
    public const string PerViewSlotMetaballFixture = "per-view-slot-metaball.lfxp";

    /// <summary>#300 per-view-metaball-material.lfxp: that surface with a constant Engine Material (builtin:unlit-color).</summary>
    public const string PerViewMetaballMaterialFixture = "per-view-metaball-material.lfxp";

    /// <summary>#285 per-view-gpu-model.lfxp: the same camera scale on the default GPU Particle's cubes.</summary>
    public const string PerViewGpuModelFixture = "per-view-gpu-model.lfxp";

    /// <summary>#380 per-view-gpu-shape.lfxp: the same on LIBERA FX's own box with an Engine Material (builtin:unlit-color, wired to red).</summary>
    public const string PerViewGpuShapeFixture = "per-view-gpu-shape.lfxp";

    /// <summary>
    /// #285 per-view-decal.lfxp (a red Direct Decal at the owner) and per-view-gpu-decal.lfxp (GpuDecalRowFixture):
    /// the boxes' size is the same camera scale. A decal is one object for every camera: it follows one of them.
    /// </summary>
    public const string PerViewDecalFixture = "per-view-decal.lfxp";
    public const string PerViewGpuDecalFixture = "per-view-gpu-decal.lfxp";

    /// <summary>
    /// #285 per-view-wrap.lfxp (a Direct Draw sprite whose place is 20 m to -X of the owner) and per-view-wrap-gpu.lfxp (the
    /// default GPU Particle's sprites, at the owner): Camera Wrap with a 20 m box centred 10 m to -X of the camera. A camera
    /// 3 to 4 m to +X of the owner has the sprite at the owner; one as far to -X has it 20 m away, out of its sight.
    /// </summary>
    public const string PerViewWrapFixture = "per-view-wrap.lfxp";
    public const string PerViewWrapGpuFixture = "per-view-wrap-gpu.lfxp";

    // A magenta 1 m sprite renderer that Camera Wrap places; from: where it is before the wrap (null: the particle's place, on
    // the GPU, whose bounds are then the wrap's box at the camera).
    private static GraphNodeSnapshot CameraWrapRenderer(GraphNodeSnapshot renderer, double[]? from)
    {
        renderer = RenderGraphSchema.WithDefault(renderer);
        var graph = renderer.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var wrap = MakeFadeNode(RenderGraphCameraWrapLowering.Kind, FadeValue("size", "vector3", new[] { 20.0, 100, 100 }),
            FadeValue("center", "vector3", new[] { -10.0, 0, 0 }), FadeValue("fade", "float", 0.0));
        var magenta = MakeFadeNode("FloatX4", FadeValue("value", "vector4", new[] { 1.0, 0, 1, 1 }));
        var color = MakeFadeNode("Vector4ToColor");
        var size = MakeFadeNode("FloatX2", FadeValue("value", "vector2", new[] { 1.0, 1.0 }));
        var place = MakeFadeNode("FloatX3", FadeValue("value", "vector3", from ?? [0, 0, 0]));
        var parameters = renderer.Parameters ?? [];
        if (from is null)
            parameters = [.. parameters.Where(parameter => !RendererBounds.ParameterIds.Contains(parameter.Id)),
                FadeValue(RendererBounds.ModeParameterId, "string", RendererBounds.Camera),
                FadeValue(RendererBounds.CenterParameterId, "vector3", new[] { -10.0, 0, 0 }),
                FadeValue(RendererBounds.ExtentParameterId, "vector3", new[] { 10.0, 50, 50 })];
        return renderer with
        {
            Parameters = parameters,
            ChildGraph = graph with
            {
                Nodes = [.. graph.Nodes, wrap, magenta, color, size, .. from is null ? Array.Empty<GraphNodeSnapshot>() : [place]],
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id ||
                    edge.TargetPortId is not ("position" or "color" or "size")),
                    new(wrap.Id, output.Id, "position", "position"), new(magenta.Id, color.Id, "a"),
                    new(color.Id, output.Id, "color"), new(size.Id, output.Id, "size"),
                    .. from is null ? Array.Empty<GraphConnectionSnapshot>() : [new(place.Id, wrap.Id, "position")]]
            }
        };
    }

    // A model renderer whose scale (a metaball renderer: whose radius; a decal renderer: whose size) is step(view X, 0).
    internal static GraphNodeSnapshot CameraScaleRenderer(GraphNodeSnapshot renderer, string port = "scale")
    {
        renderer = RenderGraphSchema.WithDefault(renderer);
        var graph = renderer.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var view = MakeFadeNode(RenderGraphSchema.ViewKind);
        var rows = MakeFadeNode("MatrixBreak");
        var lanes = MakeFadeNode("BreakVector4");
        var side = MakeFadeNode("Step", FadeValue("b", "float", 0.0));
        var scale = MakeFadeNode("ComposeVector3");
        return renderer with
        {
            ChildGraph = graph with
            {
                Nodes = [.. graph.Nodes, view, rows, lanes, side, scale],
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != port),
                    new(view.Id, rows.Id, "matrix", "matrix"), new(rows.Id, lanes.Id, "a", "row0"),
                    new(lanes.Id, side.Id, "a", "w"), new(side.Id, scale.Id, "x", "value"), new(side.Id, scale.Id, "y", "value"),
                    new(side.Id, scale.Id, "z", "value"),
                    port == "radius" ? new(side.Id, output.Id, port, "value") : new(scale.Id, output.Id, port, "value")]
            }
        };
    }

    /// <summary>The graph of per-view-decal.lfxp; its Direct Draw is decal.</summary>
    internal static GraphSnapshot CameraDecal(out GraphNodeSnapshot decal)
    {
        var owner = MakeFadeNode("OwnerMatrix");
        var child = DirectDrawSchema.CreateDecalChild(out var card, out _);
        child = child with { Nodes = child.Nodes.Select(node => node.Id == card ? CameraScaleRenderer(node, "size") : node).ToArray() };
        decal = DirectDrawAuthoring.WithFade(Node(DirectDrawSchema.Kind, child) with { Name = "Camera decal" }, 1e6, [1, .1, .1]);
        return new GraphSnapshot([owner, decal], [new(owner.Id, decal.Id, "drawMatrix", "value")]);
    }

    /// <summary>The graph of per-view-gpu-decal.lfxp; its GPU Particle is particle.</summary>
    internal static GraphSnapshot CameraGpuDecal(out GraphNodeSnapshot particle)
    {
        var graph = GpuDecalRowFixture.Create();
        var source = graph.Nodes.Single(node => node.Kind == GpuParticleEditorService.Kind);
        var child = GpuRenderGraph.Synchronize(source.ChildGraph, GpuParticleEditorService.ReadState(source), source.Id);
        var changed = source with
        {
            ChildGraph = child with
            {
                Nodes = child.Nodes.Select(node => GpuRenderGraph.IsRenderer(node.Kind) ? CameraScaleRenderer(node, "size") : node).ToArray()
            }
        };
        particle = changed;
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == source.Id ? changed : node).ToArray() };
    }

    private static GraphNodeSnapshot UnlitMaterial(out string schema)
    {
        schema = RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, "builtin:unlit-color", "Unlit color",
            [new EngineMaterialParameter("Color", "vector", JsonSerializer.SerializeToElement(new[] { 1d, 1, 1, 1 }))])]);
        return MakeFadeNode("EngineMaterial", FadeValue("materialSchema", "string", schema));
    }

    private static void WritePerViewModelFixtures(string directory)
    {
        static GraphNodeSnapshot Scaled(GraphNodeSnapshot owner, Func<GraphNodeKind, bool> renderer) => owner with
        {
            ChildGraph = owner.ChildGraph! with
            {
                Nodes = owner.ChildGraph.Nodes.Select(node => renderer(node.Kind) ? CameraScaleRenderer(node) : node).ToArray()
            }
        };
        // The Direct model at the owner instead of the sample's fixed matrix.
        var sample = DirectDrawTests.Sample(out var draw, "model");
        var owner = MakeFadeNode("OwnerMatrix");
        var direct = sample with
        {
            Nodes = [owner, .. sample.Nodes.Where(node => node.Name != "Matrix Compose" && node.Kind.Value != "MatrixCompose")
                .Select(node => node.Id == draw.Id ? Scaled(node, DrawOrder.IsRenderer) : node)],
            Connections = [.. sample.Connections.Where(edge => edge.TargetNodeId != draw.Id || edge.TargetPortId != "drawMatrix"),
                new(owner.Id, draw.Id, "drawMatrix", "value")]
        };
        WritePerViewFixture(directory, PerViewModelFixture, direct, "cpu");
        var material = UnlitMaterial(out var schema);
        var red = MakeFadeNode("FloatX4", FadeValue("value", "vector4", new[] { 1.0, 0, 0, 1 }));
        var materialPin = CpuParticleSchema.PortId(draw.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleInputMaterial").Id);
        WritePerViewFixture(directory, PerViewWiredModelFixture, direct with
        {
            Nodes = [.. direct.Nodes, material, red],
            Connections = [.. direct.Connections, new(red.Id, material.Id, RenderNodeSchema.Describe(schema).Single().Id),
                new(material.Id, draw.Id, materialPin, "value")]
        }, "cpu");
        var plain = sample.Nodes.Single(node => node.Id == draw.Id);
        plain = plain with
        {
            ChildGraph = plain.ChildGraph! with
            {
                Nodes = [.. plain.ChildGraph.Nodes.Select(node => !DrawOrder.IsRenderer(node.Kind) ? node : node with
                {
                    Parameters = [.. (node.Parameters ?? []).Where(parameter => !RendererBounds.ParameterIds.Contains(parameter.Id)),
                        FadeValue(RendererBounds.ModeParameterId, "string", RendererBounds.Camera),
                        FadeValue(RendererBounds.ExtentParameterId, "vector3", new[] { 10.0, 10, 10 })]
                })]
            }
        };
        var shared = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(sample with
        {
            AutoDestroyWhenIdle = false,
            Nodes = [.. sample.Nodes.Select(node => node.Id == draw.Id ? plain : node), material, red],
            Connections = [.. sample.Connections, new(red.Id, material.Id, RenderNodeSchema.Describe(schema).Single().Id),
                new(material.Id, draw.Id, materialPin, "value")]
        }));
        Require(!System.Text.Encoding.UTF8.GetString(shared.RootRenderConfiguration).Contains("\"viewDependent\"", StringComparison.Ordinal),
            $"{PerViewCameraBoxFixture}: one draw for every view.");
        File.WriteAllBytes(Path.Combine(directory, PerViewCameraBoxFixture), SpawnableGroupPackageBinary.Serialize(shared));
        // A camera-dependent Procedural Model is a compile error: Unity and Godot place it on the CPU, for one camera.
        var engine = direct.Nodes.Single(node => GraphNodeDefinition.Find(node.Kind)?.TypeName == "EngineModel");
        var procedural = MakeFadeNode("ProceduralModel");
        var refused = direct with
        {
            Nodes = [.. direct.Nodes.Where(node => node.Id != engine.Id), procedural],
            Connections = [.. direct.Connections.Select(edge => edge.SourceNodeId == engine.Id ? edge with { SourceNodeId = procedural.Id } : edge)]
        };
        try
        {
            SpawnableGroupPackage.Compile(refused);
            throw new InvalidOperationException("A camera-dependent CPU Procedural Model compiled.");
        }
        catch (InvalidDataException error) when (error.Message.Contains("Procedural Model", StringComparison.Ordinal)) { }
        var gpu = GpuModelRendererTests.Sample(out var particle);
        WritePerViewFixture(directory, PerViewGpuModelFixture, gpu with
        {
            Nodes = gpu.Nodes.Select(node => node.Id == particle.Id ? Scaled(node, GpuRenderGraph.IsRenderer) : node).ToArray()
        }, "gpu");
        var shape = GpuModelRendererTests.ProceduralSample(out particle);
        shape = shape with { Nodes = [.. shape.Nodes.Select(node => node.Id == particle.Id ? node : MaterialParameterFixtures.BoxModel() with { Id = node.Id })] };
        var (pinned, pin) = GpuRenderGraph.RendererPin(Scaled(particle, GpuRenderGraph.IsRenderer));
        WritePerViewFixture(directory, PerViewGpuShapeFixture, shape with
        {
            Nodes = [.. shape.Nodes.Select(node => node.Id == pinned.Id ? pinned : node), material, red],
            Connections = [.. shape.Connections, new(red.Id, material.Id, RenderNodeSchema.Describe(schema).Single().Id), new(material.Id, pinned.Id, pin, "value")]
        }, "gpu");
    }

    // A renderer whose colour is (step(view X, 0), 1 − that, 0, 1) and size 1 m.
    private static GraphNodeSnapshot CameraColorRenderer(GraphNodeSnapshot renderer)
    {
        var graph = renderer.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var view = MakeFadeNode(RenderGraphSchema.ViewKind);
        var rows = MakeFadeNode("MatrixBreak");
        var lanes = MakeFadeNode("BreakVector4");
        var side = MakeFadeNode("Step", FadeValue("b", "float", 0.0));
        var other = MakeFadeNode("Subtract", FadeValue("a", "float", 1.0));
        var compose = MakeFadeNode("ComposeVector4", FadeValue("a", "float", 1.0));
        var color = MakeFadeNode("Vector4ToColor");
        var size = MakeFadeNode("FloatX2", FadeValue("value", "vector2", new[] { 1.0, 1.0 }));
        return renderer with
        {
            ChildGraph = graph with
            {
                Nodes = [.. graph.Nodes, view, rows, lanes, side, other, compose, color, size],
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id ||
                    (edge.TargetPortId != "color" && edge.TargetPortId != "size")),
                    new(view.Id, rows.Id, "matrix", "matrix"), new(rows.Id, lanes.Id, "a", "row0"),
                    new(lanes.Id, side.Id, "a", "w"), new(side.Id, compose.Id, "r", "value"), new(side.Id, other.Id, "b", "value"),
                    new(other.Id, compose.Id, "g"), new(compose.Id, color.Id, "a", "value"),
                    new(color.Id, output.Id, "color"), new(size.Id, output.Id, "size")]
            }
        };
    }

    private static void WritePerViewFixture(string directory, string file, GraphSnapshot graph, string path)
    {
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph with { AutoDestroyWhenIdle = false }));
        // The draw says it reads the camera (#285 viewDependent).
        var text = System.Text.Encoding.UTF8.GetString(path == "cpu" ? package.RootRenderConfiguration : package.RootGpuPrograms);
        Require(text.Contains("\"viewDependent\"", StringComparison.Ordinal), $"{file} marks its draw view-dependent.");
        File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(package));
    }

    private static void WritePerViewFixtures(string directory)
    {
        var owner = MakeFadeNode("OwnerMatrix");
        var draw = Node(DirectDrawSchema.Kind, CpuParticleSchema.CreateChild(DirectDrawSchema.Kind)) with { Name = "Camera colour" };
        draw = draw with
        {
            ChildGraph = draw.ChildGraph! with
            {
                Nodes = draw.ChildGraph.Nodes.Select(node => DrawOrder.IsRenderer(node.Kind) ? CameraColorRenderer(node) : node).ToArray()
            }
        };
        WritePerViewFixture(directory, PerViewFixture, new GraphSnapshot([owner, draw], [new(owner.Id, draw.Id, "drawMatrix", "value")]), "cpu");

        var definition = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        var gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80,
            definition.PortType, definition.PortCategory));
        var child = GpuRenderGraph.Synchronize(gpu.ChildGraph, GpuParticleEditorService.ReadState(gpu), gpu.Id);
        gpu = gpu with
        {
            ChildGraph = child with
            {
                Nodes = child.Nodes.Select(node => GpuRenderGraph.IsRenderer(node.Kind) ? CameraColorRenderer(node) : node).ToArray()
            }
        };
        WritePerViewFixture(directory, PerViewGpuFixture, new GraphSnapshot([gpu], []), "gpu");

        static GraphNodeSnapshot Wrapped(GraphNodeSnapshot node, GraphSnapshot graph, Func<GraphNodeKind, bool> renderer, double[]? from) =>
            node with { ChildGraph = graph with { Nodes = graph.Nodes.Select(item => renderer(item.Kind) ? CameraWrapRenderer(item, from) : item).ToArray() } };
        var wrapped = Wrapped(draw, CpuParticleSchema.CreateChild(DirectDrawSchema.Kind), DrawOrder.IsRenderer, [-20, 0, 0]);
        WritePerViewFixture(directory, PerViewWrapFixture,
            new GraphSnapshot([owner, wrapped], [new(owner.Id, wrapped.Id, "drawMatrix", "value")]), "cpu");
        WritePerViewFixture(directory, PerViewWrapGpuFixture, new GraphSnapshot([Wrapped(gpu, child, GpuRenderGraph.IsRenderer, null)], []), "gpu");

        var replaced = 0;
        var ribbons = CameraColorRibbons(LiberaFx.Tests.TwinFixtures.GpuGlowTrails(), ref replaced);
        Require(replaced > 0, $"{PerViewGpuRibbonFixture} has a Ribbon renderer.");
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(ribbons with { AutoDestroyWhenIdle = false }));
        // The GPU ribbon says its Render Graph reads the view rows and it faces the camera (#285: 1 | 8).
        Require(System.Text.Encoding.UTF8.GetString(package.RootGpuPrograms).Contains("\"viewDependent\":9", StringComparison.Ordinal),
            $"{PerViewGpuRibbonFixture} marks its GPU ribbon view-dependent (view rows, camera facing).");
        File.WriteAllBytes(Path.Combine(directory, PerViewGpuRibbonFixture), SpawnableGroupPackageBinary.Serialize(package));

        // CPU ribbons: a list ribbon made camera-facing, and a particle topology.
        var list = DirectDrawTests.Sample(out _, "ribbon");
        list = list with { Nodes = list.Nodes.Select(node => node.ChildGraph is null ? node : node with
        {
            ChildGraph = node.ChildGraph with
            {
                Nodes = node.ChildGraph.Nodes.Select(item => !RibbonRendererSchema.Is(item.Kind) ? item : item with
                {
                    Parameters = [.. (item.Parameters ?? []).Where(parameter => parameter.Id != "cameraFacing"),
                        new("cameraFacing", "bool", JsonSerializer.SerializeToElement(true))]
                }).ToArray()
            }
        }).ToArray() };
        foreach (var (source, file) in new[] { (list, PerViewRibbonFixture),
                     (CurveFixtures.FaceCamera(), PerViewChainRibbonFixture) })
        {
            replaced = 0;
            var colored = CameraColorRibbons(source, ref replaced);
            Require(replaced > 0, $"{file} has a Ribbon renderer.");
            WritePerViewFixture(directory, file, colored, "cpu");
        }
        WritePerViewModelFixtures(directory);
        WritePerViewFixture(directory, PerViewDecalFixture, CameraDecal(out _), "cpu");
        WritePerViewFixture(directory, PerViewGpuDecalFixture, CameraGpuDecal(out _), "gpu");
        // #647 a light whose radius is the camera scale: of a Direct Draw, and of GPU particles
        WritePerViewFixture(directory, "per-view-light.lfxp", LightRendererTests.Direct(out _, camera: true), "cpu");
        var lights = LightsFixture.GpuGraph(LightRenderer.Engine, out var lamps);
        WritePerViewFixture(directory, "per-view-gpu-light.lfxp", lights with { Nodes = [.. lights.Nodes.Select(node => node.Id != lamps ? node : node with { ChildGraph = node.ChildGraph! with
            { Nodes = [.. node.ChildGraph.Nodes.Select(item => LightRenderer.Is(item.Kind) ? CameraScaleRenderer(item, "radius") : item)] } })] }, "gpu");
        var surface = LiberaFx.Services.Samples.ParticleSamples.Create("DirectMetaball");
        surface = surface with
        {
            Nodes = surface.Nodes.Select(node => node.Kind != DirectDrawSchema.Kind ? node : node with
            {
                ChildGraph = node.ChildGraph! with
                {
                    Nodes = node.ChildGraph.Nodes.Select(item => DrawOrder.IsRenderer(item.Kind) ? CameraScaleRenderer(item, "radius") : item).ToArray()
                }
            }).ToArray()
        };
        WritePerViewFixture(directory, PerViewMetaballFixture, surface, "cpu");
        WritePerViewFixture(directory, PerViewSlotMetaballFixture, surface with
        {
            Nodes = surface.Nodes.Select(node => node.Kind != DirectDrawSchema.Kind ? node : node with
            {
                ChildGraph = node.ChildGraph! with
                {
                    Nodes = node.ChildGraph.Nodes.Select(item => !DrawOrder.IsRenderer(item.Kind) ? item : item with
                    {
                        Parameters = [.. (item.Parameters ?? []).Where(parameter => parameter.Id != RenderTargets.ParameterId),
                            FadeValue(RenderTargets.ParameterId, "string", "Distortion")]
                    }).ToArray()
                }
            }).ToArray()
        }, "cpu");
        // The sample's Direct Draw has no Material pin: its renderer gets one from a Material input.
        var ball = surface.Nodes.Single(node => node.Kind == DirectDrawSchema.Kind);
        var input = MakeFadeNode("CpuParticleInputMaterial");
        var renderer = ball.ChildGraph!.Nodes.Single(node => DrawOrder.IsRenderer(node.Kind));
        var skinned = ball with
        {
            ChildGraph = ball.ChildGraph with
            {
                Nodes = [.. ball.ChildGraph.Nodes, input],
                Connections = [.. ball.ChildGraph.Connections, new(input.Id, renderer.Id, "material", "value")]
            }
        };
        var material = UnlitMaterial(out _);
        var materialPin = CpuParticleSchema.PortId(input.Id);
        WritePerViewFixture(directory, PerViewMetaballMaterialFixture, surface with
        {
            Nodes = [.. surface.Nodes.Select(node => node.Id == ball.Id ? skinned : node), material],
            Connections = [.. surface.Connections, new(material.Id, ball.Id, materialPin, "value")]
        }, "cpu");
    }

    private static GraphSnapshot CameraColorRibbons(GraphSnapshot graph, ref int replaced)
    {
        var nodes = new List<GraphNodeSnapshot>();
        foreach (var node in graph.Nodes)
        {
            var current = node;
            if (CpuParticleSchema.IsRibbonRenderer(node.Kind) || RibbonRendererSchema.Is(node.Kind))
            {
                current = CameraColorRenderer(node.ChildGraph is null ? node with { ChildGraph = RibbonRendererCompiler.DefaultRenderGraph(node) } : node);
                replaced++;
            }
            else if (node.ChildGraph is { } child) current = node with { ChildGraph = CameraColorRibbons(child, ref replaced) };
            nodes.Add(current);
        }
        return graph with { Nodes = nodes };
    }
}
