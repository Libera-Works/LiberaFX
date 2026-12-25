using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;
using LiberaFx.Views.Gpu;

namespace LiberaFx.Tests;

// #146/#185 engine fixture for quality and LOD per view (docs/design/quality-lod.md §7), written by
// --draw-order-fixtures next to the draw order fixtures.
public static partial class DrawOrderTests
{
    /// <summary>
    /// quality-lod.lfxp: three 1 m Direct Draw sprites side by side along effect X at the owner (x −1.2, 0, +1.2):
    /// red "All" draws at every tier and distance; green "High" draws from Medium up (never on Low); blue "Near" draws
    /// on High and above only in band 0 (closer than 20 m). Engine tests look from 5 m and 30 m: on High the near view
    /// sees red, green and blue, the far view red and green; on Low both see red only.
    /// </summary>
    public const string QualityLodFixture = "quality-lod.lfxp";

    /// <summary>
    /// #231 quality-stop-gpu.lfxp: the GPU Particle with Procedural Model boxes (steady spawn) set to Stop and off on Low. Engine
    /// tests: at High it fills up; at Low no particle is alive; the first frame back at High holds at most what a frame
    /// spawns (it resumes empty, no catch-up).
    /// </summary>
    public const string QualityStopGpuFixture = "quality-stop-gpu.lfxp";

    /// <summary>#391 quality-stop-fluid-2d.lfxp, quality-stop-fluid-3d.lfxp: the samples FluidFire and Fluid3DFire, off on Low. Engine checks see
    /// the fire on High, nothing on Low, and less fire on the first frames back on High than before: it began anew.</summary>
    public static readonly (string File, string Sample)[] QualityStopFluidFixtures =
        [("quality-stop-fluid-2d.lfxp", "FluidFire"), ("quality-stop-fluid-3d.lfxp", "Fluid3DFire")];

    /// <summary>
    /// #249/#285 quality-lod-fade.lfxp (quality-lod.md §8.2.9): one white 1 m Direct Draw sprite at the owner, drawn at
    /// every tier only closer than 20 m, with a 10 s LOD transition; its Procedural Material reads LOD Fade: colour
    /// (1, −direction, 0, 1), so red while no window runs (or one fades in) and yellow while it fades out. Engine tests:
    /// two views start near (both red); one moves to 30 m and is read inside the window: it sees yellow, the near view
    /// still red.
    /// </summary>
    public const string QualityLodFadeFixture = "quality-lod-fade.lfxp";

    /// <summary>#249/#285 quality-lod-fade-gpu.lfxp: the same material and window on the default GPU Particle's sprites.</summary>
    public const string QualityLodFadeGpuFixture = "quality-lod-fade-gpu.lfxp";

    /// <summary>#300 quality-lod-fade-model.lfxp: the same material and window on a Direct Draw of a Procedural Model.</summary>
    public const string QualityLodFadeModelFixture = "quality-lod-fade-model.lfxp";

    /// <summary>#380 quality-lod-fade-shape.lfxp: the same window on a box with an Engine Material (builtin:unlit-color), which the
    /// checks bind to a one-sided material of the engine that shows (1, -LOD Fade direction, 0).</summary>
    public const string QualityLodFadeShapeFixture = "quality-lod-fade-shape.lfxp";

    /// <summary>#341 quality-lod-fade-{cpu,gpu,direct}-ribbon.lfxp: the same material and window on Ribbon cards (particles
    /// joined by birth, one a second: two seconds draw a metre; or a Point List).</summary>
    public const string QualityLodFadeRibbonFixtures = "quality-lod-fade-{0}-ribbon.lfxp";

