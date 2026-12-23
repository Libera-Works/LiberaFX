using LiberaFx.Services.Assets;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.ViewModels.Main;

public partial class MainViewModel
{
    private WindowLayoutsViewModel? _windowLayouts;
    public WindowLayoutsViewModel WindowLayouts => _windowLayouts ??= new(_dockFactory, this);
    public bool ShowDockPanel(string id) => _dockFactory.ShowTool(id);
    internal bool OpenSpriteEditorForAsset(Guid peerId, EngineAsset asset)
    {
        if (_dockFactory.Tools.OfType<SpriteEditorPaneViewModel>().SingleOrDefault() is not { } pane)
            return false;
        var selected = pane.TrySelectAsset(peerId, asset);
        if (selected || pane.Owner is not null) ShowDockPanel(pane.Id);
        return selected;
    }
    /// <summary>#425: the sprite editor's panel; null while the layout has none.</summary>
    internal SpriteEditorPaneViewModel? SpriteEditorPane => _dockFactory.Tools.OfType<SpriteEditorPaneViewModel>().SingleOrDefault();
    /// <summary>#425: a written sheet in the sprite editor. The panel comes to the front.</summary>
    internal PictureTrack? OpenPicturesInSpriteEditor(string descriptionFile)
    {
        if (SpriteEditorPane is not { } pane) return null;
        var track = pane.Editor.OpenPictures(descriptionFile);
        ShowDockPanel(pane.Id);
        return track;
    }
    internal void EnableDockWindows() => _dockFactory.EnableFloatingWindows();
    internal void RestoreLayoutActiveDocument(GraphDocumentViewModel document) => SetActiveDocument(document);
}
