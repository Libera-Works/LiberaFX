using Avalonia.Media;
using CommunityToolkit.Mvvm.ComponentModel;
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

/// <summary>The kinds of the Noise card in the order of the list. The catalogue decides what they compute.</summary>
public static class NoiseKindOptions
{
    public static IReadOnlyList<string> Ids { get; } =
    [
        "White", "Value", "Perlin", "Simplex", "WorleyF1", "WorleyF2", "WorleyF2MinusF1", "VoronoiCells", "VoronoiBorders",
        "Fbm", "Turbulence", "Ridged", "Gabor", "Blue"
    ];

    public static IReadOnlyList<PictureOption> Create() =>
        Ids.Select(id => new PictureOption(id, "PictureNodes.Noise." + id, "PictureNodes.NoiseHelp." + id)).ToArray();
}
