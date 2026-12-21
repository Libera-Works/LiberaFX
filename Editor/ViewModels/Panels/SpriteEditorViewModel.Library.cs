using System.Collections.ObjectModel;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;
using LiberaFx.Services.Sprite;

namespace LiberaFx.ViewModels.Panels;

// #227 (docs/design/shared-libraries.md §6): the Sprite Animation window's library bar. Local or linked, Save as
// library, Use library animation, Make local; applying to a linked renderer saves the asset's next revision and
// refreshes the copies of every open document.
public sealed partial class SpriteEditorViewModel
{
    private string _libraryName = "";
    private SpriteAnimationAsset? _selectedLibraryAsset;
    private string _libraryStatus = "";

    public ObservableCollection<SpriteAnimationAsset> LibraryAssets { get; } = [];
    public SpriteAnimationAsset? SelectedLibraryAsset { get => _selectedLibraryAsset; set => SetProperty(ref _selectedLibraryAsset, value); }
    public string LibraryName { get => _libraryName; set => SetProperty(ref _libraryName, value); }
    public string LibraryStatus { get => _libraryStatus; private set => SetProperty(ref _libraryStatus, value); }

    private string LibraryDirectory => _main.TeamProfiles.Active.GroupDirectory;

    private LibraryAssetStore<SpriteAnimationAsset>? LibraryStore() =>
        string.IsNullOrWhiteSpace(LibraryDirectory) ? null : SpriteAnimationLibrary.Store(Path.GetFullPath(LibraryDirectory));

    /// <summary>Reloads the asset list and says whether the selected renderer is local or linked.</summary>
    public void RefreshLibrary()
    {
        var selectedId = SelectedLibraryAsset?.Id;
        LibraryAssets.Clear();
        if (LibraryStore() is { } store)
            foreach (var asset in store.LoadAll(out _).OrderBy(asset => asset.Name, StringComparer.CurrentCultureIgnoreCase))
                LibraryAssets.Add(asset);
        SelectedLibraryAsset = LibraryAssets.FirstOrDefault(asset => asset.Id == selectedId) ?? LibraryAssets.FirstOrDefault();
        var node = _main.ActiveDocument is null ? null : _main.ActiveGraphProvider.Graph.SelectedNode;
        var link = node is not null && ParticleSpriteAuthoring.Supports(node) ? ParticleSpriteAuthoring.ReadLink(node) : null;
        LibraryStatus = link is null
            ? LocalizationService.Shared.Get("Sprite.Library.Local")
            : LocalizationService.Shared.Get("Sprite.Library.Linked",
                LibraryAssets.FirstOrDefault(asset => asset.Id == link.Id)?.Name ?? link.Id.ToString("D"), link.Revision);
    }

    public void SaveAsLibrary() => LibraryAction(store =>
    {
        var name = string.IsNullOrWhiteSpace(LibraryName) ? _graph!.SelectedNode!.Name : LibraryName.Trim();
        var asset = ParticleSpriteAuthoring.SaveAsLibrary(_graph!, _graph!.SelectedNode!, store, name);
        Status = LocalizationService.Shared.Get("Sprite.Library.Saved", asset.Name);
    });

    public void UseLibrary() => LibraryAction(_ =>
    {
        var asset = SelectedLibraryAsset ?? throw new InvalidOperationException(LocalizationService.Shared.Get("Sprite.Library.Choose"));
        ParticleSpriteAuthoring.UseLibrary(_graph!, _graph!.SelectedNode!, asset);
        Status = LocalizationService.Shared.Get("Sprite.Library.Used", asset.Name);
    });

    public void MakeLocal() => LibraryAction(_ =>
    {
        ParticleSpriteAuthoring.MakeLocal(_graph!, _graph!.SelectedNode!);
        Status = LocalizationService.Shared.Get("Sprite.Library.MadeLocal");
    });

    // After Apply on a linked renderer: the edit becomes the asset's next revision, and every open document follows.
    private void SaveLinkedEdit()
    {
        if (_graph?.SelectedNode is not { } node || !ParticleSpriteAuthoring.Supports(node) || ParticleSpriteAuthoring.ReadLink(node) is null)
            return;
        if (LibraryStore() is not { } store)
        {
            Status = LocalizationService.Shared.Get("Sprite.Library.NoFolder");
            return;
        }
        try
        {
            var saved = ParticleSpriteAuthoring.SaveLinkedRevision(_graph, node, store);
            foreach (var document in _main.Documents)
                ParticleSpriteAuthoring.RefreshCopies(document.Workspace, id => store.Exists(id) ? store.Load(id) : null);
            Status = LocalizationService.Shared.Get("Sprite.Library.Revision", saved!.Name, saved.Revision);
        }
        catch (Exception exception) when (exception is InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException)
        {
            Status = LocalizationService.Shared.Get("Asset.AuthoringFailed", exception.Message);
        }
        RefreshLibrary();
    }

    private void LibraryAction(Action<LibraryAssetStore<SpriteAnimationAsset>> action)
    {
        CaptureContext();
        if (_graph?.SelectedNode is not { } node || !ParticleSpriteAuthoring.Supports(node))
        {
            Status = LocalizationService.Shared.Get("Sprite.SelectNode");
            return;
        }
        if (LibraryStore() is not { } store)
        {
            Status = LocalizationService.Shared.Get("Sprite.Library.NoFolder");
            return;
        }
        try { action(store); }
        catch (Exception exception) when (exception is InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException)
        {
            Status = LocalizationService.Shared.Get("Asset.AuthoringFailed", exception.Message);
        }
        RefreshLibrary();
    }
}
