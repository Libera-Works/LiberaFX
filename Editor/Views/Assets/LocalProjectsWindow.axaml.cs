using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Platform.Storage;
using LiberaFx.Services;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views;
using System.Text.Json;

namespace LiberaFx.Views.Assets;

public partial class LocalProjectsWindow : UserControl
{
    private MainViewModel? _main;
    private CancellationTokenSource? _load;
    private IReadOnlyList<LocalProjectAsset> _assets = [];
    private bool _closed;
    private static string SettingsFile => Path.Combine(AppDataDirectory.Root, "LiberaFx", "local-project-folder.json");

    public LocalProjectsWindow()
    {
        InitializeComponent();
        LanguageTexts.Follow(this, () => Status.Text = _statusText());
        AttachedToVisualTree += async (_, _) =>
        {
            _closed = false;
            try
            {
                Folder.Text = File.Exists(SettingsFile)
                    ? JsonSerializer.Deserialize<string>(await File.ReadAllTextAsync(SettingsFile))
                    : Path.Combine(AppContext.BaseDirectory, "Assets", "Samples");
                await RefreshAsync();
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException)
            { Say(() => e.Message); }
        };
        DetachedFromVisualTree += (_, _) =>
        {
            _closed = true;
            _load?.Cancel();
        };
    }

    public LocalProjectsWindow(MainViewModel main) : this() => _main = main;

    // Written again in a new language.
    private Func<string> _statusText = static () => "";
    private void Say(Func<string> status)
    {
        _statusText = status;
        Status.Text = status();
    }

    private async void OnChooseFolder(object? sender, RoutedEventArgs e)
    {
        try
        {
            if (TopLevel.GetTopLevel(this) is not { StorageProvider: { } storage }) return;
            var folders = await storage.OpenFolderPickerAsync(new FolderPickerOpenOptions
            {
                Title = LocalizationService.Shared.Get("Library.ChooseFolder"), AllowMultiple = false
            });
            if (_closed || folders.FirstOrDefault()?.TryGetLocalPath() is not { } path) return;
            Folder.Text = path;
            Directory.CreateDirectory(Path.GetDirectoryName(SettingsFile)!);
            await WholeFile.WriteAsync(SettingsFile, System.Text.Encoding.UTF8.GetBytes(JsonSerializer.Serialize(path)));
            await RefreshAsync();
        }
        catch (OperationCanceledException) { }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        { Say(() => exception.Message); }
        catch (Exception exception)
        { var failure = HandlerFailure.Report(this, exception, "Library"); Say(() => failure); }
    }

    private async Task RefreshAsync()
    {
        if (_closed || Folder is null || Recursive is null || string.IsNullOrEmpty(Folder.Text)) return;
        _load?.Cancel();
        var source = new CancellationTokenSource();
        _load = source;
        var cancellation = source.Token;
        var path = Folder.Text;
        var recursive = Recursive.IsChecked == true;
        _assets = [];
        Filter();
        Say(static () => LocalizationService.Shared.Get("Library.Loading"));
        try
        {
            var page = await Task.Run(() => LocalProjectCatalog.Read(path, recursive, cancellation), cancellation);
            if (_closed || cancellation.IsCancellationRequested) return;
            _assets = page.Assets;
            Filter();
            var count = _assets.Count;
            Say(() => LocalizationService.Shared.Get(page.Truncated ? "Library.Truncated" : "Library.Count", count));
        }
        catch (OperationCanceledException) { } // superseded by a newer request, or the view closed: nothing to report
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or ArgumentException)
        { if (!_closed) Say(() => exception.Message); }
        catch (Exception exception)
        { if (!_closed) { var failure = HandlerFailure.Report(this, exception, "Library"); Say(() => failure); } }
        finally
        {
            if (ReferenceEquals(_load, source)) _load = null;
            source.Dispose();
        }
    }

    private void Filter()
    {
        var query = Query.Text ?? "";
        Projects.ItemsSource = _assets.Where(asset => asset.Name.Contains(query, StringComparison.OrdinalIgnoreCase) ||
            asset.Path.Contains(query, StringComparison.OrdinalIgnoreCase)).ToArray();
    }
    private void OnQueryChanged(object? sender, TextChangedEventArgs e) { if (Projects is not null) Filter(); }
    private async void OnRefresh(object? sender, RoutedEventArgs e) => await RefreshAsync();
    private async void OnRecursiveChanged(object? sender, RoutedEventArgs e) => await RefreshAsync();
    private async void OnOpenProject(object? sender, RoutedEventArgs e)
    {
        if (_main is not null && Projects.SelectedItem is LocalProjectAsset asset)
        {
            try { await _main.OpenProjectPathAsync(asset.Path); }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidOperationException or ArgumentException)
            { Say(() => exception.Message); }
        }
    }
}
