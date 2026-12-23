using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Tests;

// Direct Draw (DirectDrawSchema): renderer cards on one drawn item, lowered to a one-particle CPU Particle.
public static class DirectDrawTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static GraphNodeSnapshot Node(string kind, double x = 0, double y = 0, GraphSnapshot? child = null)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == kind);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, x, y, definition.PortType, definition.PortCategory,
            ChildGraph: child);
    }

    public const string Cube = "/Engine/BasicShapes/Cube.Cube";

    // A Direct Draw with a sprite card, a model card drawing a cube ("model"), or a ribbon card drawing a
    // two-point Ribbon Point List, (0,0,0) to (1,0,0), wired to its Points pin ("ribbon").
    public static GraphSnapshot Sample(out GraphNodeSnapshot draw, string card = "sprite")
    {
        draw = Node(DirectDrawSchema.KindName, 400, 80, CpuParticleSchema.CreateChild(DirectDrawSchema.Kind));
        GraphNodeSnapshot? points = null;
        if (card == "ribbon")
        {
            var ribbon = RenderGraphSchema.WithDefault(Node(RibbonRendererSchema.CpuKindName, 720, 80) with
            {
                Parameters = [new("cameraFacing", "bool", JsonSerializer.SerializeToElement(false))]
            });
            draw = draw with { ChildGraph = new([ribbon], []) };
            points = Node("RibbonPointList", 80, 300);
        }
        if (card == "model")
        {
            // The Model card draws the Engine Model wired to its Model pin.
            draw = draw with { ChildGraph = DirectDrawSchema.CreateModelChild(out var modelPin, out _) };
            var model = Node("EngineModel", 80, 300) with
            {
                Parameters = [new("assetPath", "string", JsonSerializer.SerializeToElement(Cube))]
            };
            var matrixNode = MatrixNode();
            return new([matrixNode, model, draw], [new(matrixNode.Id, draw.Id, "drawMatrix", "value"),
                new(model.Id, draw.Id, modelPin, "value")]);
        }
        var matrix = MatrixNode();
        if (points is null) return new([matrix, draw], [new(matrix.Id, draw.Id, "drawMatrix", "value")]);
        var ribbonCard = draw.ChildGraph!.Nodes.Single(node => RibbonRendererSchema.Is(node.Kind));
        return new([matrix, points, draw], [new(matrix.Id, draw.Id, "drawMatrix", "value"),
            new(points.Id, draw.Id, CpuParticleSchema.PortId(ribbonCard.Id), null)]);
    }

    private static GraphNodeSnapshot MatrixNode() => Node("MatrixCompose", 80, 80) with
        {
            // Translation (1, 2, 3) in each row's w: the Draw Matrix maps column vectors.
            Parameters = [new("row0", "vector4", JsonSerializer.SerializeToElement(new double[] { 1, 0, 0, 1 })),
                new("row1", "vector4", JsonSerializer.SerializeToElement(new double[] { 0, 1, 0, 2 })),
                new("row2", "vector4", JsonSerializer.SerializeToElement(new double[] { 0, 0, 1, 3 }))]
        };

    public static void Run()
    {
        var graph = Sample(out var draw);
        // The node exposes the Draw Matrix and its sprite's Material pin.
        var effective = SpawnableGroupSchema.Effective(GraphNodeDefinition.Find(draw.Kind)!, draw.ChildGraph);
        Require(effective.InputPorts!.Any(port => port.Id == "drawMatrix"), "Direct Draw has a Draw Matrix pin.");
        Require(effective.InputPorts!.Count(port => port.PortType == "Material") == 1, "The sprite card exposes its Material pin.");
        CpuParticleSchema.ValidateContext(graph);
        // Its cards are named "Direct ... Renderer" though they are the CPU particle renderers inside.
        Require(draw.ChildGraph!.Nodes.Any(node => node.Name == "Direct Sprite Renderer") &&
            DirectDrawSchema.Card(GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleModelDraw").Kind)?.Name == "Direct Model Renderer" &&
            DirectDrawSchema.Card(RibbonRendererSchema.CpuKind)?.Name == "Direct Ribbon Renderer" &&
            GraphNodeDefinition.Find(RibbonRendererSchema.CpuKind)!.Card(RendererCardContext.CpuParticle)?.Name == "CPU Ribbon Renderer",
            "Renderer definitions name their cards for each place.");
        // A new CPU Particle's default renderer carries its card name, not the definition name.
        Require(CpuParticleSchema.CreateChild(GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticle").Kind)
                .Nodes.Any(node => node.Name == "CPU Sprite Renderer"),
            "A new CPU Particle names its default sprite renderer by its card.");

        // Lowering keeps the id and the renderers and adds one particle that never moves.
        var lowered = DirectDrawSchema.Lower(graph);
        var particle = lowered.Nodes.Single(node => node.Id == draw.Id);
        Require(CpuParticleSchema.IsContainer(particle.Kind), "Direct Draw lowers to a CPU Particle.");
        Require(ParticleEmission.TryStaticDefaults(particle.ChildGraph, out var rate, out var burst) && rate == 0 && burst == 1,
            "One particle is born at the start and none after.");
        CpuParticleSchema.ValidateContext(lowered);
        var draws = CpuParticleCompilation.Draws(lowered, null);
        Require(draws.Length == 1, "The sprite renderer becomes one CPU draw.");
        var json = JsonSerializer.Serialize(draws[0]);
        Require(json.Contains("\"drawMatrixRowNodeIds\":[", StringComparison.Ordinal), "The draw follows the Draw Matrix: " + json);

        // The whole effect packages.
        var package = SpawnableGroupPackage.Compile(graph);
        var render = Encoding.UTF8.GetString(package.RootRenderConfiguration);
        Require(render.Contains(draw.Id.ToString("D"), StringComparison.OrdinalIgnoreCase), "The package draws the Direct Draw.");

        // Only renderers and Material inputs belong inside; it is not placed inside a particle.
        var bad = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == draw.Id
                ? node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, Node("CpuParticleSpawn", child: CpuParticleSchema.CreateChild(new("CpuParticleSpawn")))] } }
                : node).ToArray()
        };
        Throws(() => CpuParticleSchema.ValidateContext(bad), "A stage inside Direct Draw is rejected.");

        // A model card: the model description of a model draw, placed by its Render Graph.
        var modelGraph = Sample(out var modelDraw, "model");
        var modelRender = System.Text.Json.Nodes.JsonNode.Parse(SpawnableGroupPackage.Compile(modelGraph).RootRenderConfiguration)!;
        var cpu = modelRender["cpuParticles"]!.AsArray().Single()!;
        Require((int)modelRender["cpuParticleVersion"]! == 1 && (string)cpu["kind"]! == "model" &&
            (string)cpu["model"]!["assetPath"]! == Cube && (string)cpu["model"]!["kind"]! == "model" &&
            cpu["drawMatrixRowNodeIds"]!.AsArray().Count == 4 && ((string)cpu["renderGraph"]!).Length > 0,
            "The model card packages its model and Render Graph: " + modelRender.ToJsonString());
        Require((string)cpu["systemNodeId"]! == modelDraw.Id.ToString("D"), "The model draws the Direct Draw's particle.");

        // A ribbon card: a Points pin on the node; lowered to a Ribbon renderer with the Draw Matrix and a Render Graph.
        var ribbonGraph = Sample(out var ribbonDraw, "ribbon");
        var ribbonCard = ribbonDraw.ChildGraph!.Nodes.Single(node => RibbonRendererSchema.Is(node.Kind));
        var ribbonEffective = SpawnableGroupSchema.Effective(GraphNodeDefinition.Find(ribbonDraw.Kind)!, ribbonDraw.ChildGraph);
        Require(ribbonEffective.InputPorts!.Any(port => port.Id == CpuParticleSchema.PortId(ribbonCard.Id) && port.PortType == "RibbonPoints"),
            "The ribbon card exposes a Points pin.");
        CpuParticleSchema.ValidateContext(ribbonGraph);
        var ribbonLowered = DirectDrawSchema.Lower(ribbonGraph);
        Require(ribbonLowered.Nodes.All(node => node.Id != ribbonDraw.Id) && ribbonLowered.Nodes.Any(node => node.Id == ribbonCard.Id) &&
            ribbonLowered.Connections.Count(edge => edge.TargetNodeId == ribbonCard.Id) == 2,
            "A ribbon-only Direct Draw becomes a Ribbon renderer with its points and Draw Matrix.");
        var ribbonRender = System.Text.Json.Nodes.JsonNode.Parse(SpawnableGroupPackage.Compile(ribbonGraph).RootRenderConfiguration)!;
        var ribbonNode = ribbonRender["cpuParticles"]!.AsArray().Single(node => (string)node!["kind"]! == "ribbon")!;
        Require(((string)ribbonNode["renderGraph"]!).Length > 0 && ribbonNode["drawMatrixRowNodeIds"]!.AsArray().Count == 4,
            "The ribbon packages its Render Graph and Draw Matrix rows: " + ribbonNode.ToJsonString());
        // The editor adds a Ribbon card inside a Direct Draw (the Add Renderer menu creates the node in its graph).
        var editor = new LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel(new LiberaFx.Models.Commands.UndoRedoManager());
        var direct = editor.CreateNode(DirectDrawSchema.Kind);
        var inside = editor.OpenInlineGraph(direct);
        var added = inside.CreateNode(RibbonRendererSchema.CpuKind);
        Require(inside.Nodes.Contains(added) && RenderGraphSchema.IsRenderer(added.Definition.Kind),
            "A Ribbon card can be added inside a Direct Draw.");
        DirectDrawLifecycleTests.Run();
        DirectDrawShrinkTests.Run();
        Console.WriteLine("Direct Draw tests passed.");
    }

    private static void Throws(Action action, string message)
    {
        try { action(); }
        catch (InvalidDataException) { return; }
        throw new InvalidOperationException(message);
    }
}
