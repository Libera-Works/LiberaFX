using Avalonia.Media;
using CommunityToolkit.Mvvm.ComponentModel;
using LiberaFx.Services.CardPictures;

namespace LiberaFx.ViewModels.Graph;

/// <summary>#363: one picture in the row of a card: a Point Set, a result or an asset of the engine that the card refers to.</summary>
public sealed class CardReference(ReferencedResource resource, bool isOwn = false) : ObservableObject
{
    private IImage? _picture;
    private string _text = "";

    internal ReferencedResource Resource { get; private set; } = resource;
    public string Name => Resource.Name;
    /// <summary>A card that shows its own result has the name in its header.</summary>
    public bool ShowsName => !isOwn;
    public bool IsEngine => Resource.Kind == ReferencedKind.Engine;
    /// <summary>A result may be transparent: it lies on a chequered ground. Points are light, on a dark one.</summary>
    public bool IsOnSquares => Resource.Kind == ReferencedKind.Procedural && _picture is not null;
    public double Height => PictureRow.Height(Resource.Kind);
    public IImage? Picture => _picture;
    /// <summary>What stands in the place of the picture: why there is none.</summary>
    public string Text => _text;
    /// <summary>The whole text: the box may be too small for it.</summary>
    public string Tip => _text.Length == 0 ? Name : Name + "\n" + _text;

    /// <summary>The same thing after an edit: the picture stays until the new one is drawn. False when it is another one.</summary>
    internal bool Follow(ReferencedResource next)
    {
        if (next.Kind != Resource.Kind || next.Name != Resource.Name || next.Source?.Id != Resource.Source?.Id) return false;
        Resource = next;
        return true;
    }

    internal void Show(IImage? picture, string text)
    {
        if (ReferenceEquals(_picture, picture) && _text == text) return;
        (_picture, _text) = (picture, text);
        OnPropertyChanged(nameof(Picture));
        OnPropertyChanged(nameof(IsOnSquares));
        OnPropertyChanged(nameof(Text));
        OnPropertyChanged(nameof(Tip));
    }
}
