using System.Globalization;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    private GraphSnapshot? _textCapacityAttributes;
    private bool _hasTextCapacityProblems;

    // #504: Text point count > Capacity when particles are placed one per point on the Text. The Text card lives in the
    // Attribute Graph above/beside the open level, so the whole document is read only when particles and Text both exist.
    private IEnumerable<GraphProblemViewModel> TextCapacityProblems(GraphSnapshot level, IReadOnlyDictionary<Guid, GraphNodeViewModel> nodes)
    {
        _hasTextCapacityProblems = false;
        if (GraphAt(_document._rootSnapshot, _graphPath) is null) yield break;
        var root = ReplaceGraph(_document._rootSnapshot, _graphPath, 0, level);
        _textCapacityAttributes = GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph;
        if (!TextCapacityHints.HasParticles(level) || !TextCapacityHints.HasCountedPoints(root)) yield break;
        foreach (var found in TextCapacityHints.Of(root))
        {
            if (found.Path.Count <= _graphPath.Count || !found.Path.Take(_graphPath.Count).SequenceEqual(_graphPath) ||
                nodes.GetValueOrDefault(found.Path[_graphPath.Count]) is not { } shown) continue;
            _hasTextCapacityProblems = true;
            var text = LocalizationService.Shared.Get(TextCapacityHints.TextKey, found.Particle, found.PointSet,
                found.PointCount.ToString(CultureInfo.InvariantCulture), found.Capacity.ToString(CultureInfo.InvariantCulture));
            yield return new(shown, text, found.Path.Count > _graphPath.Count + 1
                ? () => _document.NavigateToNode([.. found.Path.Take(found.Path.Count - 1)], found.Path[^1]) : null);
        }
    }

    private bool TextCapacityNeedsRefresh() =>
        _hasTextCapacityProblems ||
        !ReferenceEquals(GraphLayers.Find(_rootSnapshot, GraphLayer.Attribute)?.ChildGraph, _textCapacityAttributes);
}
