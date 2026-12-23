using Avalonia.Threading;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Appearance;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Assets;

public enum ResourceListForm { List, Details, Thumbnails }
public enum ResourceListColumn { Name, Kind, Origin, Path }

/// <summary>#221: a list that has pictures of some of its resources.</summary>
public interface IResourceThumbnails
{
    /// <summary>Asks for the picture of a resource that is on screen now; null when it has none.</summary>
    IDisposable? ObserveVisibleThumbnail(object resource, Action<EngineAssetThumbnail> apply);
}

/// <summary>#221: what a list shows of one resource, whichever window it is in.</summary>
public readonly record struct ResourceListRow(string Name, string Kind, string Origin, string Path, EditorIcon Icon)
{
    public static ResourceListRow From(object? resource) => resource switch
    {
        EngineAsset asset => new(asset.Name, KindOf(asset.AssetClass), asset.Engine, asset.Path, asset.AssetClass switch
        {
            "model" => EditorIcon.Model,
            "material" => EditorIcon.Material,
            "texture" => EditorIcon.Image,
            _ => EditorIcon.Document
        }),
        WorkspaceResourceEntry entry => new(entry.Name, entry.KindLabel, entry.Origin, entry.Path ?? "",
            entry.Group is not null ? EditorIcon.Group :
            entry.LocalKind == LocalResourceKind.Image ? EditorIcon.Image : EditorIcon.Document),
        _ => new("", "", "", "", EditorIcon.Document)
    };

    private static string KindOf(string assetClass) => assetClass switch
    {
        "model" => LocalizationService.Shared.Get("Resources.KindModel"),
        "material" => LocalizationService.Shared.Get("Resources.KindMaterial"),
        "texture" => LocalizationService.Shared.Get("Resources.KindTexture"),
        _ => assetClass
    };

    public string Text(ResourceListColumn column) => column switch
    {
        ResourceListColumn.Kind => Kind,
        ResourceListColumn.Origin => Origin,
        ResourceListColumn.Path => Path,
        _ => Name
    };
}

/// <summary>
/// #221: how a window lists its resources. One number, <see cref="Size"/>, decides the form and the size of the pictures:
/// list, then details, then thumbnails that grow. It is remembered for each window.
/// </summary>
public sealed class ResourceListViewModel : ObservableObject, IDisposable
{
    public const double MaximumSize = 100;
    private const double DetailsFrom = 14, ThumbnailsFrom = 30;
    // Where the three buttons go: the usual size of each form.
    public const double UsualList = 5, UsualDetails = 20, UsualThumbnails = ThumbnailsFrom + (MaximumSize - ThumbnailsFrom) / 3;
    private const double MinimumColumn = 48, MaximumColumn = 2000;
    private static readonly double[] UsualColumns = [220, 120, 150];

    private readonly string _window;
    private readonly DispatcherTimer _save;
    private readonly double[] _columns = [.. UsualColumns];
    private double _size;

    public ResourceListViewModel(string window, double usualSize)
    {
        _window = window;
        _size = usualSize;
        if (ResourceListSettings.Load(window) is { } saved)
        {
            if (saved.Size is >= 0 and <= MaximumSize) _size = saved.Size;
            if (saved.Columns is { } columns && columns.Count == _columns.Length && columns.All(ValidColumn))
                for (var column = 0; column < _columns.Length; column++) _columns[column] = columns[column];
        }
        // A drag of the slider changes the size many times; the file is written once, after it.
        _save = new DispatcherTimer(TimeSpan.FromMilliseconds(400), DispatcherPriority.Background, (_, _) => Save()) { IsEnabled = false };
        ShowCommand = new RelayCommand<ResourceListForm>(form => Size = form switch
        {
            ResourceListForm.List => UsualList,
            ResourceListForm.Details => UsualDetails,
            _ => UsualThumbnails
        });
    }

    public IRelayCommand<ResourceListForm> ShowCommand { get; }
    /// <summary>The form, the size or a column width changed: the list has to be laid out again.</summary>
    public event EventHandler? LayoutChanged;
    public event EventHandler? SortChanged;

    public double Size
    {
        get => _size;
        set
        {
            if (double.IsNaN(value) || !SetProperty(ref _size, Math.Clamp(value, 0, MaximumSize))) return;
            OnPropertyChanged(nameof(Form));
            OnPropertyChanged(nameof(IsList));
            OnPropertyChanged(nameof(IsDetails));
            OnPropertyChanged(nameof(IsThumbnails));
            Changed();
        }
    }

    public ResourceListForm Form => _size < DetailsFrom ? ResourceListForm.List :
        _size < ThumbnailsFrom ? ResourceListForm.Details : ResourceListForm.Thumbnails;
    public bool IsList => Form == ResourceListForm.List;
    public bool IsDetails => Form == ResourceListForm.Details;
    public bool IsThumbnails => Form == ResourceListForm.Thumbnails;

    /// <summary>The side of a resource's picture or icon, which grows all the way inside each form.</summary>
    public double PictureSide => Math.Round(Form switch
    {
        ResourceListForm.List => 16 + 8 * _size / DetailsFrom,
        ResourceListForm.Details => 20 + 28 * (_size - DetailsFrom) / (ThumbnailsFrom - DetailsFrom),
        _ => 64 + 192 * (_size - ThumbnailsFrom) / (MaximumSize - ThumbnailsFrom)
    });

    public double ColumnWidth(ResourceListColumn column) => _columns[(int)column];
    public void SetColumnWidth(ResourceListColumn column, double width)
    {
        width = Math.Clamp(width, MinimumColumn, MaximumColumn);
        if (_columns[(int)column] == width) return;
        _columns[(int)column] = width;
        Changed();
    }

    /// <summary>The column the list is ordered by; null keeps the order the resources came in.</summary>
    public ResourceListColumn? SortColumn { get; private set; }
    public bool SortDescending { get; private set; }

    public void SortBy(ResourceListColumn column)
    {
        SortDescending = SortColumn == column && !SortDescending;
        SortColumn = column;
        SortChanged?.Invoke(this, EventArgs.Empty);
    }

    public IReadOnlyList<T> Sorted<T>(IReadOnlyList<T> resources) where T : class
    {
        if (SortColumn is not { } column) return resources;
        var rows = resources.Select(resource => (Resource: resource, Row: ResourceListRow.From(resource)));
        var order = StringComparer.CurrentCultureIgnoreCase;
        var sorted = SortDescending
            ? rows.OrderByDescending(item => item.Row.Text(column), order)
            : rows.OrderBy(item => item.Row.Text(column), order);
        return sorted.ThenBy(item => item.Row.Name, order).ThenBy(item => item.Row.Path, order)
            .Select(item => item.Resource).ToArray();
    }

    private static bool ValidColumn(double width) => width is >= MinimumColumn and <= MaximumColumn;

    private void Changed()
    {
        LayoutChanged?.Invoke(this, EventArgs.Empty);
        _save.Stop();
        _save.Start();
    }

    private void Save()
    {
        _save.Stop();
        ResourceListSettings.Save(_window, new(_size, [.. _columns]));
    }

    public void Dispose()
    {
        if (_save.IsEnabled) Save();
    }
}
