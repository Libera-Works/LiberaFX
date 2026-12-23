using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets.Files;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

/// <summary>What an author, or a tool, says about a file; what is null stays as it is on the card.</summary>
public sealed record PointFileChoice(string? Path = null, int? Up = null, int? Front = null, double? MetresPerUnit = null, bool? Mirror = null,
    PointFileOrigin? Origin = null, int? MostPoints = null, string? Values = null);

// #115 Point File (docs/design/point-files.md): the card holds the points of a file. Its settings and its points change together, in one
// undoable edit; when the file cannot be read, nothing changes and the message says why.
public sealed partial class GraphWorkspaceViewModel
{
    public bool CanReadPointFile(GraphNodeViewModel? node) =>
        node is not null && Nodes.Contains(node) && !IsReadOnly && !node.IsLocked && PointFileCard.Is(node.Definition.Kind);

    /// <summary>
    /// Reads the file of a Point File card. A file with another ending than the one before starts with the axes that its format
    /// usually has.
    /// </summary>
    public async Task ReadPointFileAsync(GraphNodeViewModel node, PointFileChoice? choice = null)
    {
        if (!CanReadPointFile(node)) throw new InvalidOperationException(LocalizationService.Shared.Get("PointSet.File.SelectCard"));
        choice ??= new();
        var folder = ProjectFolder();
        var before = node.Parameters;
        var card = PointFileSnapshot(node, before);
        var file = PointFileCard.File(card);
        var next = choice.Path is { } path ? PointFileCard.StoredPath(PointFileCard.FullPath(path, folder), folder) : file;
        if (next.Length == 0) throw new InvalidOperationException(LocalizationService.Shared.Get("PointSet.File.Choose"));
        var settings = PointFileCard.ReadSettings(SameEnding(file, next) ? card : PointFileCard.WithUsualAxes(card, next));
        settings = new(choice.Up ?? settings.Up, choice.Front ?? settings.Front, choice.MetresPerUnit ?? settings.MetresPerUnit, choice.Mirror ?? settings.Mirror,
            choice.Origin ?? settings.Origin, choice.MostPoints ?? settings.MostPoints, choice.Values ?? settings.Values);
        settings.Check();
        var read = await Task.Run(() => PointFileCard.Read(PointFileCard.With(card, next, settings), folder, other: choice.Values is null && file != next));
        // Somebody edited, locked or removed the card while a big file was read.
        if (!CanReadPointFile(node) || !ReferenceEquals(node.Parameters, before))
            throw new InvalidOperationException(LocalizationService.Shared.Get("PointSet.File.Busy"));
        ExecuteEdit(new SetNodeParametersCommand(node, before, [.. read.Parameters!], LocalizationService.Shared.Get("PointSet.File.History")));
    }

    /// <summary>What Node Properties says about the file: its points, and whether it has changed since.</summary>
    public string PointFileStatus(GraphNodeViewModel node)
    {
        var text = LocalizationService.Shared;
        var card = PointFileSnapshot(node, node.Parameters);
        var file = PointFileCard.File(card);
        if (file.Length == 0) return text.Get("PointSet.File.Choose");
        if (PointFileCard.Info(card) is not { } info) return text.Get("PointSet.File.NotRead");
        var lines = new List<string> { text.Get("PointSet.File.Size", info.Size[0], info.Size[1], info.Size[2]) };
        if (info.Points + info.Dropped < info.InFile) lines.Add(text.Get("PointSet.File.Thinned", info.Points, info.InFile));
        if (info.Dropped > 0) lines.Add(text.Get("PointSet.File.Dropped", info.Dropped));
        if (info.Unread.Length > 0) lines.Add(text.Get("PointSet.File.Unread", string.Join(", ", info.Unread)));
        if (info.UnsureFaces > 0) lines.Add(text.Get("PointSet.File.UnsureFaces", info.UnsureFaces));
        string? path = null;
        try { path = PointFileCard.FullPath(file, ProjectFolder()); }
        catch (InvalidDataException) { } // a project that is not saved has no folder to look in
        if (path is null || PointFileCache.Hash(path) is not { } hash) lines.Add(text.Get("PointSet.File.Missing"));
        else if (hash != info.Hash) lines.Add(text.Get("PointSet.File.Changed"));
        return string.Join("\n", lines);
    }

    /// <summary>The values of the file that can become attributes, and the attribute name of each one that is chosen.</summary>
    public IReadOnlyList<(PointFileInfoValue Value, string? Attribute)> PointFileValues(GraphNodeViewModel node)
    {
        var card = PointFileSnapshot(node, node.Parameters);
        if (PointFileCard.Info(card) is not { } info) return [];
        try
        {
            var picks = PointFileCard.ReadSettings(card).Picks;
            return [.. info.Values.Select(value => (value, picks.FirstOrDefault(pick => pick.Value == value.Name)?.Name))];
        }
        catch (InvalidDataException) { return []; }
    }

    // SetParameter: a changed setting takes the points along, so that they always belong together.
    private List<NodeParameterSnapshot> WithPointFile(GraphNodeViewModel node, List<NodeParameterSnapshot> parameters, string changed)
    {
        if (!PointFileCard.Is(node.Definition.Kind) || !PointFileCard.IsSetting(changed)) return parameters;
        var card = PointFileSnapshot(node, parameters);
        var before = PointFileSnapshot(node, node.Parameters);
        var file = PointFileCard.File(card);
        if (changed == PointFileCard.FileParameter && file.Length > 0 && !SameEnding(PointFileCard.File(before), file))
            card = PointFileCard.WithUsualAxes(card, file);
        if (changed is PointFileCard.UpParameter or PointFileCard.FrontParameter) card = PointFileCard.WithTurnedAxis(card, before, changed);
        try { return [.. PointFileCard.Read(card, ProjectFolder(), other: changed == PointFileCard.FileParameter).Parameters!]; }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            throw new InvalidDataException(exception.Message, exception);
        }
    }

    private static GraphNodeSnapshot PointFileSnapshot(GraphNodeViewModel node, IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        new(node.Id, node.Definition.Kind, node.Name, 0, 0, node.Definition.PortType, node.Definition.PortCategory, Parameters: parameters);

    private static bool SameEnding(string before, string after) =>
        before.Length > 0 && Path.GetExtension(before).Equals(Path.GetExtension(after), StringComparison.OrdinalIgnoreCase);
}
