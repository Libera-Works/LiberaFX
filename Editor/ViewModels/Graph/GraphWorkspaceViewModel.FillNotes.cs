using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets;
using LiberaFx.ViewModels.Procedural;

namespace LiberaFx.ViewModels.Graph;

// #651: what the cards of this level say about their Fills. Core fills the lines to know it, so it is asked in the background.
public sealed partial class GraphWorkspaceViewModel
{
    private LatestWork<(GraphSnapshot Document, SurfaceFillNotes.Request[] Fills), (Guid Card, string Note)[]>? _fillWork;
    private (Guid NodeId, string Note)[] _fillNotes = [];
    private bool _hasFills;

    /// <summary>Done when no Fill is looked at. For tests.</summary>
    internal Task FillNotesChecked { get; private set; } = Task.CompletedTask;

    private void QueueFillNotes(GraphSnapshot level)
    {
        var fills = SurfaceFillNotes.In(level);
        _hasFills = fills.Length > 0;
        if (!_hasFills && _fillNotes.Length == 0 || GraphAt(_document._rootSnapshot, _graphPath) is null) return;
        _fillWork ??= new(request => SurfaceFillNotes.Of(request.Document, request.Fills), (_, found) =>
        {
            if (found.SequenceEqual(_fillNotes)) return;
            _fillNotes = found;
            RefreshTypeDiagnostics();
        });
        FillNotesChecked = _fillWork.Ask((ReplaceGraph(_document._rootSnapshot, _graphPath, 0, level), fills));
    }
}
