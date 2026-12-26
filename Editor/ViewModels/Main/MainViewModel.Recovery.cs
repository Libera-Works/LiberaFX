using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Recovery;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Main;

public partial class MainViewModel
{
    private RecoveryCopies? _recovery;

    public RecoverySettingsService RecoverySettings { get; } = RecoverySettingsService.Shared;

    internal RecoveryCopies? Recovery => _recovery;

    /// <summary>#575: from now on this editor keeps copies of unsaved work.</summary>
    internal void StartRecovery(RecoveryStore store, RecoverySettingsService? settings = null) =>
        _recovery ??= new RecoveryCopies(this, store, settings ?? RecoverySettings);

    internal void SayRecoveryFailed(string reason)
    {
        SetFileStatus("Messages.RecoveryFailed", reason);
        Log.Add("Project", LocalizationService.Shared.Get("Messages.RecoveryFailed", reason));
    }

    /// <summary>#575: what editors that ended without saving have left behind, each with its project unless it cannot be read.</summary>
    internal async Task<IReadOnlyList<RecoveredWork>> FindRecoveredWorkAsync()
    {
        if (_recovery is not { } recovery) return [];
        var copies = await Task.Run(recovery.Store.TakeLeftovers);
        if (copies.Count == 0) return [];
        var elsewhere = await Task.Run(recovery.Store.OpenElsewhere);
        var found = new List<RecoveredWork>();
        foreach (var copy in copies)
        {
            LoadedLiberaFxProject? project = null;
            var unreadable = "";
            try
            {
                await using var stream = File.OpenRead(copy.File);
                project = await _projectFiles.LoadAsync(stream);
            }
            catch (Exception error) { unreadable = error.Message; } // whatever is wrong with it, the author hears of it and it stays
            found.Add(new(copy, project, unreadable, StateOf(copy, elsewhere)));
        }
        return found;
    }

    private RecoveredOriginal StateOf(RecoveryCopy copy, IReadOnlySet<string> elsewhere)
    {
        if (copy.Original is not { } file) return RecoveredOriginal.NeverSaved;
        if (RecoveryStore.TimeOf(file) is not { } time) return RecoveredOriginal.Gone;
        if (time != copy.OriginalTime) return RecoveredOriginal.SavedLater;
        return elsewhere.Contains(file) || FindProjectDocument(new Uri(file).AbsoluteUri) is not null ? RecoveredOriginal.Open : RecoveredOriginal.Same;
    }

    /// <summary>
    /// Opens the work as unsaved. It belongs to its file only while that is as it was when the copy was written and nobody else has it
    /// open; otherwise its first save asks for a name, so that one key does not replace newer work.
    /// </summary>
    internal async Task<GraphDocumentViewModel> RestoreAsync(RecoveredWork work)
    {
        var recovery = _recovery ?? throw new InvalidOperationException("The recovery is not running.");
        var project = work.Project ?? throw new InvalidDataException(work.Unreadable);
        var elsewhere = await Task.Run(recovery.Store.OpenElsewhere);
        await _projectPathGate.WaitAsync();
        try
        {
            var copy = work.Copy;
            var name = copy.Name;
            string? key = null;
            if (StateOf(copy, elsewhere) == RecoveredOriginal.Same)
            {
                var file = copy.Original!;
                key = new Uri(file).AbsoluteUri;
                if (_storageProvider is not null && await _storageProvider.TryGetFileFromPathAsync(new Uri(file)) is { } stored)
                    StoreStorageFile(key = GetFileKey(stored), stored);
                // The copy holds whole paths; in its own folder they are relative again.
                project = project with
                {
                    Graph = EffectNodeAssets.RebaseLinks(project.Graph, null, file),
                    History = project.History?.Rewrite(state => EffectNodeAssets.RebaseLinks(state, null, file), EffectNodeSchema.ParameterId)
                };
            }
            else if (copy.Original is not null)
                name = LocalizationService.Shared.Get("Recovery.NameOf", Path.GetFileNameWithoutExtension(name)) + ProjectFileService.FileExtension;
            var document = AddLoadedProject(project, name, key, copy);
            recovery.Adopt(document, copy);
            return document;
        }
        finally { _projectPathGate.Release(); }
    }

    internal void DeleteRecoveredWork(RecoveredWork work) => _recovery?.Store.Delete(work.Copy);
}

/// <summary>What became of the file that a copy was made from.</summary>
internal enum RecoveredOriginal { Same, NeverSaved, SavedLater, Gone, Open }

/// <param name="Project">Null when the copy cannot be read; <paramref name="Unreadable"/> says why.</param>
internal sealed record RecoveredWork(RecoveryCopy Copy, LoadedLiberaFxProject? Project, string Unreadable, RecoveredOriginal Original);
