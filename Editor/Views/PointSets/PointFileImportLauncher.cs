using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Platform.Storage;
using LiberaFx.Services.PointSets.Files;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.PointSets;

/// <summary>The one way of point files into an effect (#115), from the menu, from a card and by dropping them: the dialog, then the cards.</summary>
public static class PointFileImportLauncher
{
    /// <summary>Lets the author choose files.</summary>
    public static async Task<IReadOnlyList<string>> ChooseAsync(Control anchor, bool several)
    {
        if (TopLevel.GetTopLevel(anchor) is not { StorageProvider: { } storage }) return [];
        var files = await storage.OpenFilePickerAsync(new FilePickerOpenOptions
        {
            Title = LocalizationService.Shared.Get("PointSet.File.ChooseButton"), AllowMultiple = several,
            FileTypeFilter = [new FilePickerFileType(string.Join(" / ", PointFiles.Extensions.Select(extension => extension[1..].ToUpperInvariant())))
                { Patterns = [.. PointFiles.Extensions.Select(extension => "*" + extension)] }]
        });
        return Paths(files);
    }

    /// <summary>The point files among what is dragged.</summary>
    public static IReadOnlyList<string> Dropped(DragEventArgs e) => Paths(e.DataTransfer.TryGetFiles() ?? []);

    private static string[] Paths(IEnumerable<IStorageItem> items) => [.. items.Select(item => item.TryGetLocalPath()).OfType<string>().Where(PointFiles.Supports)];

    /// <summary>Asks about the files and adds a card with its Point Set Output for each one.</summary>
    public static async Task AddAsync(Control anchor, GraphWorkspaceViewModel graph, IReadOnlyList<string> paths, double x, double y)
    {
        if (paths.Count == 0 || await AskAsync(anchor, new(paths, graph.PointFileFolder)) is not { } answers) return;
        graph.ReportStatus(LocalizationService.Shared.Get("PointSet.File.Reading"));
        var faults = await graph.AddPointFilesAsync(answers, x, y);
        graph.ReportStatus(faults.Count > 0 ? string.Join("\n", faults) : LocalizationService.Shared.Get("PointSet.File.Added", answers.Count));
    }

    /// <summary>Asks about another file for a card that is there.</summary>
    public static async Task ReplaceAsync(Control anchor, GraphWorkspaceViewModel graph, GraphNodeViewModel node, string path)
    {
        var (file, settings) = graph.PointFileOf(node);
        if (await AskAsync(anchor, new([path], graph.PointFileFolder, settings, file)) is not [var (chosen, answer)]) return;
        await graph.ReadPointFileAsync(node, new(chosen, answer.Up, answer.Front, answer.MetresPerUnit, answer.Mirror, answer.Origin, answer.MostPoints,
            Surface: answer.Surface, Count: answer.Count, Seed: answer.Seed));
        graph.ReportStatus(LocalizationService.Shared.Get("PointSet.File.ReadAgainDone"));
    }

    private static async Task<IReadOnlyList<(string Path, PointFileSettings Settings)>?> AskAsync(Control anchor, PointFileImportViewModel model) =>
        TopLevel.GetTopLevel(anchor) is Window owner && await new PointFileImportWindow(model).ShowDialog<bool>(owner) ? await Task.Run(model.Answers) : null;
}
