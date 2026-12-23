using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Windows;

/// <summary>#327: says what the compiler for shader functions is and where it comes from, and gets it after a click. Closes with true when it is there.</summary>
public sealed class ShaderCheckCompilerWindow : Window
{
    private readonly LocalizationService _text = LocalizationService.Shared;
    private readonly CancellationTokenSource _cancel = new();
    private readonly ProgressBar _progress = new() { Name = "ShaderCompilerProgress", Minimum = 0, Maximum = 1, IsVisible = false };
    private readonly TextBlock _message = new() { Name = "ShaderCompilerMessage", TextWrapping = TextWrapping.Wrap, IsVisible = false };
    private readonly Button _download, _choose, _close;
    private bool _closed;

    public ShaderCheckCompilerWindow()
    {
        var file = ShaderCheckCompiler.File;
        Title = _text.Get("NodePacks.Compiler.Title");
        Width = 620;
        SizeToContent = SizeToContent.Height;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        _close = new() { Name = "ShaderCompilerCancel", Content = _text.Get("NodePacks.Compiler.NotNow"), IsCancel = true, IsDefault = true };
        _download = new() { Name = "ShaderCompilerDownload", Content = _text.Get("NodePacks.Compiler.Download") };
        _choose = new() { Name = "ShaderCompilerChoose", Content = _text.Get("NodePacks.Compiler.Choose") };
        var license = new Button { Name = "ShaderCompilerLicense", Content = _text.Get("NodePacks.Compiler.OpenLicense") };
        _close.Click += (_, _) => Close(false);
        _download.Click += async (_, _) => await GetAsync(() => ShaderCheckCompilerDownload.RunAsync(new Progress<double>(value => _progress.Value = value), _cancel.Token));
        _choose.Click += async (_, _) => await ChooseAsync();
        license.Click += (_, _) => AppUpdateService.OpenReleasePage(ShaderCheckCompiler.LicenseAddress);

        var facts = new Grid { ColumnDefinitions = new("Auto,*"), RowSpacing = 6, ColumnSpacing = 12 };
        void Fact(string name, string value)
        {
            var row = facts.RowDefinitions.Count;
            facts.RowDefinitions.Add(new(GridLength.Auto));
            var label = new TextBlock { Text = _text.Get(name) };
            label.Classes.Add("editor-label");
            var said = new SelectableTextBlock { Text = value, TextWrapping = TextWrapping.Wrap };
            Grid.SetRow(label, row); Grid.SetRow(said, row); Grid.SetColumn(said, 1);
            facts.Children.Add(label); facts.Children.Add(said);
        }
        static string Size(long bytes) => (bytes / 1e6).ToString("0.0", System.Globalization.CultureInfo.InvariantCulture);
        Fact("NodePacks.Compiler.Program", $"{ShaderCheckCompiler.Product} {ShaderCheckCompiler.Version}");
        Fact("NodePacks.Compiler.Publisher", ShaderCheckCompiler.Publisher);
        Fact("NodePacks.Compiler.From", _text.Get("NodePacks.Compiler.FromValue", file.Address, Size(file.Size)));
        Fact("NodePacks.Compiler.Folder", _text.Get("NodePacks.Compiler.FolderValue", ShaderCheckCompiler.Folder, Size(file.LibrarySize)));
        Fact("NodePacks.Compiler.License", _text.Get("NodePacks.Compiler.LicenseValue"));
        Content = new StackPanel
        {
            Margin = new Avalonia.Thickness(20), Spacing = 12,
            Children =
            {
                new TextBlock { Text = _text.Get("NodePacks.Compiler.Purpose"), TextWrapping = TextWrapping.Wrap },
                facts, license, _progress, _message,
                new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, Children = { _close, _download, _choose } }
            }
        };
        Closed += (_, _) => { _closed = true; _cancel.Cancel(); };
    }

    private async Task ChooseAsync()
    {
        IReadOnlyList<IStorageFile> files = [];
        try
        {
            files = await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions { Title = _text.Get("NodePacks.Compiler.Choose"), AllowMultiple = false,
                FileTypeFilter = [new("ZIP") { Patterns = ["*.zip"] }] });
        }
        catch (Exception error) { Say(HandlerFailure.Report(this, error, "Node packs")); }
        if (files.Count == 1 && files[0].TryGetLocalPath() is { } path) await UseFileAsync(path);
    }

    internal Task UseFileAsync(string path) => GetAsync(async () =>
    {
        await using var zip = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
        await ShaderCheckCompilerDownload.UseFileAsync(zip);
    });

    private async Task GetAsync(Func<Task> get)
    {
        _download.IsEnabled = _choose.IsEnabled = _message.IsVisible = false;
        _progress.Value = 0;
        _progress.IsVisible = true;
        _close.Content = _text.Get("NodePacks.Compiler.Cancel");
        try
        {
            await get();
            if (!_closed) Close(true);
        }
        catch (OperationCanceledException) when (_closed) { }
        catch (Exception error) when (error is HttpRequestException or IOException or UnauthorizedAccessException or InvalidDataException)
        {
            if (_closed) return;
            HandlerFailure.Report(this, error, "Node packs");
            Say(error is InvalidDataException ? _text.Get("NodePacks.Compiler.Wrong")
                : error is HttpRequestException ? _text.Get("NodePacks.Compiler.Failed", error.Message, ShaderCheckCompiler.File.Address)
                : _text.Get("NodePacks.Compiler.NotKept", error.Message));
        }
        finally
        {
            _download.IsEnabled = _choose.IsEnabled = true;
            _progress.IsVisible = false;
            _close.Content = _text.Get("NodePacks.Compiler.NotNow");
        }
    }

    private void Say(string message)
    {
        _message.Text = message;
        _message.Foreground = this.FindResource("EffectErrorBrush") as IBrush ?? Brushes.Red;
        _message.IsVisible = true;
    }
}
