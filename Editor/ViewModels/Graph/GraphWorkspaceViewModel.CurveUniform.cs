using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    // #552: Curve uniform in the Spawn of particles with a rate, on the particle, on its Spawn stage and on the Point Set Sample itself. The rate is
    // above a stage that is open, so the whole effect is read, but only when the pick is somewhere here.
    private IEnumerable<GraphProblemViewModel> CurveUniformProblems(GraphSnapshot level, IReadOnlyDictionary<Guid, GraphNodeViewModel> nodes)
    {
        if (!CurveUniformHints.Has(level) || GraphAt(_document._rootSnapshot, _graphPath) is null) yield break;
        var root = ReplaceGraph(_document._rootSnapshot, _graphPath, 0, level);
        foreach (var found in CurveUniformHints.Of(root))
        {
            if (found.Path.Count <= _graphPath.Count || !found.Path.Take(_graphPath.Count).SequenceEqual(_graphPath) ||
                nodes.GetValueOrDefault(found.Path[_graphPath.Count]) is not { } shown) continue;
            var text = LocalizationService.Shared.Get(CurveUniformHints.TextKey, found.Sample, found.Particle);
            yield return new(shown, text, found.Path.Count > _graphPath.Count + 1
                ? () => _document.NavigateToNode([.. found.Path.Take(found.Path.Count - 1)], found.Path[^1]) : null);
        }
    }
}
