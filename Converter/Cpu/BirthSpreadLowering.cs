using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>#437 (docs/design/spread-births.md): the Emitter Rates whose totals reach the emission of a system through sums.
/// Their births come at a time within the step; every other birth belongs to one moment.</summary>
internal static class BirthSpreadLowering
{
    private const int MaxRates = 256; // LbCpuParticlePackage.cpp

    internal static IReadOnlyList<Guid> Rates(GraphSnapshot graph, Guid total) =>
        Rates(graph.Nodes.ToDictionary(node => node.Id), graph.Connections.ToLookup(edge => edge.TargetNodeId), total);

    /// <summary>A rate that is added twice is listed twice.</summary>
    internal static IReadOnlyList<Guid> Rates(IReadOnlyDictionary<Guid, GraphNodeSnapshot> nodes,
        ILookup<Guid, GraphConnectionSnapshot> inputs, Guid total)
    {
        var rates = new List<Guid>();
        var path = new HashSet<Guid>();
        void Walk(Guid id)
        {
            if (rates.Count >= MaxRates || !nodes.TryGetValue(id, out var node) || !path.Add(id)) return;
            switch (CpuParticleSchema.Name(node.Kind))
            {
                case "EmitterRate":
                    rates.Add(id);
                    break;
                // A Float is what a group's boundary becomes: it hands on what is wired into it.
                case "Add" or "Float" or "Reroute" or "GroupOutputFloat" or "GroupInputFloat":
                    foreach (var edge in inputs[id]) Walk(edge.SourceNodeId);
                    break;
            }
            path.Remove(id);
        }
        Walk(total);
        return rates;
    }
}
