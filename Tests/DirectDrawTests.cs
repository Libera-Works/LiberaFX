using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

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

    public static GraphSnapshot Sample(out GraphNodeSnapshot draw)
    {
        draw = Node(DirectDrawSchema.KindName, 400, 80, CpuParticleSchema.CreateChild(DirectDrawSchema.Kind));
        var matrix = Node("MatrixCompose", 80, 80) with
        {
            Parameters = [new("row3", "vector4", JsonSerializer.SerializeToElement(new double[] { 1, 2, 3, 1 }))]
        };
        return new([matrix, draw], [new(matrix.Id, draw.Id, "drawMatrix", "value")]);
    }

    public static void Run()
    {
        var graph = Sample(out var draw);
        // The node exposes the Draw Matrix and its sprite's Material pin.
        var effective = SpawnableGroupSchema.Effective(GraphNodeDefinition.Find(draw.Kind)!, draw.ChildGraph);
        Require(effective.InputPorts!.Any(port => port.Id == "drawMatrix"), "Direct Draw has a Draw Matrix pin.");
        Require(effective.InputPorts!.Count(port => port.PortType == "Material") == 1, "The sprite card exposes its Material pin.");
        CpuParticleSchema.ValidateContext(graph);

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
        Console.WriteLine("Direct Draw tests passed.");
    }

    private static void Throws(Action action, string message)
    {
        try { action(); }
        catch (InvalidDataException) { return; }
        throw new InvalidOperationException(message);
    }
}
