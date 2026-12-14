using Avalonia.Threading;
using LiberaFx.Services.Dependencies;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Main;

// #203 (docs/design/dependency-graph.md §4): the project dependency graph follows the open documents. It is rebuilt
// (in the background, the last request wins) when a document opens, closes, is saved or becomes active; its checks
// show in the Problems window on the reading nodes and in the export status.
public partial class MainViewModel
{
    private bool _dependenciesObserved;

    /// <summary>The open documents as the dependency index reads them (their current, unsaved state).</summary>
    internal IReadOnlyList<DependencyDocument> DependencyDocuments() => Documents
        .Select(document => new DependencyDocument(document.Workspace.CreateSnapshot(), document.Workspace.ProjectFilePath,
            Path.GetFileNameWithoutExtension(document.FileName)))
        .ToArray();

    /// <summary>The folders the project graph covers: each open effect's folder and the group library folder.</summary>
    internal IReadOnlyList<string> DependencyRoots() => ProjectDependencyIndex.Roots(
        Documents.Select(document => document.Workspace.ProjectFilePath), TeamProfiles.Active.GroupDirectory);

    /// <summary>Starts a rebuild of the project graph; the returned task ends when it is in place.</summary>
    internal Task RefreshDependenciesAsync()
    {
        if (!_dependenciesObserved)
        {
            _dependenciesObserved = true;
            ProjectDependencyService.Shared.Changed += (_, _) => Dispatcher.UIThread.Post(() =>
            {
                foreach (var document in Documents) document.Workspace.RefreshTypeDiagnostics();
                if (ActiveDocument is not null && !ReferenceEquals(ActiveGraphProvider.Graph, ActiveDocument.Workspace))
                    ActiveGraphProvider.Graph.RefreshTypeDiagnostics();
            });
        }
        IReadOnlyList<DependencyDocument> open;
        try { open = DependencyDocuments(); }
        catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException)
        { return Task.CompletedTask; } // a document mid-edit: the next trigger rebuilds
        return ProjectDependencyService.Shared.RefreshAsync(DependencyRoots(), open);
    }

    // #216: the same triggers read the project file again, so slots and shared names someone committed show up.
    private void ScheduleDependencyRefresh()
    {
        TeamProfiles.ReloadProjectSettings();
        _ = RefreshDependenciesAsync();
    }

    // §5: the exported effect's dependency warnings, for the export status (empty when there are none).
    private string DependencyExportWarnings(Models.Graph.GraphSnapshot snapshot, string? path)
    {
        var self = EffectDependencies.EffectVertex(snapshot.AssetId, path, "").Key;
        var warnings = ProjectDependencyService.Shared.Issues
            .Where(issue => issue.Severity == DependencyIssueSeverity.Warning && issue.Edge.From == self)
            .Select(DependencyText.Describe).Distinct().ToArray();
        return warnings.Length == 0 ? ""
            : " " + LocalizationService.Shared.Get("Dependencies.ExportWarnings", warnings.Length, string.Join("; ", warnings));
    }
}
