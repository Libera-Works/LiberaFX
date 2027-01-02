using Avalonia.Media;
using CommunityToolkit.Mvvm.ComponentModel;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Graph;
using LiberaFx.Services.CardPictures;

namespace LiberaFx.ViewModels.Graph;

/// <summary>#363: one picture in the row of a card: a Point Set, a result or an asset of the engine that the card refers to.</summary>
public sealed class CardReference(ReferencedResource resource, bool isOwn = false) : ObservableObject
{
    private IImage? _picture;
    private string _text = "";

    internal ReferencedResource Resource { get; private set; } = resource;
    public string Name => Resource.Name;
    /// <summary>A card that shows its own result has the name in its header. Without a picture the name stands in the line.</summary>
    public bool ShowsName => !isOwn && !IsLine;
    /// <summary>#481: an asset of the engine without a picture is one line, a small icon and the name; the box comes with the picture.</summary>
    public bool IsLine => Resource.Kind == ReferencedKind.Engine && _picture is null;
    public bool HasBox => !IsLine;
    /// <summary>An asset of the engine without a picture, and points that only the running effect has, show an icon of their kind.</summary>
    public bool HasIcon => (Resource.Kind is ReferencedKind.Engine or ReferencedKind.WhilePlaying) && _picture is null;
    public EditorIcon Icon => IconOf(Resource);
    /// <summary>A result may be transparent: it lies on a chequered ground. Points are light, on a dark one.</summary>
    public bool IsOnSquares => Resource.Kind == ReferencedKind.Procedural && _picture is not null;
    public double Height => PictureRow.Height(Resource.Kind);
    /// <summary>With the name below the picture.</summary>
    internal double WholeHeight => IsLine ? PictureRow.NameHeight : PictureRow.WholeHeight(Resource.Kind, isOwn);
    /// <summary>The same when its picture is there.</summary>
    internal double HeightWithPicture => PictureRow.WholeHeight(Resource.Kind, isOwn);
    /// <summary>#481: the card's own asset, of which no engine has sent a picture: the card shows no row for it, as its values name the asset already.</summary>
    internal bool IsAwaited => isOwn && IsLine;
    public IImage? Picture => _picture;
    /// <summary>What stands in the place of the picture: why there is none.</summary>
    public string Text => _text;
    /// <summary>The whole text: the box may be too small for it.</summary>
    public string Tip => _text.Length == 0 ? Name : Name + "\n" + _text;

    internal static EditorIcon IconOf(ReferencedResource resource) => resource.Kind != ReferencedKind.WhilePlaying ? EditorIcon.Image : resource.Source?.Kind.Value switch
    {
        PointSetTable.ParticlesKind => EditorIcon.Particles,
        PointSetTable.EventsKind => EditorIcon.Burst,
        PointSetTable.TopologyKind => EditorIcon.Topology,
        PointSetTable.SkeletalMeshKind => EditorIcon.Skeleton,
        PointSetTable.EngineSplineKind or null => EditorIcon.Spline, // the second spline of an Engine Spline has only a name
        _ => EditorIcon.Gamepad // points that the game sends
    };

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
        OnPropertyChanged(nameof(HasIcon));
        OnPropertyChanged(nameof(IsLine));
        OnPropertyChanged(nameof(HasBox));
        OnPropertyChanged(nameof(ShowsName));
        OnPropertyChanged(nameof(Text));
        OnPropertyChanged(nameof(Tip));
    }
}
