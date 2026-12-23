using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Graph;

// #416: the Seed of the particle systems that come into the effect.
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>The whole effect, wherever in it this graph is.</summary>
    internal GraphSnapshot DocumentSnapshot() => _document.CreateSnapshot();

    // Before the systems are in the graph. Those with the same number get the same new one: a CPU and a GPU system made to match
    // still match.
    private void WithFreeSeeds(IEnumerable<GraphNodeViewModel> added)
    {
        var systems = added.Where(node => SystemSeedNumbers.IsSystem(node.Definition.Kind)).ToArray();
        if (systems.Length == 0) return;
        var used = SystemSeedNumbers.Used(DocumentSnapshot());
        foreach (var same in systems.ToLookup(node => SystemSeedNumbers.Read(node.Parameters, node.Id, node.Definition.Kind)).OrderBy(same => same.Key))
        {
            var number = SystemSeedNumbers.Free(same.Key, used);
            used.Add(number);
            if (number == same.Key) continue;
            foreach (var node in same) node.SetParametersValue(SystemSeedNumbers.With(node.Parameters, node.Id, node.Definition.Kind, number));
        }
    }
}
