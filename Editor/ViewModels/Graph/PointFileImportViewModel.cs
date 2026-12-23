using CommunityToolkit.Mvvm.ComponentModel;
using LiberaFx.Services.PointSets.Files;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

/// <summary>
/// The questions about files before they are read into an effect (#115): which way is up and front, how long is one unit. The same ones for
/// a chosen and for a dropped file. Files of one format share one answer, FBX files when they say the same; each can be looked at.
/// </summary>
public sealed partial class PointFileImportViewModel : ObservableObject
{
    private readonly Dictionary<string, PointFileSettings> _answers = new(StringComparer.Ordinal);
    private readonly Dictionary<string, string> _formats = new(StringComparer.Ordinal);
    private readonly string? _folder;
    private int _index, _reads;

    /// <param name="folder">The folder of the saved project, or null.</param>
    /// <param name="start">What a card already says; it counts for files of the format of <paramref name="startFile"/>.</param>
    public PointFileImportViewModel(IEnumerable<string> paths, string? folder, PointFileSettings? start = null, string? startFile = null)
    {
        _folder = folder;
        Files = [.. paths.Where(PointFiles.Supports).Distinct(StringComparer.Ordinal)];
        if (Files.Count == 0) throw new InvalidDataException(LocalizationService.Shared.Get("PointSet.File.Choose"));
        foreach (var file in Files) _answers.TryAdd(Format(file), PointFileSettings.Start(file, file));
        if (start is null || startFile is not { Length: > 0 }) return;
        try { startFile = PointFileCard.FullPath(startFile, folder); }
        catch (InvalidDataException) { } // its ending still tells the format
        if (_answers.ContainsKey(Format(startFile))) _answers[Format(startFile)] = start;
    }

    public IReadOnlyList<string> Files { get; }
    public string File => Files[_index];
    public string FileName => Path.GetFileName(File);

    /// <summary>The file that is shown.</summary>
    public int Index
    {
        get => _index;
        set
        {
            if (value < 0 || value >= Files.Count || value == _index) return;
            _index = value;
            Changed();
        }
    }

    // glTF has two endings and one answer. FBX files that say different axes or units are asked about apart.
    private string Format(string path)
    {
        if (_formats.TryGetValue(path, out var format)) return format;
        format = Path.GetExtension(path).ToLowerInvariant() is var ending && ending is ".glb" ? ".gltf" : ending;
        return _formats[path] = PointFiles.IsFbx(path) ? ending + " " + PointFileSettings.Start(path, path).Describe() : format;
    }

    public PointFileSettings Settings
    {
        get => _answers[Format(File)];
        set
        {
            if (value == Settings) return;
            _answers[Format(File)] = value;
            Changed();
        }
    }

    public bool SaysAxes => PointFiles.SaysAxes(File);
    /// <summary>How many files the answer on the screen is for.</summary>
    public int SameFormat => Files.Count(file => Format(file) == Format(File));

    /// <summary>The files outside the project's folder: they are kept by their full path, unless they are copied.</summary>
    public IReadOnlyList<string> Outside => [.. Files.Where(file => PointFileCopy.IsOutside(file, _folder))];
    [ObservableProperty] private bool _copyIntoProject;

    /// <summary>The points of the shown file with the answers so far; null while they are read, or when they cannot be.</summary>
    public PointFileResult? Result { get; private set; }
    public string? Error { get; private set; }
    public bool IsReading { get; private set; }

    /// <summary>What stands under the picture.</summary>
    public string Summary
    {
        get
        {
            var text = LocalizationService.Shared;
            if (IsReading) return text.Get("PointSet.File.Reading");
            if (Error is not null) return Error;
            if (Result is not { } result) return "";
            var lines = new List<string>
            {
                text.Get("PointSet.File.Size", result.Size[0], result.Size[1], result.Size[2]),
                result.Triangles > 0 ? text.Get("Layers.Card.PointsAndTriangles", result.Points, result.Triangles)
                    : result.Lines > 0 ? text.Get("Layers.Card.PointsAndLines", result.Points, result.Lines) : text.Get("Layers.PointSetItemPoints", result.Points)
            };
            if (result.Points + result.Dropped < result.InFile) lines.Add(text.Get("PointSet.File.Thinned", result.Points, result.InFile));
            if (result.UnsureFaces > 0) lines.Add(text.Get("PointSet.File.UnsureFaces", result.UnsureFaces));
            if (result.Moves) lines.Add(text.Get("PointSet.File.Moves"));
            if (result.Values.Count > 0) lines.Add(text.Get("PointSet.File.HasValues", string.Join(", ", result.Values.Take(8).Select(value => value.Name)) + (result.Values.Count > 8 ? " …" : "")));
            return string.Join("\n", lines);
        }
    }

    private void Changed()
    {
        OnPropertyChanged(string.Empty);
        _ = RefreshAsync();
    }

    /// <summary>Reads the shown file with its answers. An answer that changes meanwhile starts anew, and the older result is dropped.</summary>
    public async Task RefreshAsync()
    {
        var read = ++_reads;
        var (file, settings) = (File, Settings);
        (IsReading, Error) = (true, null);
        OnPropertyChanged(nameof(Summary));
        PointFileResult? result = null;
        string? error = null;
        try
        {
            result = await Task.Run(() =>
            {
                settings.Check();
                var (data, hash) = PointFileCache.Get(file, PointFileImport.Wanted(settings));
                return PointFileImport.Points(data, hash, settings with { Values = "" });
            });
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException) { error = exception.Message; }
        if (read != _reads) return;
        (Result, Error, IsReading) = (result, error, false);
        OnPropertyChanged(nameof(Result));
        OnPropertyChanged(nameof(Summary));
    }

    /// <summary>Each file with its answer, after the copies that the author asked for were made.</summary>
    public IReadOnlyList<(string Path, PointFileSettings Settings)> Answers() =>
        [.. Files.Select(file => (CopyIntoProject && PointFileCopy.IsOutside(file, _folder) ? PointFileCopy.IntoProject(file, _folder!) : file, _answers[Format(file)]))];
}
