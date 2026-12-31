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
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Views.Windows;

/// <summary>#400, #425 (docs/design/fluid-images.md section 1): a fluid or a Procedural Texture of the open effect as a sheet or as files.</summary>
public sealed class WritePicturesWindow : Window
{
    private readonly GraphWorkspaceViewModel _graph;
    private readonly MainViewModel _main;
    private readonly GraphSnapshot _effect;
    private readonly GraphNodeSnapshot _source;
    private readonly bool _texture;
    private bool _still, _asking;
    private readonly StackPanel _form = new() { Spacing = 6 };
    private readonly TextBox _name = new();
    private readonly ComboBox _output = new(), _view = new(), _alpha = new();
    private readonly NumericUpDown _width = Whole(PictureSequenceSettings.MinimumSize, PictureSequenceSettings.MaximumSize),
        _height = Whole(PictureSequenceSettings.MinimumSize, PictureSequenceSettings.MaximumSize),
        _frames = Whole(1, PictureSequenceSettings.MaximumFiles), _seconds = Time(0.1m), _start = Time(0);
    private readonly CheckBox _loop = new(), _empty = new(), _replace = new();
    private readonly TextBlock _summary = new() { TextWrapping = TextWrapping.Wrap }, _status = new() { TextWrapping = TextWrapping.Wrap };
    private readonly ProgressBar _progress = new() { Minimum = 0, Maximum = 1, IsVisible = false };
    private readonly Button _write = new(), _close = new(), _open = new() { IsVisible = false };
    private readonly Func<string?, Task<string?>> _pickFolder;
    private static string? _lastFolder; // where the user wrote last, for a card that has no pictures yet
    private string? _sheet;
    private CancellationTokenSource? _running;

    /// <summary>The node as it is now, if pictures can be written from it.</summary>
    public static GraphNodeSnapshot? Source(GraphWorkspaceViewModel graph, Guid node) =>
        graph.Nodes.FirstOrDefault(item => item.Id == node) is { } card && !PictureWriting.Supports(card.BaseDefinition.Kind) ? null : Find(graph, node);

    private static GraphNodeSnapshot? Find(GraphWorkspaceViewModel graph, Guid node)
    {
        try { return PictureWriting.Find(graph.Document.CreateSnapshot(), node); }
        catch (ArgumentException) { return null; }
    }

    /// <summary>The entries of a card's context menu; none for a card without pictures.</summary>
    public static IEnumerable<MenuItem> MenuItems(Control owner, GraphWorkspaceViewModel graph, Guid node)
    {
        if (Source(graph, node) is not { } source) yield break;
        MenuItem Item(string name, string text, bool again)
        {
            var item = new MenuItem { Name = name, Header = T(text) };
            item.Click += (_, _) => Open(owner, graph, node, again);
            return item;
        }
        yield return Item("WritePictures", "Menu", false);
        if (PictureWriting.CanRepeat(source)) yield return Item("WritePicturesAgain", "Again", true);
    }

    /// <summary>Opens the window for the effect as it is now. Again: it writes at once, with the settings of the last time.</summary>
    public static void Open(Control owner, GraphWorkspaceViewModel graph, Guid node, bool again = false)
    {
        if (TopLevel.GetTopLevel(owner) is not Window window) return;
        var main = window.DataContext as MainViewModel ?? (window.Owner as Window)?.DataContext as MainViewModel;
        if (main is not null && Source(graph, node) is not null) _ = new WritePicturesWindow(graph, node, main, again).ShowDialog(window);
    }

