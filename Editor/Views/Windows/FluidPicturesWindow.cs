using System.Globalization;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Views.Windows;

/// <summary>#400 (docs/design/fluid-images.md section 1): one fluid of the open effect as a sheet or as files.</summary>
public sealed class FluidPicturesWindow : Window
{
    private readonly GraphSnapshot _effect;
    private readonly Guid _fluid;
    private readonly PreviewAssetStore _engine;
    private readonly StackPanel _form = new() { Spacing = 6 };
    private readonly TextBox _name = new(), _folder = new();
    private readonly ComboBox _output = new(), _view = new(), _alpha = new();
    private readonly NumericUpDown _width = Whole(PictureSequenceSettings.MinimumSize, PictureSequenceSettings.MaximumSize),
        _height = Whole(PictureSequenceSettings.MinimumSize, PictureSequenceSettings.MaximumSize),
        _frames = Whole(1, PictureSequenceSettings.MaximumFiles), _seconds = Time(0.1m), _start = Time(0);
    private readonly CheckBox _loop = new(), _replace = new();
    private readonly TextBlock _summary = new() { TextWrapping = TextWrapping.Wrap }, _status = new() { TextWrapping = TextWrapping.Wrap };
    private readonly ProgressBar _progress = new() { Minimum = 0, Maximum = 1, IsVisible = false };
    private readonly Button _write = new(), _close = new();
    private CancellationTokenSource? _running;

    /// <summary>The entry of a fluid card's context menu.</summary>
    public static MenuItem CreateMenuItem(Control owner, GraphWorkspaceViewModel graph, Guid fluid, bool inGroup)
    {
        var item = new MenuItem { Name = "WriteFluidPictures", Header = T("Menu") };
        if (inGroup)
        {
            item.IsEnabled = false;
            ToolTip.SetTip(item, T("MenuInGroup"));
            ToolTip.SetShowOnDisabled(item, true);
        }
        item.Click += (_, _) =>
        {
            if (TopLevel.GetTopLevel(owner) is not Window window) return;
            var main = window.DataContext as MainViewModel ?? (window.Owner as Window)?.DataContext as MainViewModel;
            // The effect as it is now, not as it was when the card was built.
            if (main is not null) _ = new FluidPicturesWindow(graph, fluid, main.PreviewAssets).ShowDialog(window);
        };
        return item;
    }

    public FluidPicturesWindow(GraphWorkspaceViewModel graph, Guid fluid, PreviewAssetStore engine)
    {
        _effect = graph.Document.CreateSnapshot();
        _fluid = fluid;
        _engine = engine;
        var node = FluidPictures.Find(_effect, fluid);
        var start = new PictureSequenceSettings();
        Title = T("Title", node.Name);
        Width = 480;
        MinWidth = 380;
        SizeToContent = SizeToContent.Height;
        MaxHeight = 760;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;

        _name.Text = node.Name;
        _folder.Text = graph.PictureFolder() ?? "";
        _output.ItemsSource = new[] { T("Output.Sheet"), T("Output.Files") };
        _alpha.ItemsSource = new[] { T("Alpha.Straight"), T("Alpha.Premultiplied") };
        var views = FluidPictures.Views(node);
        _view.ItemsSource = views.Select(view => T("View." + view)).ToArray();
        _view.IsEnabled = views.Count > 1;
        _output.SelectedIndex = _alpha.SelectedIndex = _view.SelectedIndex = 0;
        (_width.Value, _height.Value, _frames.Value) = (start.Width, start.Height, start.Frames);
        (_seconds.Value, _start.Value) = ((decimal)start.Seconds, (decimal)start.Start);
        _loop.Content = T("Loop");
        ToolTip.SetTip(_loop, T("Loop.Hint"));
        ToolTip.SetTip(_start, T("Start.Hint"));
        ToolTip.SetTip(_alpha, T("Alpha.Hint"));
        _replace.Content = T("Replace");

        var browse = new Button { Content = T("Browse") };
        browse.Classes.Add("editor-action");
        browse.Click += async (_, _) => await BrowseAsync();
        var folder = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 6 };
        folder.Children.Add(_folder);
        Grid.SetColumn(browse, 1);
        folder.Children.Add(browse);
        var size = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto,*"), ColumnSpacing = 6 };
        var by = new TextBlock { Text = "x", VerticalAlignment = VerticalAlignment.Center };
        Grid.SetColumn(by, 1);
        Grid.SetColumn(_height, 2);
        size.Children.AddRange([_width, by, _height]);
        var advanced = new Expander { Header = T("Advanced"), HorizontalAlignment = HorizontalAlignment.Stretch, Content = Row("Alpha", _alpha) };

        var hint = Muted(T(FluidPictures.LitBy(node) switch
        {
            Fluid3DLightSource.Scene => "Hint.SceneLight",
            Fluid3DLightSource.Own => "Hint.OwnLight",
            _ => "Hint"
        }));
        _summary.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        _form.Children.AddRange([hint, Row("Name", _name), Row("Folder", folder, _folder), Row("Output", _output), Row("Size", size, _width),
            Row("Frames", _frames), Row("Seconds", _seconds), Row("Start", _start), Row("View", _view), _loop, _replace, advanced, _summary]);
        AutomationProperties.SetName(_height, T("Size"));

