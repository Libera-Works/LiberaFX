using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Main;

// #117 (docs/design/missing-assets.md): engine paths are checked with the connected engines (when they connect and
// when a document becomes active); the answers update the Problems window and the Inspector. Export names the
// missing assets it wrote.
public partial class MainViewModel
{
    private bool _assetPresenceObserved;
    private int _assetPresenceCheck;
    private string? _assetPresencePeers;

    /// <summary>Asks the connected engines about the active document's engine paths that are not answered yet.</summary>
    internal async Task CheckAssetPresenceAsync()
    {
        if (!_assetPresenceObserved)
        {
            _assetPresenceObserved = true;
            EngineAssetPresence.Shared.Changed += (_, _) => Dispatcher.UIThread.Post(() =>
            {
                foreach (var document in Documents) document.Workspace.RefreshTypeDiagnostics();
                if (ActiveDocument is not null && !ReferenceEquals(ActiveGraphProvider.Graph, ActiveDocument.Workspace))
                    ActiveGraphProvider.Graph.RefreshTypeDiagnostics();
            });
        }
        if (_assetBrowser is null || ActiveDocument is not { } active) return;
        var peers = _assetBrowser.ConnectedEngines().Select(item => (item.ClientId, item.Engine)).ToArray();
        // Answers belong to the connected engines: a different set of engines is asked again.
        var key = string.Join(",", peers.Select(peer => peer.ClientId).Order());
        if (key != _assetPresencePeers)
        {
            if (_assetPresencePeers is not null) EngineAssetPresence.Shared.Forget();
            _assetPresencePeers = key;
        }
        if (peers.Length == 0) return;
        var check = Interlocked.Increment(ref _assetPresenceCheck);
        IReadOnlyList<string> paths;
        try
        {
            paths = MissingAssets.List(active.Workspace.CreateSnapshot(), _ => null)
                .Where(item => item.Presence == AssetPresence.Unverified).Select(item => item.Path).ToArray();
        }
        catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException or ArgumentException)
        { return; }
        if (paths.Count == 0 || check != _assetPresenceCheck) return;
        await EngineAssetPresence.Shared.CheckAsync(PreviewAssets, peers, paths);
    }

    // The log line said when a project opens with missing assets (local files that are gone, unresolvable references).
    private void LogMissingAssets(GraphSnapshot graph, string name)
    {
        IReadOnlyList<AssetReferenceState> missing;
        try { missing = MissingAssets.Missing(graph); }
        catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException or ArgumentException)
        { return; }
        foreach (var line in MissingAssets.Describe(missing))
            Log.Add("Project", LocalizationService.Shared.Get("Messages.ProjectMissingAsset", name, line));
    }

    // Export goes on with missing engine assets (the engine draws its fallback until they are reassigned); the
    // status names them. Only what the package cannot hold stops the export, in the compiler, with the node named.
    private void SetExportedStatus(GraphSnapshot snapshot, IReadOnlyList<string> written, string? projectFile, IReadOnlyList<RendererReportLine> notDrawn)
    {
        IReadOnlyList<AssetReferenceState> missing;
        try { missing = MissingAssets.Missing(snapshot); }
        catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException or ArgumentException)
        { missing = []; }
        if (missing.Count == 0) SetFileStatus("Messages.BinaryExported", string.Join(", ", written));
        else SetFileStatus("Messages.BinaryExportedMissingAssets", string.Join(", ", written), missing.Count,
            string.Join("; ", MissingAssets.Describe(missing)));
        // #203: the effect's dependency warnings (reads nothing publishes, …) do not stop the export either.
        FileStatus += DependencyExportWarnings(snapshot, projectFile) +
            string.Concat(notDrawn.Select(line => Environment.NewLine + NotDrawnState.Report(line)));
    }

    // #391: one line when an effect is opened, not one per edit. In the background: Core compiles every texture for it.
    internal Task LogNotDrawn(GraphSnapshot graph, string name) => TargetRenderers.Current.Count == 0 ? Task.CompletedTask : Task.Run(() =>
    {
        var lines = RendererReport.Of(graph);
        if (lines.Count > 0) Avalonia.Threading.Dispatcher.UIThread.Post(() => Log.Add("Project", $"{name}: {string.Join(" ", lines.Select(NotDrawnState.Report))}"));
    });

    // A failed export says which assets are missing too: often the reason (a reference no package can hold).
    private void SetExportFailedStatus(GraphSnapshot? snapshot, string error)
    {
        IReadOnlyList<AssetReferenceState> missing = [];
        try { if (snapshot is not null) missing = MissingAssets.Missing(snapshot); }
        catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException or ArgumentException) { } // the export error below is still shown; only the missing-asset hint is lost
        if (missing.Count == 0) SetFileStatus("Messages.ExportFailed", error);
        else SetFileStatus("Messages.ExportFailedMissingAssets", error, missing.Count, string.Join("; ", MissingAssets.Describe(missing)));
    }
}
