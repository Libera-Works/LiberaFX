using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// #341 (docs/design/ribbon-materials.md): what a Procedural Material reads on a ribbon, in its pixels. The particles are those of
// values-*: one a second, rising at 1 m/s for 4 s. The attribute Custom0 is the effect's time / 10 when the particle was born.
//   values-{cpu,gpu}-chain.lfxp   the particles joined by birth. The material shows (normalized age, random, Custom0): the
//                                 height / 4 and the birth / 10 change evenly along the ribbon, the random value is one per segment
//   values-{cpu,gpu}-trail.lfxp   half a second of trail behind each particle: the height / 4 again, as a trail point keeps the
//                                 values it was laid with; random value and Custom0 are the same along a trail
//   color-{cpu,gpu}-trail.lfxp    its Particle Color: white, the strip's colour after the Render Graph (the particles are red)
//   tile-{cpu,gpu}-chain.lfxp     its UV, (U, V, 0), with Tile every 0.25 m: U runs from 0 to 1 in every repeat
//   tilepicture-{cpu,gpu}-chain.lfxp   the same with an Engine Texture in its first texture slot (#647)
//   long-gpu-chain.lfxp           500 particles a second, white, and 64 pieces between each two: 128,000 quads in the 4 s of a life, more than a mesh of a ribbon has (#647)
//   tile-direct-ribbon.lfxp       the same on a Point List of one metre
//   normal-{cpu,gpu}-chain.lfxp   its Surface Normal / 2 + 0.5 in the axes of the world (#490); normalcamera-*: in those of the camera.
//                                 The strips do not turn to the camera: they face (0.6, 0, -0.8), to the right and to the front
//   bump-{cpu,gpu}-{chain,sprite,model}.lfxp   the same with a picture in the material's Normal slot that leans by (0.28, -0.6) along U and V (#490). Sprites and
//                                 the flat model show it in the axes of the camera
//   bumpmirror-{cpu,gpu}-chain.lfxp   the strip of bump-* under a Draw Matrix that mirrors X (#511)
//   bumpowner-{cpu,gpu}-chain.lfxp    the strip of bump-*: the engine tests mirror the effect's owner (#511). bump-{cpu,gpu}-{trail,path}: the same strip by another rule. A trail runs up
//   bumpfacing-{cpu,gpu}-chain.lfxp   the same on a strip that turns to the camera
//   normalgiven-*, bumpgiven-{cpu,gpu}-chain.lfxp   normal-* and bump-* whose Render Graph gives the Width Direction the strip has anyway, (0.8, 0, 0.6): the same picture
//   bumpgivenmirror-{cpu,gpu}-chain.lfxp    bumpgiven-* under the mirror of bumpmirror-*: the same picture again
//   normalflip-*, bumpflip-{cpu,gpu}-chain.lfxp    the same with the opposite direction: the strip faces the same way, and its picture is the other way round
//   twist-{cpu,gpu}-chain.lfxp    normal-* on a strip that twists (#501): the Render Graph's Normal is (0.6 y - 0.9, 0, -0.8) at a particle y metres high in the world,
//                                 and between two particles it turns evenly. twistvalues-*: its material also reads a particle value
internal static partial class MaterialParameterFixtures
{
    private static void WriteRibbons(string directory)
    {
        void Save(string name, GraphSnapshot graph) => File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        foreach (var engine in new[] { "cpu", "gpu" })
        {
            var values = ParticleValues();
            Save($"values-{engine}-chain", CopiedMaterialTests.Copied(Linked(RibbonGraph(engine, "TopologyChain", values), values)));
            Save($"values-{engine}-net", NetGraph(engine, values));
            Save($"values-{engine}-trail", Linked(RibbonGraph(engine, "TopologyTrail", values), values));
            Save($"color-{engine}-trail", RibbonGraph(engine, "TopologyTrail", Pixel(37)));
            Save($"tile-{engine}-chain", RibbonGraph(engine, "TopologyChain", Pixel(0), Tile));
            Save($"tilepicture-{engine}-chain", WithPicture(RibbonGraph(engine, "TopologyChain", Pixel(30), Tile)));
            Save($"normal-{engine}-chain", RibbonGraph(engine, "TopologyChain", Normal(false), Turned));
            Save($"bump-{engine}-chain", RibbonGraph(engine, "TopologyChain", Bumped(false), Turned));
            Save($"bumpmirror-{engine}-chain", Mirrored(RibbonGraph(engine, "TopologyChain", Bumped(false), Turned)));
            Save($"bumpowner-{engine}-chain", RibbonGraph(engine, "TopologyChain", Bumped(false), Turned));
            Save($"bumpfacing-{engine}-chain", RibbonGraph(engine, "TopologyChain", Bumped(false)));
            Save($"bump-{engine}-trail", Even(RibbonGraph(engine, "TopologyTrail", Bumped(false), Turned)));
            Save($"bump-{engine}-path", RibbonGraph(engine, "TopologyShortestPath", Bumped(false), Turned));
            Save($"normalgiven-{engine}-chain", Given(RibbonGraph(engine, "TopologyChain", Normal(false), Turned)));
            Save($"bumpgiven-{engine}-chain", Given(RibbonGraph(engine, "TopologyChain", Bumped(false), Turned)));
            Save($"bumpgivenmirror-{engine}-chain", Mirrored(Given(RibbonGraph(engine, "TopologyChain", Bumped(false), Turned))));
            Save($"normalflip-{engine}-chain", Given(RibbonGraph(engine, "TopologyChain", Normal(false), Turned), -1));
            Save($"bumpflip-{engine}-chain", Given(RibbonGraph(engine, "TopologyChain", Bumped(false), Turned), -1));
            Save($"twist-{engine}-chain", Twisted(RibbonGraph(engine, "TopologyChain", Normal(false), Turned)));
            Save($"twistvalues-{engine}-chain", Twisted(RibbonGraph(engine, "TopologyChain", WithAge(Normal(false)), Turned)));
            foreach (var renderer in new[] { "sprite", "model" }) Save($"bump-{engine}-{renderer}", RendererGraph($"{engine}-{renderer}", Bumped(true)));
            Save($"normalcamera-{engine}-chain", RibbonGraph(engine, "TopologyChain", Normal(true), Turned));
        }
        Save("links-direct-net", PointNet());
        Save("long-gpu-chain", Long(RibbonGraph("gpu", "TopologyChain", Pixel(37))));
        Save("tile-direct-ribbon", RibbonGraph("direct", "", Pixel(0), Tile));
    }