        _write.Content = T("Write");
        _write.Name = "WritePictures";
        _write.Classes.Add("editor-action");
        _write.Classes.Add("transport-primary");
        _write.IsDefault = true;
        _write.Click += async (_, _) => await WriteAsync(views);
        _close.Classes.Add("editor-action");
        _close.IsCancel = true;
        _close.Click += (_, _) => { if (_running is { } running) running.Cancel(); else Close(); };
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right, Spacing = 8, Children = { _close, _write } };
        Content = new ScrollViewer
        {
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled,
            Content = new StackPanel { Margin = new Thickness(16), Spacing = 10, Children = { _form, _progress, _status, buttons } }
        };
        foreach (var number in new[] { _width, _height, _frames, _seconds, _start }) number.ValueChanged += (_, _) => Summarise();
        _output.SelectionChanged += (_, _) => Summarise();
        _loop.IsCheckedChanged += (_, _) => Summarise();
        Closing += (_, _) => _running?.Cancel();
        Running(false);
        Summarise();
        if (!engine.AnyDrawsPictureSequences) Say(T("NoEngine"), error: true);
    }

    private PictureSequenceSettings Settings() => new()
    {
        Name = _name.Text ?? "", Output = (PictureOutput)_output.SelectedIndex, Width = (int)(_width.Value ?? 0), Height = (int)(_height.Value ?? 0),
        Frames = (int)(_frames.Value ?? 0), Seconds = (double)(_seconds.Value ?? 0), Start = (double)(_start.Value ?? 0),
        Loop = _loop.IsChecked == true, Alpha = (PictureAlpha)_alpha.SelectedIndex
    };

    private void Summarise()
    {
        try
        {
            var settings = Settings();
            settings.Validate();
            FluidPictures.Steps(settings);
            var rate = settings.FramesPerSecond.ToString("0.##", CultureInfo.CurrentCulture);
            var (columns, rows) = settings.Layout();
            _summary.Text = settings.Output == PictureOutput.Sheet
                ? T("Summary.Sheet", rate, columns, rows, columns * settings.Width, rows * settings.Height) : T("Summary.Files", rate, settings.Frames);
            _write.IsEnabled = true;
        }
        catch (ArgumentException ex)
        {
            _summary.Text = MessageLocalization.Error(ex.Message);
            _write.IsEnabled = false;
        }
    }

    private async Task WriteAsync(IReadOnlyList<FluidPictureView> views)
    {
        if (_running is not null) return;
        if (!_engine.AnyDrawsPictureSequences) { Say(T("NoEngine"), error: true); return; }
        if (_folder.Text is not { Length: > 0 } folder || !Path.IsPathFullyQualified(folder)) { Say(T("NoFolder"), error: true); return; }
        using var running = _running = new CancellationTokenSource();
        Running(true);
        Say(T("Working", 0));
        try
        {
            var progress = new Progress<double>(value =>
            {
                if (_running != running) return;
                _progress.Value = value;
                Say(T("Working", (int)(value * 100)));
            });
            var result = await FluidPictures.WriteAsync(_effect, new(_fluid, Settings(), folder, _replace.IsChecked == true, views[_view.SelectedIndex]),
                _engine, null, progress, running.Token);
            _running = null;
            var written = result.Pictures.Description;
            var lines = new List<string>
            {
                T("Done", result.Pictures.Files.Count == 1 ? result.Pictures.Files[0] : result.Pictures.DescriptionFile),
                T("Sprite", Number(written.WidthMetres), Number(written.HeightMetres))
            };
            if (written.Brightness > 1) lines.Add(T("Brightness", Number(written.Brightness)));
            if (result.Pictures.CutAtEdge) lines.Add(T("Cut"));
            if (result.MovedToOrigin) lines.Add(T("Moved"));
            Say(string.Join(Environment.NewLine, lines));
        }
        catch (OperationCanceledException) { Say(T("Cancelled")); }
        catch (TimeoutException) { Say(T("Timeout"), error: true); }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException or IOException or
            UnauthorizedAccessException or NotSupportedException) { Say(MessageLocalization.Error(ex.Message), error: true); }
        finally
        {
            _running = null;
            Running(false);
        }
    }

    private void Running(bool running)
    {
        _form.IsEnabled = _write.IsEnabled = !running;
        _progress.IsVisible = running;
        _progress.Value = 0;
        _close.Content = T(running ? "Cancel" : "Close");
    }

    private void Say(string text, bool error = false)
    {
        _status.Text = text;
        _status.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension(error ? "EffectErrorBrush" : "EffectForegroundBrush"));
    }

    private async Task BrowseAsync()
    {
        try
        {
            var folders = await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions { Title = T("Folder") });
            if (folders.FirstOrDefault()?.TryGetLocalPath() is { } path) _folder.Text = path;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or NotSupportedException) { Say(ex.Message, error: true); }
    }

    private static Grid Row(string key, Control editor, Control? named = null)
    {
        var label = new TextBlock { Text = T(key), VerticalAlignment = VerticalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis };
        var row = new Grid { ColumnDefinitions = new ColumnDefinitions("150,*"), ColumnSpacing = 8 };
        row.Children.Add(label);
        editor.HorizontalAlignment = HorizontalAlignment.Stretch;
        Grid.SetColumn(editor, 1);
        row.Children.Add(editor);
        AutomationProperties.SetName(named ?? editor, T(key));
        return row;
    }

    private static TextBlock Muted(string text)
    {
        var block = new TextBlock { Text = text, TextWrapping = TextWrapping.Wrap };
        block.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        return block;
    }

    private static NumericUpDown Whole(int least, int most) => new()
        { Minimum = least, Maximum = most, Increment = 1, FormatString = "0", MinHeight = 26, ShowButtonSpinner = false };
    private static NumericUpDown Time(decimal least) => new()
        { Minimum = least, Maximum = (decimal)PictureSequenceSettings.MaximumSeconds, Increment = 0.5m, FormatString = "0.###", MinHeight = 26, ShowButtonSpinner = false };
    private static string Number(double value) => value.ToString("0.###", CultureInfo.CurrentCulture);
    private static string T(string key, params object[] values) => LocalizationService.Shared.Get("FluidPictures." + key, values);
}