    private static ProceduralRecipe FadeRecipe()
    {
        static ProceduralPixelOperation Pixel(uint kind, uint a = 0, uint b = 0, float value = 0)
        {
            var operation = ProceduralResourceSchema.CreatePixel(kind, a) with { InputB = b, Values = new float[12] };
            operation.Values[0] = value;
            return operation;
        }
        // 1: LOD Fade, 2: its direction, 3: zero, 4: −direction.
        return ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Operations = [Pixel(ProceduralResourceSchema.LodFadeKind), Pixel(28, 1, 0, 2), Pixel(1), Pixel(19, 3, 2)],
            OutputRegister = 4,
            OutputChannels = [new() { Constant = 1 }, new() { Register = 4 }, new() { Constant = 0 }, new() { Constant = 1 }]
        };
    }

    private static GraphNodeSnapshot FadeMaterial() => ProceduralPixelGraph.WithRecipe(MakeFadeNode("ProceduralMaterial"), FadeRecipe());

    private static string MaterialPin(GraphNodeSnapshot holder, Func<GraphNodeKind, bool> isRenderer) =>
        RendererInputs.OuterPin(holder.ChildGraph, holder.ChildGraph!.Nodes.Single(node => isRenderer(node.Kind)).Id,
            RendererInputs.MaterialPort)!;

    private static GraphNodeSnapshot MakeFadeNode(string typeName, params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == typeName);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters);
    }

    private static NodeParameterSnapshot FadeValue<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));

    // A renderer in one colour (white for a material that brings its own) and size 1 m (setSize false: its own size), drawn
    // only closer than 20 m.
    private static GraphNodeSnapshot LimitedRenderer(GraphNodeSnapshot renderer, double green, double blue, bool setSize = true)
    {
        var graph = renderer.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var compose = MakeFadeNode("ComposeVector4", FadeValue("r", "float", 1.0), FadeValue("g", "float", green),
            FadeValue("b", "float", blue), FadeValue("a", "float", 1.0));
        var color = MakeFadeNode("Vector4ToColor");
        var size = MakeFadeNode("FloatX2", FadeValue("value", "vector2", new[] { 1.0, 1.0 }));
        return renderer with
        {
            ChildGraph = graph with
            {
                Nodes = [.. graph.Nodes, compose, color, .. setSize ? new[] { size } : []],
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id ||
                    (edge.TargetPortId != "color" && (!setSize || edge.TargetPortId != "size"))),
                    new(compose.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color"),
                    .. setSize ? new[] { new GraphConnectionSnapshot(size.Id, output.Id, "size") } : []]
            },
            Parameters = Set(renderer.Parameters, DrawLevels.RendererParameterId, "string", "[[0],[0],[0],[0],[0]]")
        };
    }

    // transition: the LOD window in seconds (the fade fixtures: the 10 s maximum; the #254 skip fixtures: none).
    private static void WriteFadeFixture(string directory, string file, GraphSnapshot graph,
        double transition = DrawLevels.MaximumTransition)
    {
        var near = new LodTierBands(null, [20]);
        graph = graph with
        {
            AutoDestroyWhenIdle = false,
            LodLevels = new ScopeLodLevels(DrawLevels.DefaultHysteresis, [near, near, near, near, near], transition)
        };
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph));
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        Require(render.RootElement.GetProperty(DrawLevelsLowering.Property).TryGetProperty("transition", out var written) ?
            written.GetDouble() == transition : transition == 0.5, $"{file} has a {transition} s LOD transition.");
        File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(package));
    }

    private static void WriteQualityLodFadeFixture(string directory)
    {
        var owner = MakeFadeNode("OwnerMatrix");
        var plain = Node(DirectDrawSchema.Kind, CpuParticleSchema.CreateChild(DirectDrawSchema.Kind)) with { Name = "Fading" };
        var draw = plain with
        {
            ChildGraph = plain.ChildGraph! with
            {
                Nodes = plain.ChildGraph.Nodes.Select(node => DrawOrder.IsRenderer(node.Kind) ? LimitedRenderer(node, 1, 1) : node).ToArray()
            }
        };
        var pixels = FadeMaterial();
        WriteFadeFixture(directory, QualityLodFadeFixture, new GraphSnapshot([owner, pixels, draw],
            [new(owner.Id, draw.Id, "drawMatrix", "value"), new(pixels.Id, draw.Id, MaterialPin(draw, DrawOrder.IsRenderer), "value")]));

        foreach (var engine in new[] { "cpu", "gpu", "direct" })
            WriteFadeFixture(directory, string.Format(QualityLodFadeRibbonFixtures, engine),
                MaterialParameterFixtures.RibbonGraph(engine, "TopologyChain", FadeRecipe(),
                    FadeValue(DrawLevels.RendererParameterId, "string", "[[0],[0],[0],[0],[0]]")));

        var square = MaterialParameterFixtures.SquareModel();
        var modelChild = DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin);
        var solid = Node(DirectDrawSchema.Kind, modelChild with
        {
            Nodes = modelChild.Nodes.Select(node => DrawOrder.IsRenderer(node.Kind)
                ? LimitedRenderer(RenderGraphSchema.WithDefault(node), 1, 1, setSize: false) : node).ToArray()
        }) with { Name = "Fading model" };
        WriteFadeFixture(directory, QualityLodFadeModelFixture, new GraphSnapshot([owner, pixels, square, solid],
            [new(owner.Id, solid.Id, "drawMatrix", "value"), new(square.Id, solid.Id, modelPin, "value"),
                new(pixels.Id, solid.Id, materialPin, "value")]));
        var bound = MakeFadeNode("EngineMaterial", FadeValue("materialSchema", "string",
            RenderNodeSchema.EncodeMaterials([new LiberaFx.Services.Assets.EngineMaterial(0, "builtin:unlit-color", "Unlit color", [])])));
        // Not the square: a one-sided material shows nothing of it from behind.
        var cube = MaterialParameterFixtures.BoxModel();
        WriteFadeFixture(directory, QualityLodFadeShapeFixture, new GraphSnapshot([owner, bound, cube, solid],
            [new(owner.Id, solid.Id, "drawMatrix", "value"), new(cube.Id, solid.Id, modelPin, "value"),
                new(bound.Id, solid.Id, materialPin, "value")]));

        var definition = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        var gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80,
            definition.PortType, definition.PortCategory));
        var child = GpuRenderGraph.Synchronize(gpu.ChildGraph, GpuParticleEditorService.ReadState(gpu), gpu.Id);
        var (pinned, pin) = GpuRenderGraph.RendererPin(gpu with
        {
            ChildGraph = child with
            {
                Nodes = child.Nodes.Select(node => GpuRenderGraph.IsRenderer(node.Kind) ? LimitedRenderer(node, 1, 1) : node).ToArray()
            }
        });
        WriteFadeFixture(directory, QualityLodFadeGpuFixture, new GraphSnapshot([pinned, pixels], [new(pixels.Id, pinned.Id, pin, "value")]));
    }

    private static void WriteQualityStopGpuFixture(string directory)
    {
        // Procedural boxes: no engine asset to bind in any engine.
        var graph = GpuModelRendererTests.ProceduralSample(out var gpu);
        graph = DrawLevelsEdits.SetTierOn(DrawLevelsEdits.SetStop(graph, gpu.Id, true), gpu.Id, 0, false);
        var package = SpawnableGroupPackage.Compile(graph);
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        var stops = render.RootElement.GetProperty(DrawLevelsLowering.StopsProperty);
        Require(stops.GetArrayLength() == 1 && stops[0].GetProperty("kind").GetString() == "gpu" && stops[0].GetProperty("tiers").GetInt32() == 1,
            $"{QualityStopGpuFixture} stops its GPU Particle on Low: {stops}");
        File.WriteAllBytes(Path.Combine(directory, QualityStopGpuFixture), SpawnableGroupPackageBinary.Serialize(package));
    }

    private static void WriteQualityStopFluidFixtures(string directory)
    {
        foreach (var (file, sample) in QualityStopFluidFixtures)
        {
            var graph = ParticleSamples.Create(sample);
            var fluid = DrawLevelsTree.Walk(DrawLevelsTree.Build(graph)).Single(place => place.Row.Kind == DrawLevelsRowKind.Fluid).Row.Node;
            var package = SpawnableGroupPackage.Compile(DrawLevelsEdits.SetTierOn(graph, fluid.Id, 0, false));
            using var render = JsonDocument.Parse(package.RootRenderConfiguration);
            var stops = render.RootElement.GetProperty(DrawLevelsLowering.StopsProperty);
            Require(stops.GetArrayLength() == 1 && stops[0].GetProperty("system").GetGuid() == fluid.Id && stops[0].GetProperty("tiers").GetInt32() == 1,
                $"{file} stops its fluid on Low: {stops}");
            File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(package));
        }
    }

    // Three 1 m sprites at the owner: red "All", green "High" and blue "Near", each with its quality / LOD entry. y: of the green one.
    private static GraphSnapshot ThreeSprites(double y, string high, string near)
    {
        GraphNodeSnapshot Make(string typeName, params NodeParameterSnapshot[] parameters)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == typeName);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
                Parameters: parameters.Length == 0 ? null : parameters);
        }
        NodeParameterSnapshot Value<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));
        var owner = Make("OwnerMatrix");
        var nodes = new List<GraphNodeSnapshot> { owner };
        var edges = new List<GraphConnectionSnapshot>();
        void Sprite(string name, double x, double[] color, string levels, double y = 0)
        {
            var draw = Node(DirectDrawSchema.Kind, CpuParticleSchema.CreateChild(DirectDrawSchema.Kind)) with { Name = name };
            var tint = Make("Color", Value("value", "color", color));
            var size = Make("FloatX2", Value("value", "vector2", new[] { 1.0, 1.0 }));
            GraphNodeSnapshot Renderer(GraphNodeSnapshot renderer)
            {
                var graph = renderer.ChildGraph!;
                var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
                return renderer with
                {
                    ChildGraph = graph with
                    {
                        Nodes = [.. graph.Nodes, tint, size],
                        Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id ||
                            (edge.TargetPortId != "color" && edge.TargetPortId != "size")),
                            new(tint.Id, output.Id, "color"), new(size.Id, output.Id, "size")]
                    },
                    Parameters = Set(renderer.Parameters, DrawLevels.RendererParameterId, "string", levels)
                };
            }
            draw = draw with
            {
                ChildGraph = draw.ChildGraph! with
                {
                    Nodes = draw.ChildGraph.Nodes.Select(node => DrawOrder.IsRenderer(node.Kind) ? Renderer(node) : node).ToArray()
                }
            };
            var local = Make("MatrixCompose", Value("row0", "vector4", new[] { 1.0, 0.0, 0.0, x }),
                Value("row1", "vector4", new[] { 0.0, 1.0, 0.0, y }));
            var placed = Make("MatrixMultiply");
            nodes.AddRange([local, placed, draw]);
            edges.AddRange([new(owner.Id, placed.Id, "parent", "value"), new(local.Id, placed.Id, "local", "value"),
                new(placed.Id, draw.Id, "drawMatrix", "value")]);
        }
        Sprite("All", -1.2, [1, 0, 0, 1], "");
        Sprite("High", 0, [0, 1, 0, 1], high, y);
        Sprite("Near", 1.2, [0, 0, 1, 1], near);
        return new GraphSnapshot(nodes, edges) { AutoDestroyWhenIdle = false };
    }

    private static void WriteQualityLodFixture(string directory)
    {
        var near = new LodTierBands(null, [20]);
        var graph = ThreeSprites(0, "[false,true,true,true,true]", "[false,false,[0],[0],[0]]") with
        {
            LodLevels = new ScopeLodLevels(DrawLevels.DefaultHysteresis, [LodTierBands.None, LodTierBands.None, near, near, near])
        };
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph));
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        Require(render.RootElement.GetProperty(DrawLevelsLowering.Property).GetProperty("entries").GetArrayLength() == 2,
            $"{QualityLodFixture} has two LOD entries.");
        File.WriteAllBytes(Path.Combine(directory, QualityLodFixture), SpawnableGroupPackageBinary.Serialize(package));
    }
}
