using Avalonia.Media;
using CommunityToolkit.Mvvm.ComponentModel;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.ViewModels.Procedural;

/// <summary>One value of a <see cref="PictureChoiceViewModel"/>: what is stored, the translation keys of its name and help, and its picture.</summary>
public sealed class PictureOption(string id, string nameKey, string? helpKey = null) : ObservableObject
{
    private IImage? _picture;

    public string Id { get; } = id;
    public string NameKey { get; } = nameKey;
    public string? HelpKey { get; } = helpKey;

    /// <summary>Null until it is drawn: the list shows the name alone. The owner makes the picture and disposes it.</summary>
    public IImage? Picture { get => _picture; set => SetProperty(ref _picture, value); }
}

/// <summary>#357: a value chosen from a list of small pictures, such as the kind of a noise.</summary>
public sealed class PictureChoiceViewModel : ViewModelBase
{
    private string _selectedId;

    public PictureChoiceViewModel(IReadOnlyList<PictureOption> options, string selectedId)
    {
        if (options.Count == 0) throw new ArgumentException("A picture list needs an option.", nameof(options));
        if (options.Select(option => option.Id).Distinct(StringComparer.Ordinal).Count() != options.Count)
            throw new ArgumentException("Two options of a picture list have one id.", nameof(options));
        Options = options;
        _selectedId = selectedId;
    }

    public IReadOnlyList<PictureOption> Options { get; }

    /// <summary>The value from outside, for example after undo. It does not raise <see cref="Chosen"/>.</summary>
    public string SelectedId
    {
        get => _selectedId;
        set { if (SetProperty(ref _selectedId, value)) OnPropertyChanged(nameof(Selected)); }
    }

    /// <summary>Null for a value that this list does not know (a file from a newer editor): the view shows its id and keeps it.</summary>
    public PictureOption? Selected => Options.FirstOrDefault(option => option.Id == _selectedId);

    /// <summary>The user chose another value. The same value again is no edit.</summary>
    public event Action<string>? Chosen;

    public void Choose(PictureOption option)
    {
        if (option.Id == _selectedId) return;
        SelectedId = option.Id;
        Chosen?.Invoke(option.Id);
    }
}

/// <summary>The choices of an image node with a list of pictures (<see cref="PictureCards.Choices"/>). The node file says what is stored.</summary>
public static class PictureKindOptions
{
    public static IReadOnlyList<PictureOption> Create(uint kind)
    {
        var (ids, texts) = PictureCards.Choices(kind)!.Value;
        return ids.Select(id => new PictureOption(id, NameKey(texts, id), NameKey(texts + "Help", id))).ToArray();
    }

    public static string NameKey(string texts, string id) => $"PictureNodes.{texts}.{char.ToUpperInvariant(id[0])}{id[1..]}";
    public static string LabelKey(uint kind) => "PictureNodes." + ListName(kind);
    /// <summary>The name of the list as a control, and of its label's text.</summary>
    public static string ListName(uint kind) => PictureCards.Choices(kind)!.Value.Texts + "Kind";

    /// <summary>The image node whose value of this name has the list of pictures.</summary>
    public static uint KindOf(string parameter) => new[] { ProceduralResourceSchema.NoiseKind, ProceduralResourceSchema.TilesKind, ProceduralResourceSchema.ShapeKind }
        .First(kind => ProceduralResourceSchema.PixelMode(kind)!.Value.Parameter == parameter);
}
