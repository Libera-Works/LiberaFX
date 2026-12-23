using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets.Files;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #115: the work on point files that takes a while. It runs in the background, one file after the other, and the card says so meanwhile.
public sealed partial class GraphWorkspaceViewModel
{
    private readonly SemaphoreSlim _pointFileTurn = new(1);
    private readonly List<Guid> _readingPointFiles = [];
    // What each card with "Read when it is saved" has looked at: the file as it was at the last look, and as it was when it was last read.
    private readonly Dictionary<Guid, (object? Seen, object? Read)> _savedPointFiles = [];

    /// <summary>A card began or ended to read its file, or the state of a big file is known now.</summary>
    public event Action? PointFileReadingChanged;

    public bool IsReadingPointFile(GraphNodeViewModel node) => _readingPointFiles.Contains(node.Id);

    /// <summary>Whether a change of this parameter reads a file, so that it belongs into <see cref="SetPointFileSettingAsync"/>.</summary>
    public bool IsPointFileSetting(GraphNodeViewModel node, string parameter) => PointFileCard.Is(node.Definition.Kind) && PointFileCard.IsSetting(parameter);

    /// <summary>Changes a setting of a Point File card and reads its file with it, as one undoable edit.</summary>
    public Task SetPointFileSettingAsync(GraphNodeViewModel node, string parameter, JsonElement value)
    {
        if (!CanReadPointFile(node) || node.IsParameterLocked(parameter)) throw new InvalidOperationException(LocalizationService.Shared.Get("PointSet.File.SelectCard"));
        var type = node.Definition.Parameters.Single(item => item.Id == parameter).Type;
        return ReadIntoCardAsync(node, (card, folder) =>
        {
            var parameters = card.Parameters?.ToList() ?? [];
            var index = parameters.FindIndex(item => item.Id == parameter);
            if (index < 0) parameters.Add(new(parameter, type, value.Clone()));
            else parameters[index] = parameters[index] with { Value = value.Clone() };
            card = PointFileChanged(node, parameters, parameter, folder);
            PointFileCard.ReadSettings(card);
            return (card, parameter == PointFileCard.FileParameter);
        });
    }

    // One card after the other, each from what the card is when its turn comes: two quick changes are both kept.
    private async Task ReadIntoCardAsync(GraphNodeViewModel node, Func<GraphNodeSnapshot, string?, (GraphNodeSnapshot Card, bool Other)> change)
    {
        _readingPointFiles.Add(node.Id);
        PointFileReadingChanged?.Invoke();
        try
        {
            await _pointFileTurn.WaitAsync();
            try
            {
                if (!CanReadPointFile(node)) throw new InvalidOperationException(LocalizationService.Shared.Get("PointSet.File.Busy"));
                var folder = ProjectFolder();
                var before = node.Parameters;
                var (card, other) = change(PointFileSnapshot(node, before), folder);
                var read = await Task.Run(() => PointFileCard.Read(card, folder, other));
                // Somebody edited, locked or removed the card while a big file was read.
                if (!CanReadPointFile(node) || !ReferenceEquals(node.Parameters, before))
                    throw new InvalidOperationException(LocalizationService.Shared.Get("PointSet.File.Busy"));
                ExecuteEdit(new SetNodeParametersCommand(node, before, [.. read.Parameters!], LocalizationService.Shared.Get("PointSet.File.History")));
            }
            finally { _pointFileTurn.Release(); }
        }
        finally
        {
            _readingPointFiles.Remove(node.Id);
            PointFileReadingChanged?.Invoke();
        }
    }

    /// <summary>The folder from which the cards keep their files, or null while the project is not saved.</summary>
    public string? PointFileFolder => ProjectFolder();

    /// <summary>The file of a card and its settings; no settings when the card's are not valid.</summary>
    public (string File, PointFileSettings? Settings) PointFileOf(GraphNodeViewModel node)
    {
        var card = PointFileSnapshot(node, node.Parameters);
        try { return (PointFileCard.File(card), PointFileCard.ReadSettings(card)); }
        catch (InvalidDataException) { return (PointFileCard.File(card), null); }
    }

