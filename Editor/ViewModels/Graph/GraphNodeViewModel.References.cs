using LiberaFx.Models.Graph;
using LiberaFx.Services.CardPictures;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #363: the row with the small pictures of what this card refers to. The view of the graph fills it (CardReferencePictures).
public sealed partial class GraphNodeViewModel
{
    private bool _referencesOpenAtFirst;

    /// <summary>The node with its values only, to see what they name.</summary>
    internal GraphNodeSnapshot ValuesOnly => new(Id, BaseDefinition.Kind, Name, 0, 0, BaseDefinition.PortType, BaseDefinition.PortCategory, Parameters: Parameters);

    public IReadOnlyList<CardReference> References { get; private set; } = [];
    public bool HasReferences => References.Any(item => !item.IsAwaited);
    public bool ShowsReferences => HasReferences && ReferencesOpen;

    /// <summary>Folded or open, for all cards that fold together (<see cref="PictureRow.FoldsWith"/>): a setting of the editor, not of the project.</summary>
    public bool ReferencesOpen
    {
        get => NodePictureSettingsService.Shared.IsOpen(PictureRow.FoldsWith(BaseDefinition.Kind), _referencesOpenAtFirst);
        set => NodePictureSettingsService.Shared.SetOpen(PictureRow.FoldsWith(BaseDefinition.Kind), value);
    }

    /// <summary>#481: how much the card still grows when the pictures of an engine come. A layout leaves that room.</summary>
    internal double PictureRoom
    {
        get
        {
            if (References.Count == 0 || !ReferencesOpen) return 0;
            double Row(Func<CardReference, double> height) => References.Max(item => height(item) + (item.ShowsName ? PictureRow.NameHeight : 0)) + PictureRow.Gap + PictureRow.Bottom;
            return Row(item => PictureRow.Height(item.Resource.Kind)) - (HasReferences ? Row(item => item.Height) : 0);
        }
    }

    internal void ShowReference(CardReference reference, Avalonia.Media.IImage? picture, string text)
    {
        var had = HasReferences;
        reference.Show(picture, text);
        if (had == HasReferences) return;
        OnPropertyChanged(nameof(HasReferences));
        OnPropertyChanged(nameof(RenderedWidth));
        ReferencesFolded();
    }

    internal void SetReferences(IReadOnlyList<ReferencedResource> shown, bool openAtFirst)
    {
        var (had, wasOpen) = (HasReferences, ReferencesOpen);
        if (shown.Count != References.Count || !shown.Zip(References).All(pair => pair.Second.Follow(pair.First)))
        {
            References = [.. shown.Select(resource => new CardReference(resource, isOwn: resource.Source?.Id == Id))];
            OnPropertyChanged(nameof(References));
        }
        _referencesOpenAtFirst = openAtFirst;
        if (had != HasReferences)
        {
            OnPropertyChanged(nameof(HasReferences));
            OnPropertyChanged(nameof(RenderedWidth));
        }
        // This runs for every card after every edit; most of them did not change.
        if (had != HasReferences || wasOpen != ReferencesOpen) ReferencesFolded();
    }

    internal void ReferencesFolded()
    {
        OnPropertyChanged(nameof(ReferencesOpen));
        OnPropertyChanged(nameof(ShowsReferences));
    }
}
