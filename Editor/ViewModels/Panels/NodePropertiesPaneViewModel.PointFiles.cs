using LiberaFx.Services.PointSets.Files;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Panels;

// #115 Point File: choose the file, read it again, and what the card has from it.
public sealed partial class NodePropertiesPaneViewModel
{
    public bool IsPointFileCard => !IsPinned && _graph.CanReadPointFile(_node);
    public string PointFileStatus => IsPointFileCard && _node is { } node ? _graph.PointFileStatus(node) : string.Empty;

    private IReadOnlyList<PointFileValueRow> _pointFileValues = [];
    /// <summary>The values of the file that can become attributes. The same list as before while nothing in it has changed.</summary>
    public IReadOnlyList<PointFileValueRow> PointFileValues
    {
        get
        {
            PointFileValueRow[] rows = IsPointFileCard && _node is { } node
                ? [.. _graph.PointFileValues(node).Select(item => new PointFileValueRow(this, item.Value.Name, item.Value.Width, item.Attribute, !node.IsLocked))] : [];
            if (!rows.Select(Key).SequenceEqual(_pointFileValues.Select(Key))) _pointFileValues = rows;
            return _pointFileValues;
            static (string, int, string?, bool) Key(PointFileValueRow row) => (row.Value, row.Width, row.Attribute, row.CanEdit);
        }
    }
    public bool HasPointFileValues => PointFileValues.Count > 0;

    /// <summary>Makes a value of the file an attribute (an empty name: the one it starts with), or no longer one (null).</summary>
    public async Task ChoosePointFileValueAsync(PointFileValueRow row, string? attribute)
    {
        if (_node is not { } node) return;
        var graph = _graph;
        try
        {
            var picks = graph.PointFileValues(node).Where(item => item.Attribute is not null && item.Value.Name != row.Value)
                .Select(item => new PointFilePick(item.Attribute!, item.Value.Name)).ToList();
            if (attribute is not null)
                picks.Add(new(attribute.Length > 0 ? attribute : PointFilePick.NameFor(row.Value, row.Width, picks.Select(pick => pick.Name)), row.Value));
            // In the order of the file, so that the same choice is always the same points.
            var order = graph.PointFileValues(node).Select(item => item.Value.Name).ToList();
            var text = PointFilePick.Text(picks.OrderBy(pick => order.IndexOf(pick.Value)));
            _ = PointFilePick.Parse(text);
            await graph.ReadPointFileAsync(node, new PointFileChoice(Values: text));
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException or InvalidOperationException)
        {
            graph.ReportStatus(exception.Message);
            _pointFileValues = []; // the controls go back to what the card has
        }
        RaisePointFileChanged();
    }

    /// <summary>Reads <paramref name="path"/>, or the file that the card names again.</summary>
    public async Task ReadPointFileAsync(string? path = null)
    {
        if (_node is not { } node) return;
        var graph = _graph;
        try
        {
            await graph.ReadPointFileAsync(node, new PointFileChoice(path));
            // Neither format says its axes: the author is the one who knows.
            graph.ReportStatus(LocalizationService.Shared.Get(path is null ? "PointSet.File.ReadAgainDone" : "PointSet.File.CheckAxes"));
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException or InvalidOperationException)
        {
            graph.ReportStatus(exception.Message);
        }
        RaisePointFileChanged();
    }

    private void RaisePointFileChanged()
    {
        OnPropertyChanged(nameof(IsPointFileCard));
        OnPropertyChanged(nameof(PointFileStatus));
        OnPropertyChanged(nameof(PointFileValues));
        OnPropertyChanged(nameof(HasPointFileValues));
    }
}
