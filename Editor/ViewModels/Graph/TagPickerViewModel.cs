using System.Collections.ObjectModel;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.ViewModels.Graph;

// UE Tag Container style picker (world-layers.md §3.1): a tree of checkboxes built
// from the merged tag lists, a search box, "Add tag" that writes the project list,
// and tags the lists do not know shown in red with a one-click fix.
public sealed partial class TagPickerViewModel : ObservableObject
{
    private readonly Action<IReadOnlyList<string>> _apply;
    private readonly Func<string, string?> _addProjectTag;
    private readonly HashSet<string> _selected;
    private LiberaTagRegistry _registry;
    private string _search = string.Empty;
    private string _newTag = string.Empty;
    private string? _error;

    public TagPickerViewModel(LiberaTagRegistry registry, IEnumerable<string> selected, Action<IReadOnlyList<string>> apply,
        Func<string, string?>? addProjectTag = null)
    {
        _registry = registry;
        _apply = apply;
        _addProjectTag = addProjectTag ?? DefaultAddProjectTag;
        _selected = new HashSet<string>(registry.Normalize(selected), StringComparer.Ordinal);
        AddTagCommand = new RelayCommand(AddNewTag);
        Rebuild();
    }

    public ObservableCollection<TagTreeItem> Roots { get; } = [];
    public ObservableCollection<TagTreeItem> Matches { get; } = [];
    public ObservableCollection<UnknownTagItem> Unknown { get; } = [];
    public IRelayCommand AddTagCommand { get; }
    public bool IsSearching => _search.Trim().Length > 0;
    public bool HasUnknown => Unknown.Count > 0;
    public IReadOnlyList<string> Selected => _selected.OrderBy(tag => tag, StringComparer.Ordinal).ToArray();

    public string Search
    {
        get => _search;
        set
        {
            if (!SetProperty(ref _search, value ?? string.Empty)) return;
            OnPropertyChanged(nameof(IsSearching));
            RebuildMatches();
        }
    }

    public string NewTag
    {
        get => _newTag;
        set
        {
            if (!SetProperty(ref _newTag, value ?? string.Empty)) return;
            Error = _newTag.Length == 0 ? null : LiberaTag.Error(_newTag);
        }
    }

    public string? Error
    {
        get => _error;
        private set
        {
            if (SetProperty(ref _error, value)) OnPropertyChanged(nameof(HasError));
        }
    }

    public bool HasError => _error is not null;

    internal void Toggle(string tag, bool isChecked)
    {
        if (isChecked ? !_selected.Add(tag) : !_selected.Remove(tag)) return;
        _apply(Selected);
        SyncChecks();
        RebuildUnknown();
    }

    private void AddNewTag()
    {
        var tag = _newTag;
        if (LiberaTag.Error(tag) is { } error) { Error = error; return; }
        if (!_registry.Contains(tag) && _addProjectTag(tag) is { } failure) { Error = failure; return; }
        _registry = TagCatalog.Current;
        NewTag = string.Empty;
        _selected.Add(tag);
        _apply(Selected);
        Rebuild();
    }

    internal void AddUnknownToProject(string tag)
    {
        if (_addProjectTag(tag) is { } failure) { Error = failure; return; }
        _registry = TagCatalog.Current;
        Rebuild();
    }

    internal void RemoveUnknown(string tag) => Toggle(tag, false);

    private static string? DefaultAddProjectTag(string tag)
    {
        if (TagCatalog.Shared is not { } catalog) return "The tag catalog is not available.";
        try { catalog.AddProjectTag(tag); return null; }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException)
        {
            return ex.Message;
        }
    }

    private void Rebuild()
    {
        Roots.Clear();
        foreach (var tag in _registry.Children(null)) Roots.Add(Build(tag));
        RebuildMatches();
        RebuildUnknown();
    }

    private TagTreeItem Build(string tag)
    {
        var item = new TagTreeItem(this, tag, _registry.Find(tag)?.Description ?? string.Empty, _selected.Contains(tag));
        foreach (var child in _registry.Children(tag)) item.Children.Add(Build(child));
        return item;
    }

    private void RebuildMatches()
    {
        Matches.Clear();
        var search = _search.Trim();
        if (search.Length == 0) return;
        foreach (var entry in _registry.Entries.Where(entry => entry.Tag.Contains(search, StringComparison.OrdinalIgnoreCase) ||
                     entry.Description.Contains(search, StringComparison.OrdinalIgnoreCase)).OrderBy(entry => entry.Tag, StringComparer.Ordinal))
            Matches.Add(new TagTreeItem(this, entry.Tag, entry.Description, _selected.Contains(entry.Tag), flat: true));
    }

    private void RebuildUnknown()
    {
        Unknown.Clear();
        foreach (var tag in _registry.Unknown(_selected)) Unknown.Add(new UnknownTagItem(this, tag));
        OnPropertyChanged(nameof(HasUnknown));
    }

    private void SyncChecks()
    {
        void Sync(IEnumerable<TagTreeItem> items)
        {
            foreach (var item in items)
            {
                item.SetChecked(_selected.Contains(item.Tag));
                Sync(item.Children);
            }
        }
        Sync(Roots);
        Sync(Matches);
    }
}

public sealed class TagTreeItem : ObservableObject
{
    private readonly TagPickerViewModel _owner;
    private bool _isChecked;

    internal TagTreeItem(TagPickerViewModel owner, string tag, string description, bool isChecked, bool flat = false)
    {
        _owner = owner;
        Tag = tag;
        Description = description;
        Label = flat ? tag : tag[(tag.LastIndexOf('.') + 1)..];
        _isChecked = isChecked;
    }

    public string Tag { get; }
    public string Label { get; }
    public string Description { get; }
    public bool HasDescription => Description.Length > 0;
    public ObservableCollection<TagTreeItem> Children { get; } = [];

    public bool IsChecked
    {
        get => _isChecked;
        set
        {
            if (!SetProperty(ref _isChecked, value)) return;
            _owner.Toggle(Tag, value);
        }
    }

    internal void SetChecked(bool value) => SetProperty(ref _isChecked, value, nameof(IsChecked));
}

public sealed class UnknownTagItem(TagPickerViewModel owner, string tag)
{
    public string Tag { get; } = tag;
    public IRelayCommand AddToProjectCommand { get; } = new RelayCommand(() => owner.AddUnknownToProject(tag));
    public IRelayCommand RemoveCommand { get; } = new RelayCommand(() => owner.RemoveUnknown(tag));
}