    /// <summary>
    /// A card and a Point Set Output for each file, as one undoable edit. A file that cannot be read is left out; the answer says why,
    /// file by file.
    /// </summary>
    public async Task<IReadOnlyList<string>> AddPointFilesAsync(IReadOnlyList<(string Path, PointFileSettings Settings)> files, double x, double y)
    {
        if (!IsAttributeLayer || IsReadOnly) throw new InvalidOperationException(LocalizationService.Shared.Get("PointSet.File.OpenAttributes"));
        var folder = ProjectFolder();
        var source = GraphNodeDefinition.Find(new(PointFileCard.NodeKind))!;
        var target = GraphNodeDefinition.Find(new(LiberaFx.Converter.Cpu.PointSetTable.OutputKind))!;
        var faults = new List<string>();
        List<GraphNodeSnapshot> nodes = [];
        List<GraphConnectionSnapshot> wires = [];
        var names = new List<string>();
        await _pointFileTurn.WaitAsync();
        try
        {
            foreach (var (path, settings) in files)
            {
                var name = Path.GetFileNameWithoutExtension(path);
                var card = new GraphNodeSnapshot(Guid.NewGuid(), source.Kind, name, 0, nodes.Count * 80, source.PortType, source.PortCategory);
                try { card = await Task.Run(() => PointFileCard.Read(PointFileCard.With(card, PointFileCard.StoredPath(path, folder), settings), folder, other: true)); }
                catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException)
                {
                    faults.Add(Path.GetFileName(path) + ": " + exception.Message);
                    continue;
                }
                var set = ShapeCards.FreeName(name.Replace('#', '_'), [.. PointSetNames(), .. names]); // # numbers the sets of one card
                names.Add(set);
                var output = new GraphNodeSnapshot(Guid.NewGuid(), target.Kind, set, 260, card.Y, target.PortType, target.PortCategory,
                    Parameters: [new("name", "string", JsonSerializer.SerializeToElement(set))]);
                nodes.AddRange([card, output]);
                wires.Add(new(card.Id, output.Id, "model", "points"));
            }
        }
        finally { _pointFileTurn.Release(); }
        if (nodes.Count > 0)
        {
            if (!IsAttributeLayer || IsReadOnly) throw new InvalidOperationException(LocalizationService.Shared.Get("PointSet.File.OpenAttributes"));
            PasteSnapshot(new([.. nodes], [.. wires]), x, y);
        }
        return faults;
    }

    /// <summary>
    /// Reads the files again that a tool has saved, for the cards of this graph that ask for it. Called once in a while. A file counts when
    /// two looks in a row find it the same, so that nobody reads half of it. A file that cannot be read is reported once.
    /// </summary>
    public async Task ReadSavedPointFilesAsync()
    {
        var folder = ProjectFolder();
        foreach (var node in Nodes.Where(node => CanReadPointFile(node) && !IsReadingPointFile(node)).ToArray())
        {
            var card = PointFileSnapshot(node, node.Parameters);
            if (!PointFileCard.ReadsOnSave(card) || PointFileCard.File(card) is not { Length: > 0 } file || PointFileCard.Info(card) is not { } info) { _savedPointFiles.Remove(node.Id); continue; }
            string path;
            try { path = PointFileCard.FullPath(file, folder); }
            catch (InvalidDataException) { continue; } // a project that is not saved has no folder to look in
            var written = await Task.Run(() => PointFileCache.Written(path));
            var (seen, read) = _savedPointFiles.GetValueOrDefault(node.Id);
            _savedPointFiles[node.Id] = (written, read);
            if (written is null || !written.Equals(seen) || written.Equals(read)) continue;
            _savedPointFiles[node.Id] = (written, written);
            if (await Task.Run(() => PointFileCache.Hash(path)) == info.Hash || !Nodes.Contains(node)) continue;
            try
            {
                await ReadPointFileAsync(node);
                ReportStatus(LocalizationService.Shared.Get("PointSet.File.ReadSaved", Path.GetFileName(path)));
            }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException or InvalidOperationException)
            {
                ReportStatus(Path.GetFileName(path) + ": " + exception.Message);
            }
        }
    }
}