    /// <param name="pickFolder">For tests: the folder that the user chooses, from the folder the dialog opens in.</param>
    public WritePicturesWindow(GraphWorkspaceViewModel graph, Guid source, MainViewModel main, bool again = false, Func<string?, Task<string?>>? pickFolder = null)
    {
        _pickFolder = pickFolder ?? PickFolderAsync;
        (_graph, _main) = (graph, main);
        _effect = graph.Document.CreateSnapshot();
        var node = _source = PictureWriting.Find(_effect, source);
        _texture = PictureWriting.IsTexture(node.Kind);
        var start = PictureWriting.Settings(node);
        again &= PictureWriting.CanRepeat(node);
        // The steps of a picture that repeats (#542) can take seconds: its answer comes later.
        _asking = _texture && ProceduralResourceSchema.ReadEffective(node).Repeat is not null;
        var problem = _texture && !_asking ? AskWhetherItMoves() : null;
        Title = T("Title", node.Name);
        Width = 480;
        MinWidth = 380;
        SizeToContent = SizeToContent.Height;
        MaxHeight = 760;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;

        _name.Text = start.Name;
        _output.ItemsSource = new[] { T("Output.Sheet"), T("Output.Files") };
        _alpha.ItemsSource = new[] { T("Alpha.Straight"), T("Alpha.Premultiplied") };
        IReadOnlyList<FluidPictureView> views = _texture ? [] : FluidPictures.Views(node);
        _view.ItemsSource = views.Select(view => T("View." + view)).ToArray();
        _view.IsEnabled = views.Count > 1;
        (_output.SelectedIndex, _alpha.SelectedIndex) = ((int)start.Output, (int)start.Alpha);
        _view.SelectedIndex = _texture ? -1 : PictureCardSettings.Read(node)?.View is { } last && views.Contains(last) ? views.ToList().IndexOf(last) : 0;
        (_width.Value, _height.Value, _frames.Value) = (start.Width, start.Height, start.Frames);
        (_seconds.Value, _start.Value) = ((decimal)start.Seconds, (decimal)start.Start);
        _loop.Content = T("Loop");
        _loop.IsChecked = start.Loop;
        ToolTip.SetTip(_loop, T(_texture ? "Texture.Loop.Hint" : "Loop.Hint"));
        if (!_texture) ToolTip.SetTip(_start, T("Start.Hint"));
        _empty.Content = T("EmptyTile");
        _empty.IsChecked = start.EmptyTile;
        ToolTip.SetTip(_empty, T("EmptyTile.Hint"));
        ToolTip.SetTip(_alpha, T("Alpha.Hint"));
        _replace.Content = T("Replace");
        _replace.IsChecked = again || PictureWriting.CanRepeat(node);
        // A picture that does not change with time is one frame.
        void Moves() { foreach (var control in new Control[] { _frames, _seconds, _loop, _empty }) control.IsEnabled = !_still; }
        Moves();

        var size = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto,*"), ColumnSpacing = 6 };
        var by = new TextBlock { Text = "x", VerticalAlignment = VerticalAlignment.Center };
        Grid.SetColumn(by, 1);
        Grid.SetColumn(_height, 2);
        size.Children.AddRange([_width, by, _height]);
        var advanced = new Expander { Header = T("Advanced"), HorizontalAlignment = HorizontalAlignment.Stretch, Content = Row("Alpha", _alpha) };

        string Hint() => _texture ? string.Join(Environment.NewLine, new[] { "Hint.Texture", _still ? "Hint.Still" : null,
            PictureWriting.HasWiredInputs(_effect, node.Id) ? "Hint.Wired" : null }.OfType<string>().Select(key => T(key))) : T(FluidPictures.LitBy(node) switch
        {
            Fluid3DLightSource.Scene => "Hint.SceneLight",
            Fluid3DLightSource.Own => "Hint.OwnLight",
            _ => "Hint"
        });
        var hint = Muted(Hint());
        _summary.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        _form.Children.AddRange([hint, Row("Name", _name), Row("Output", _output), Row("Size", size, _width),
            Row("Frames", _frames), Row("Seconds", _seconds), Row("Start", _start)]);
        if (!_texture) _form.Children.Add(Row("View", _view));
        _form.Children.AddRange([_loop, _empty, _replace, advanced, _summary]);
        AutomationProperties.SetName(_height, T("Size"));

        _write.Content = T("Write");
        _write.Name = "WritePictures";
        _write.Classes.Add("editor-action");
        _write.Classes.Add("transport-primary");
        _write.IsDefault = true;
        _write.Click += async (_, _) => await WriteAsync(views);
        _open.Content = T("Open");
        _open.Name = "OpenPictures";
        _open.Classes.Add("editor-action");
        ToolTip.SetTip(_open, T("Open.Hint"));
        _open.Click += async (_, _) => await OpenSheetAsync();
        _close.Classes.Add("editor-action");
        _close.IsCancel = true;
        _close.Click += (_, _) => { if (_running is { } running) running.Cancel(); else Close(); };
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right, Spacing = 8, Children = { _close, _open, _write } };
        Content = new ScrollViewer
        {
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled,
            Content = new StackPanel { Margin = new Thickness(16), Spacing = 10, Children = { _form, _progress, _status, buttons } }
        };
        foreach (var number in new[] { _width, _height, _frames, _seconds, _start }) number.ValueChanged += (_, _) => Summarise();
        _output.SelectionChanged += (_, _) => Summarise();
        _loop.IsCheckedChanged += (_, _) => Summarise();
        _empty.IsCheckedChanged += (_, _) => Summarise();
        Closing += (_, _) => _running?.Cancel();
        Running(false);
        Summarise();
        if (!Ready) Say(T("NoEngine"), error: true);
        else if (_asking) _ = AnswerAsync();
        else if (problem is not null) Say(problem, error: true);
        else if (again) Opened += async (_, _) => await WriteAsync(views);

