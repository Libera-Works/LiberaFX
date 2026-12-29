using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

/// <summary>#225, #507: the points of a GPU ribbon carry the particle's attributes by name, for its material and its Render Graph.</summary>
internal static class GpuRibbonValuesTests
{
    internal static void Run()
    {
        // The attributes of RenderParticleCustomTests: Glow (Float), Heat (Float3), Hot (Bool), Count (Int), Spare (Float2, nothing writes it).
        var program = RenderParticleCustomTests.State().Program;
        var words = ParticleAbi.ComputeExtendedLayout(GpuStoredAttributes.Of(program)).Offsets;
        GpuPointValue Word(string name, int component = 0, GpuType type = GpuType.Float) =>
            new((int)GpuParticleLayout.NamedSlot + words[name].FloatOffset + component, (int)type);
        var unwritten = new GpuPointValue(GpuRibbonValues.NotStored, (int)GpuType.Float);

        // A material without links finds the attributes by its parameters' names, whole numbers and bools too.
        var card = Card();
        var material = Material(("Heat", 3), ("Count", 1), ("Hot", 1), ("Spare", 2));
        var values = GpuRibbonValues.Of(card, material, program);
        Require(values.Lanes.SequenceEqual([Word("Heat"), Word("Heat", 1), Word("Heat", 2), Word("Count", 0, GpuType.Int), Word("Hot", 0, GpuType.Bool), unwritten, unwritten]),
            "each number has a lane with its place and its type: " + string.Join(' ', values.Lanes));
        Require(values.Rows == 3 && values.MaterialSlots.Count == 7, "four lanes to a row, behind the standard row");
        Require(GpuRibbonValues.Of(card, null, program) is { Rows: 0, Lanes.Count: 0 }, "without a reader the points carry nothing");
        Refused(() => GpuRibbonValues.Of(card, Material(("Gone", 1)), program), "no attribute of that name");
        Refused(() => GpuRibbonValues.Of(card, Material(("Heat", 1)), program), "'Heat' with 3 values");

        // The Render Graph's lanes stand behind the material's; one that both read is there once.
        var plain = GpuRenderGraph.CompileRibbon(card).Base64;
        foreach (var (name, type, added) in new[] { ("Glow", GpuType.Float, new[] { Word("Glow") }), ("Heat", GpuType.Float3, []), ("Hot", GpuType.Bool, []), ("Spare", GpuType.Float2, []) })
        {
            values = GpuRibbonValues.Of(card, material, program);
            var before = values.Lanes.Count;
            var compiled = GpuRenderGraph.CompileRibbon(Reading(card, name, type), values).Base64;
            Require(values.Lanes.Skip(before).SequenceEqual(added), $"{name}: the lanes of the Render Graph are {string.Join(' ', values.Lanes.Skip(before))}");
            Require(compiled != plain, $"{name}: the ribbon's Render Graph reads it");
        }
        Refused(() => GpuRenderGraph.CompileRibbon(Reading(card, "Gone", GpuType.Float), GpuRibbonValues.Of(card, null, program)), "does not have");

        // At most 16 numbers together.
        List<AttributeDeclaration> many = [.. program.Attributes, .. Enumerable.Range(0, 5).Select(index => new AttributeDeclaration("Wide" + index, GpuType.Float4) { Key = Guid.NewGuid() })];
        var wide = program with { Attributes = many, Kernels = [GpuDsl.Compile("@Lifetime = 2; " + string.Concat(Enumerable.Range(0, 5).Select(index => $"@Wide{index} = float4(1, 2, 3, 4); ")),
            "spawn", KernelStage.Spawn, options: new DslLoweringOptions { AttributeDeclarations = many }), program.Kernels[1]] };
        Require(GpuRibbonValues.Of(card, Material([.. Enumerable.Range(0, 4).Select(index => ("Wide" + index, 4))]), wide).Rows == 5, "16 numbers are four rows of lanes");
        Refused(() => GpuRibbonValues.Of(card, Material([.. Enumerable.Range(0, 5).Select(index => ("Wide" + index, 4))]), wide), "at most 16 numbers");

        // The package: the draw names the lanes, in the order of the pixel program's channels.
        var trail = Topology(new NodeParameterSnapshot("points", "int", JsonSerializer.SerializeToElement(16)));
        var graph = TopologyLayerTests.GpuParticles(trail, of: new GraphSnapshot([RenderParticleCustomTests.Gpu()], []));
        Require(!Draw(graph).TryGetProperty("pointValues", out _), "a ribbon that reads no attribute has no point values");
        var read = Draw(graph with { Nodes = [.. graph.Nodes.Select(node => !TopologyLayer.IsGpuParticleProducer(node.Kind) ? node : node with { ChildGraph = node.ChildGraph! with
            { Nodes = [.. node.ChildGraph.Nodes.Select(item => item.Kind == RibbonRendererSchema.GpuKind ? Reading(item, "Heat", GpuType.Float3) : item)] } })] });
        Require(Lanes(read).SequenceEqual([Word("Heat"), Word("Heat", 1), Word("Heat", 2)]), "the draw has the lanes of the Render Graph: " + read);
        var painted = TopologyLayerTests.WithGpuRibbonMaterial(graph, ProceduralGraph.WithRecipe(Node("ProceduralMaterial"), Material(("Count", 1), ("Glow", 1))));
        Require(Lanes(Draw(painted)).SequenceEqual([Word("Count", 0, GpuType.Int), Word("Glow")]), "the draw has the lanes of the material: " + Draw(painted));
        Console.WriteLine("GPU ribbon values by name passed.");
    }