    // The material's parameter, linked to a custom attribute of the particles by its name on the Ribbon card.
    internal static GraphSnapshot Linked(GraphSnapshot graph, ProceduralRecipe recipe, string attribute = Custom) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.ChildGraph?.Nodes.Any(item => RibbonRendererSchema.Is(item.Kind)) == true
            ? Changed(node, RibbonRendererSchema.Is, card => Link(recipe, attribute.Contains(':') ? attribute : card.Kind == RibbonRendererSchema.GpuKind
                ? GpuAttribute(new(attribute, LiberaFx.Converter.Gpu.GpuType.Float)) : ParticleAttributeFixtures.Pin(attribute), 0)(card)) : node)]
    };

    private static GraphSnapshot Long(GraphSnapshot graph) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node =>
        {
            if (GpuParticleEditorService.IsGpu(node.Kind))
            {
                var state = GpuParticleEditorService.ReadState(node);
                node = GpuParticleEditorService.WithState(node, state with { Program = state.Program with { Capacity = 4096 } });
                return node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes.Select(item =>
                    ParticleEmission.IsStage(item.Kind) ? ParticleEmission.Create(node.Id, 500, 0) : item)] } };
            }
            if (node.ChildGraph is not { } layer || layer.Nodes.FirstOrDefault(item => item.Kind == TopologyLayer.ChainKind) is not { } chain) return node;
            var pieces = Node("TopologyInterpolate", Parameter("pieces", "int", 64));
            return node with { ChildGraph = layer with
            {
                Nodes = [.. layer.Nodes, pieces],
                Connections = [.. layer.Connections.Select(wire => wire.SourceNodeId == chain.Id ? wire with { SourceNodeId = pieces.Id } : wire), new(chain.Id, pieces.Id, TopologyLayer.DrawPort)]
            } };
        })]
    };

    private static GraphSnapshot WithPicture(GraphSnapshot graph)
    {
        var picture = Node(EngineTextureWiring.Kind, Parameter(EngineTextureWiring.Location, "string", "/Game/LiberaTests/T_Repeat.T_Repeat"));
        var material = graph.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial");
        return graph with { Nodes = [.. graph.Nodes, picture], Connections = [.. graph.Connections, new(picture.Id, material.Id, "texture0", "value")] };
    }

    // #494: the edges by the author's own direction.
    private static GraphSnapshot Given(GraphSnapshot graph, double sign = 1) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.ChildGraph?.Nodes.Any(item => RibbonRendererSchema.Is(item.Kind)) == true
            ? Changed(node, RibbonRendererSchema.Is, card => Constant(card, "widthDirection", Node("FloatX3", Parameter("value", "vector3", new[] { .8 * sign, 0, .6 * sign })))) : node)]
    };

    // The Ribbon card's Normal from the height of each particle.
    private static GraphSnapshot Twisted(GraphSnapshot graph)
    {
        GraphNodeSnapshot Twist(GraphNodeSnapshot card)
        {
            var (particle, lanes) = (Node(RenderGraphSchema.ParticleKind), Node("BreakVector3"));
            var (scaled, x) = (Node("Multiply", Parameter("b", "float", 0.6)), Node("Add", Parameter("b", "float", -0.9)));
            var normal = Node("ComposeVector3", Parameter("z", "float", -0.8));
            card = Constant(card, "normal", normal);
            var inner = card.ChildGraph!;
            inner = inner with { Connections = [.. inner.Connections.Select(wire => wire.SourceNodeId == normal.Id ? wire with { SourcePortId = "value" } : wire)] };
            return card with { ChildGraph = inner with
            {
                Nodes = [.. inner.Nodes, particle, lanes, scaled, x],
                Connections = [.. inner.Connections, new(particle.Id, lanes.Id, "a", "position"), new(lanes.Id, scaled.Id, "a", "y"),
                    new(scaled.Id, x.Id, "a", null), new(x.Id, normal.Id, "x", null)]
            } };
        }
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.ChildGraph?.Nodes.Any(item => RibbonRendererSchema.Is(item.Kind)) == true
            ? Changed(node, RibbonRendererSchema.Is, Twist) : node)] };
    }

    // The material plus a thousandth of the particle's normalized age: nothing to see, but every piece of a CPU strip has vertices of its own.
    private static ProceduralRecipe WithAge(ProceduralRecipe recipe)
    {
        var small = ProceduralResourceSchema.CreatePixel(1, 0);
        new[] { .001f, 0, 0, 0 }.CopyTo(small.Values, 0);
        var next = (uint)recipe.Operations.Length + 1;
        return recipe with
        {
            Operations = [.. recipe.Operations, ProceduralResourceSchema.CreatePixel(33, 0), small, ProceduralResourceSchema.CreatePixel(18, next) with { InputB = next + 1 },
                ProceduralResourceSchema.CreatePixel(17, recipe.OutputRegister) with { InputB = next + 2 }],
            OutputRegister = next + 3
        };
    }

    // A trail as wide and as bright at its end as at its head.
    private static GraphSnapshot Even(GraphSnapshot graph) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.ChildGraph?.Nodes.Any(item => item.Kind == TopologyLayer.TrailKind) == true
            ? Changed(node, kind => kind == TopologyLayer.TrailKind, trail => trail with { Parameters = [.. trail.Parameters!, Parameter("tailWidth", "float", 1.0), Parameter("tailAlpha", "float", 1.0)] })
            : node)]
    };

    // The owner's matrix with X the other way round.
    private static GraphSnapshot Mirrored(GraphSnapshot graph)
    {
        var mirror = Node("Transform", Parameter("scale", "vector3", new[] { -1.0, 1, 1 }));
        var placed = graph.Connections.Single(wire => wire.TargetPortId == "drawMatrix");
        return graph with
        {
            Nodes = [.. graph.Nodes, mirror],
            Connections = [.. graph.Connections.Where(wire => wire != placed), new(placed.SourceNodeId, mirror.Id, "parent", "value"),
                new(mirror.Id, placed.TargetNodeId, "drawMatrix", "value")]
        };
    }

    private static NodeParameterSnapshot[] Tile =>
        [Parameter("uvMode", "enum:864fea49-8719-4c36-a7d1-1f3000000e01", 1), Parameter("repeatLength", "float", 0.25)];

    private static NodeParameterSnapshot[] Turned =>
        [Parameter("cameraFacing", "bool", false), Parameter("up", "vector3", new[] { .6, 0, -.8 })];

    // n x 0.5 + 0.5, and opaque: the constant's alpha does the same to the node's 1.
    private static ProceduralRecipe Normal(bool camera)
    {
        var half = ProceduralResourceSchema.CreatePixel(1, 0);
        Array.Fill(half.Values, .5f, 0, 4);
        return new()
        {
            Operations = [ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.SurfaceNormalKind, 0) with { Mode = camera ? 1 : 0 }, half,
                ProceduralResourceSchema.CreatePixel(18, 1) with { InputB = 2 }, ProceduralResourceSchema.CreatePixel(17, 3) with { InputB = 2 }],
            OutputRegister = 4
        };
    }

    private static ProceduralRecipe Bumped(bool camera)
    {
        var normal = Normal(camera);
        var picture = ProceduralResourceSchema.CreatePixel(1, 0);
        new[] { .64f, .2f, .8747f, 1 }.CopyTo(picture.Values, 0);
        return normal with { Operations = [.. normal.Operations, picture], NormalRegister = (uint)normal.Operations.Length + 1 };
    }

    internal static ProceduralRecipe Pixel(uint kind) => new() { Operations = [ProceduralResourceSchema.CreatePixel(kind, 0)], OutputRegister = 1 };

    internal static GraphSnapshot RibbonGraph(string engine, string rule, ProceduralRecipe recipe, params NodeParameterSnapshot[] settings)
    {
        var owner = Node("OwnerMatrix");
        var material = ProceduralGraph.WithRecipe(Node("ProceduralMaterial"), recipe);
        var nodes = new List<GraphNodeSnapshot> { owner, material };
        var edges = new List<GraphConnectionSnapshot>();
        GraphNodeSnapshot system;
        string pin;
        if (engine == "direct") (system, pin) = DirectRibbon(nodes, edges, settings);
        else
        {
            (system, pin, var layer) = ParticleRibbon(engine == "gpu", Node(rule, rule == "TopologyTrail"
                ? [Parameter("points", "int", 16), Parameter("maxAge", "float", 0.5)]
                : rule == "TopologyShortestPath" ? [Parameter("radius", "float", 1.5), Parameter("maxDistance", "float", 100)] : []), 1, settings);
            nodes.Add(layer);
        }
        nodes.Add(system);
        edges.Add(new(owner.Id, system.Id, "drawMatrix", "value"));
        edges.Add(new(material.Id, system.Id, pin, "value"));
        return new GraphSnapshot(nodes, edges) { AutoDestroyWhenIdle = false };
    }

    // A Direct Draw ribbon from (0, 0, 0) to (1, 0, 0), 0.8 wide; system and its edge from the points go to the caller's lists.
    private static (GraphNodeSnapshot System, string Material) DirectRibbon(List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges,
        params NodeParameterSnapshot[] settings)
    {
        var system = Node("DirectDraw") with { ChildGraph = DirectDrawSchema.CreateRibbonChild("", out var card) };
        system = Changed(system, RibbonRendererSchema.Is, node => node with { Parameters = [Parameter("width", "float", 0.8), .. settings] });
        var line = Node("RibbonPointList");
        nodes.Add(line);
        edges.Add(new(line.Id, system.Id, CpuParticleSchema.PortId(card), null));
        return (system, RendererInputs.OuterPin(system.ChildGraph!, card, RendererInputs.MaterialPort)!);
    }

    // The particles with a white Ribbon card that draws the rule; their Sprite card draws at size zero: nothing.
    private static (GraphNodeSnapshot System, string Material, GraphNodeSnapshot Layer) ParticleRibbon(bool gpu, GraphNodeSnapshot rule, int red,
        params NodeParameterSnapshot[] settings)
    {
        var (system, _, _) = gpu ? Gpu(false, "", red, clock: true) : Cpu(false, "", red, clock: true);
        system = Changed(system, gpu ? GpuRenderGraph.IsRenderer : CpuParticleSchema.IsRenderer,
            node => Constant(node, "size", Node("FloatX2", Parameter("value", "vector2", new double[] { 0, 0 }))));
        system = system with { Parameters = [.. system.Parameters!, Parameter(TopologyLayer.ProducerParameter, "string", "Surface")] };
        var card = White(Node(gpu ? RibbonRendererSchema.GpuKindName : RibbonRendererSchema.CpuKindName,
            [Parameter(TopologyLayer.DrawParameter, "string", "Trails"), Parameter("width", "float", 1.0),
                .. gpu ? new[] { Parameter(RendererBounds.ModeParameterId, "string", RendererBounds.Fixed) } : [], .. settings]));
        var (inputs, wires) = RendererInputs.Create(card);
        system = system with { ChildGraph = system.ChildGraph! with { Nodes = [.. system.ChildGraph.Nodes, card, .. inputs], Connections = [.. system.ChildGraph.Connections, .. wires] } };
        var source = Node("TopologySource", Parameter(TopologyLayer.SourceParameter, "string", "Surface"));
        var output = Node("TopologyOutput", Parameter(TopologyLayer.OutputParameter, "string", "Trails"));
        var layer = GraphNodeDefinition.Find(GraphLayers.TopologyKind)!;
        return (system, RendererInputs.OuterPin(system.ChildGraph, card.Id, RendererInputs.MaterialPort)!,
            new GraphNodeSnapshot(Guid.NewGuid(), layer.Kind, layer.Name, 0, 0, layer.PortType, layer.PortCategory,
                ChildGraph: new GraphSnapshot([source, rule, output], [new(source.Id, rule.Id, TopologyLayer.DrawPort), new(rule.Id, output.Id, TopologyLayer.DrawPort)])));
    }
}