        async Task AnswerAsync()
        {
            Say(T("Texture.Working", 0));
            problem = await Task.Run(AskWhetherItMoves);
            _asking = false;
            Moves();
            hint.Text = Hint();
            Say(problem ?? "", error: problem is not null);
            Summarise();
            if (problem is null && again && IsVisible) await WriteAsync(views);
        }
    }

    // Sets _still, or says why there is no answer.
    private string? AskWhetherItMoves()
    {
        try { _still = !ProceduralPictures.UsesTime(PictureWriting.WithLines(_effect, _source)); }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException or IOException or DllNotFoundException or
            EntryPointNotFoundException or BadImageFormatException) { return MessageLocalization.Error(ex.Message); }
        return null;
    }

    // The editor draws a texture itself.
    private bool Ready => _texture || _main.PreviewAssets.AnyDrawsPictureSequences;

    private PictureSequenceSettings Settings() => PictureWriting.Settings(_source) with
    {
        Name = _name.Text ?? "", Output = (PictureOutput)_output.SelectedIndex, Width = (int)(_width.Value ?? 0), Height = (int)(_height.Value ?? 0),
        Frames = (int)(_frames.Value ?? 0), Seconds = (double)(_seconds.Value ?? 0), Start = (double)(_start.Value ?? 0),
        Loop = _loop.IsChecked == true, EmptyTile = _empty.IsChecked == true, Alpha = (PictureAlpha)_alpha.SelectedIndex
    };

    private void Summarise()
    {
        try
        {
            var settings = Settings();
            if (_still) settings = ProceduralPictures.Effective(settings, usesTime: false);
            settings.Validate();
            if (!_texture) FluidPictures.Steps(settings);
            var rate = settings.FramesPerSecond.ToString("0.##", CultureInfo.CurrentCulture);
            var (columns, rows) = settings.Layout();
            _summary.Text = settings.Output == PictureOutput.Sheet
                ? T("Summary.Sheet", rate, columns, rows, columns * settings.Width, rows * settings.Height) : T("Summary.Files", rate, settings.Frames);
            _write.IsEnabled = !_asking;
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
        if (!Ready) { Say(T("NoEngine"), error: true); return; }
        // Each time the user says where to: a connected engine's project is not always where a team keeps its source files (#450).
        string? folder;
        _form.IsEnabled = _write.IsEnabled = false;
        try
        {
            folder = await _pickFolder(new[] { _graph.PictureFolder(_source), _lastFolder }.FirstOrDefault(Directory.Exists));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or NotSupportedException or InvalidOperationException)
        {
            Say(MessageLocalization.Error(ex.Message), error: true);
            return;
        }
        finally { _form.IsEnabled = _write.IsEnabled = true; }
        if (folder is null) return;
        if (!Path.IsPathFullyQualified(folder)) { Say(T("NoFolder"), error: true); return; }
        using var running = _running = new CancellationTokenSource();
        _sheet = null;
        Running(true);
        var working = _texture ? "Texture.Working" : "Working";
        Say(T(working, 0));
        try
        {
            var progress = new Progress<double>(value =>
            {
                if (_running != running) return;
                _progress.Value = value;
                Say(T(working, (int)(value * 100)));
            });
            var request = new PictureWriteRequest(_source.Id, Settings(), folder, _replace.IsChecked == true, _texture ? null : views[_view.SelectedIndex]);
            var result = await PictureWriting.WriteAsync(_effect, request, _main.PreviewAssets, null, progress, running.Token);
            _running = null;
            _graph.KeepPictureSettings(request);
            _lastFolder = folder;
            // The next click on Write replaces what this one wrote.
            _replace.IsChecked = true;
            var written = result.Pictures.Description;
            var lines = new List<string>
            {
                T("Done", result.Pictures.Files.Count == 1 ? result.Pictures.Files[0] : result.Pictures.DescriptionFile)
            };
            if (written.WidthMetres > 0) lines.Add(T("Sprite", Number(written.WidthMetres), Number(written.HeightMetres)));
            if (written.Brightness > 1) lines.Add(T("Brightness", Number(written.Brightness)));
            if (result.Pictures.CutAtEdge) lines.Add(T("Cut"));
            if (result.MovedToOrigin) lines.Add(T("Moved"));
            if (result.NoAlpha) lines.Add(T("NoAlpha"));
            if (result.CutValues) lines.Add(T("CutValues"));
            if (written is { Output: PictureOutput.Sheet, Alpha: PictureAlpha.Straight })
            {
                _sheet = result.Pictures.DescriptionFile;
                // The sprite editor shows these pictures already: it gets the new ones, and its timing stays.
                if (_main.SpriteEditorPane?.Opened is { } editor && editor.Shows(_sheet))
                    lines.Add(editor.TrackFor(_sheet) == PictureTrack.Kept ? Opening(editor.OpenPictures(_sheet), written.Frames) : T("TrackWaits"));
            }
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

    private static string Opening(PictureTrack track, int frames) => track switch
    {
        PictureTrack.Kept => T("Opened.Kept"),
        PictureTrack.Changed => T("Opened.Changed", frames),
        _ => T("Opened", frames)
    };

    private async Task OpenSheetAsync()
    {
        if (_sheet is not { } sheet) return;
        try
        {
            if (_main.SpriteEditorPane is not { } pane) { Say(T("NoSpriteEditor"), error: true); return; }
            // Another animation that is being edited there is not thrown away without a question.
            if (pane.Opened is { } editor && editor.TrackFor(sheet) is null && !await Sprite.SpriteEditorView.ConfirmNewTrack(this, editor.Frames.Count)) return;
            _main.OpenPicturesInSpriteEditor(sheet);
            Close();
        }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException or IOException or
            UnauthorizedAccessException or NotSupportedException) { Say(MessageLocalization.Error(ex.Message), error: true); }
    }

    private void Running(bool running)
    {
        _open.IsVisible = !running && _sheet is not null;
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

    // Null: the user closed the dialog. "": a place without a path on this computer.
    private async Task<string?> PickFolderAsync(string? start)
    {
        var folders = await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
        {
            Title = T("Folder"),
            SuggestedStartLocation = start is null ? null : await StorageProvider.TryGetFolderFromPathAsync(start)
        });
        return folders.Count == 0 ? null : folders[0].TryGetLocalPath() ?? "";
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
        { Minimum = least, Maximum = most, Increment = 1, FormatString = "0", ShowButtonSpinner = false };
    private static NumericUpDown Time(decimal least) => new()
        { Minimum = least, Maximum = (decimal)PictureSequenceSettings.MaximumSeconds, Increment = 0.5m, FormatString = "0.0##", ShowButtonSpinner = false };
    private static string Number(double value) => value.ToString("0.###", CultureInfo.CurrentCulture);
    private static string T(string key, params object[] values) => LocalizationService.Shared.Get("WritePictures." + key, values);
}