    private static JsonElement Draw(GraphSnapshot graph) => TopologyLayerTests.GpuTopologyDraws(graph, out _).EnumerateArray().Single();

    private static IEnumerable<GpuPointValue> Lanes(JsonElement draw) => draw.GetProperty("pointValues").EnumerateArray()
        .Select(item => new GpuPointValue(item.GetProperty("slot").GetInt32(), item.GetProperty("type").GetInt32()));

    private static GraphNodeSnapshot Topology(params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.Find(TopologyLayer.TrailKind)!;
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters: parameters);
    }

    private static GraphNodeSnapshot Node(string type)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == type);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory);
    }

    private static GraphNodeSnapshot Card()
    {
        var card = Node(RibbonRendererSchema.GpuKindName);
        return card with { ChildGraph = RibbonRendererCompiler.DefaultRenderGraph(card) };
    }

    // The sum of the parameters: every one of them reaches the pixel.
    private static ProceduralRecipe Material(params (string Name, int Width)[] parameters)
    {
        var operations = parameters.Select(item => ProceduralResourceSchema.CreatePixel(38, 0) with { ParameterName = item.Name, ParameterWidth = item.Width }).ToList();
        for (var index = 1u; index < parameters.Length; ++index)
            operations.Add(ProceduralResourceSchema.CreatePixel(17, index == 1 ? 1 : (uint)operations.Count) with { InputB = index + 1 });
        return new() { Operations = [.. operations], OutputRegister = (uint)operations.Count };
    }

    // The card with Render Particle Custom on its width; of a vector the X.
    private static GraphNodeSnapshot Reading(GraphNodeSnapshot card, string name, GpuType type)
    {
        var graph = card.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var read = Node(GraphNodeDefinition.All.Single(item => item.TypeName == RenderGraphSchema.ParticleCustomKind).TypeName) with { Parameters = RenderParticleCustomSchema.Choose(null, name, type) };
        var size = Node("ScalarToVector2");
        var lane = type switch { GpuType.Float3 => Node("BreakVector3"), GpuType.Float2 => Node("BreakVector2"), _ => null };
        GraphConnectionSnapshot[] wires = lane is null ? [new(read.Id, size.Id, "a", "value")]
            : [new(read.Id, lane.Id, "a", "value"), new(lane.Id, size.Id, "a", "x")];
        return card with { ChildGraph = graph with
        {
            Nodes = [.. graph.Nodes, read, size, .. lane is null ? Array.Empty<GraphNodeSnapshot>() : [lane]],
            Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "size"), .. wires, new(size.Id, output.Id, "size", null)]
        } };
    }

    private static void Refused(Action action, string part)
    {
        try { action(); }
        catch (InvalidDataException error)
        {
            Require(error.Message.Contains(part, StringComparison.Ordinal), $"the refusal says '{part}': {error.Message}");
            return;
        }
        throw new InvalidOperationException($"it must be refused ({part})");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
