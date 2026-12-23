using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>#359: CPU particles with custom attributes, for the tests that build graphs by hand.</summary>
internal static class ParticleAttributeFixtures
{
    /// <summary>The particle with these attributes; its stage cards get the pins, and wires that already name them stay.</summary>
    internal static GraphNodeSnapshot With(GraphNodeSnapshot particle, params (string Name, string Type)[] attributes)
    {
        ParticleAttribute[] list = [.. attributes.Select(item => new ParticleAttribute(item.Name, item.Type))];
        return ParticleAttributeSchema.Synchronize(particle with { ChildGraph = Pins(particle.ChildGraph!) }, list);

        GraphSnapshot Pins(GraphSnapshot graph) => graph with { Nodes = [.. graph.Nodes.Select(node =>
            ParticleAttributeSchema.IsStageCard(node.Kind) ? node with { Parameters = ParticleAttributeSchema.WithList(node.Parameters, list) } :
            node.ChildGraph is { } child ? node with { ChildGraph = Pins(child) } : node)] };
    }

    /// <summary>The graph with these attributes on every CPU particle at its top level.</summary>
    internal static GraphSnapshot With(GraphSnapshot graph, params (string Name, string Type)[] attributes) =>
        graph with { Nodes = [.. graph.Nodes.Select(node => CpuParticleSchema.IsContainer(node.Kind) ? With(node, attributes) : node)] };

    /// <summary>"Value 0", "Value 1", ...: so many Floats.</summary>
    internal static (string Name, string Type)[] Floats(int count) => [.. Enumerable.Range(0, count).Select(slot => ($"Value {slot}", "Float"))];

    internal static string Pin(string name) => ParticleAttributeSchema.PinId(name);
}
