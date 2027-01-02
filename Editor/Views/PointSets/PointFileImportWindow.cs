using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.PointSets.Files;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Procedural;
using LiberaFx.Models.Appearance;

namespace LiberaFx.Views.PointSets;

/// <summary>
/// Asks about point files (#115) before they are read: the picture on the left shows the file as an effect will have it, with arrows and a box
/// of 1 m; the answers are on the right. Closes with true when the author imports.
/// </summary>
public sealed class PointFileImportWindow : Window
{
    private readonly ProceduralMeshPreviewView _picture = new() { Name = "PointFilePicture", FromFront = true, ShowAxis = false };
    private readonly TextBlock _summary = new() { Name = "PointFileSummary", TextWrapping = TextWrapping.Wrap };
    private readonly TextBlock _name = new() { FontWeight = FontWeight.SemiBold, VerticalAlignment = VerticalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis };
    private readonly TextBlock _axes = new() { TextWrapping = TextWrapping.Wrap };
    private readonly ComboBox _up = Choice("PointFileUp"), _front = Choice("PointFileFront"), _origin = Choice("PointFileOrigin"), _from = Choice("PointFilePointsFrom");
    private readonly NumericUpDown _unit = Number("PointFileUnit", .000000001m, 1000000000m, "0.0########"), _most = Number("PointFileMost", 1, PointFiles.MaxPoints, "0"),
        _count = Number("PointFileCount", 1, PointFiles.MaxPoints, "0"), _seed = Number("PointFileSeed", int.MinValue, int.MaxValue, "0");
    private readonly CheckBox _mirror = new() { Name = "PointFileMirror", VerticalAlignment = VerticalAlignment.Center };
    private readonly CheckBox _copy = new() { Name = "PointFileCopy" };
    private readonly Button _import = new() { Name = "PointFileImport", MinWidth = 92, IsDefault = true };
    private readonly Button _before = new() { Name = "PointFileBefore", Content = "◀" }, _next = new() { Name = "PointFileNext", Content = "▶" };
    private bool _showing;

    public PointFileImportWindow(PointFileImportViewModel model)
    {
        Model = model;
        var text = LocalizationService.Shared;
        Title = text.Get("PointSet.File.ImportTitle");
        (Width, Height, MinWidth, MinHeight) = (988, 620, 700, 460);
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        ShowInTaskbar = false;
        Bind(BackgroundProperty, new DynamicResourceExtension("EffectWindowBackgroundBrush"));
        _picture.Reference = (text.Get("PointSet.File.Right"), text.Get("PointSet.File.Up"), text.Get("PointSet.File.Front"));

        _up.ItemsSource = _front.ItemsSource = PointFileSettings.AxisNames.Select(name => name.ToUpperInvariant()).ToArray();
        _origin.ItemsSource = new[] { text.Get("PointSet.FileOrigin.File"), text.Get("PointSet.FileOrigin.Middle"), text.Get("PointSet.FileOrigin.Bottom") };
        _from.ItemsSource = new[] { text.Get("PointSet.FilePointsFrom.Vertices"), text.Get("PointSet.FilePointsFrom.Surface"), text.Get("PointSet.FilePointsFrom.Inside") };
        _up.SelectionChanged += (_, _) => Answer(settings => settings.WithUp(Axis(_up)));
        _front.SelectionChanged += (_, _) => Answer(settings => settings.WithFront(Axis(_front)));
        _origin.SelectionChanged += (_, _) => Answer(settings => settings with { Origin = (PointFileOrigin)Math.Max(0, _origin.SelectedIndex) });
        Controls.NumberDrag.OnChanged(_unit, () => Answer(settings => settings with { MetresPerUnit = (double)(_unit.Value ?? 1) }));
        Controls.NumberDrag.OnChanged(_most, () => Answer(settings => settings with { MostPoints = (int)(_most.Value ?? PointFileSettings.DefaultMostPoints) }));
        _from.SelectionChanged += (_, _) => Answer(settings => settings with { From = (PointFilePlaces)Math.Max(0, _from.SelectedIndex) });
        Controls.NumberDrag.OnChanged(_count, () => Answer(settings => settings with { Count = (int)(_count.Value ?? PointFileSettings.DefaultCount) }));
        Controls.NumberDrag.OnChanged(_seed, () => Answer(settings => settings with { Seed = (int)(_seed.Value ?? 0) }));
        _mirror.IsCheckedChanged += (_, _) => Answer(settings => settings with { Mirror = _mirror.IsChecked == true });
        _copy.IsCheckedChanged += (_, _) => Model.CopyIntoProject = _copy.IsChecked == true;
        _before.Click += (_, _) => Model.Index--;
        _next.Click += (_, _) => Model.Index++;

        var side = new StackPanel { Spacing = 8, Margin = new Thickness(14, 12) };
        side.Classes.Add("editor-inspector");
        var files = new Grid { ColumnDefinitions = new("*,Auto,Auto"), ColumnSpacing = 4 };
        files.Children.Add(_name);
        foreach (var (button, column, help) in new[] { (_before, 1, "PointSet.File.Before"), (_next, 2, "PointSet.File.Next") })
        {
            (button.Width, button.Height, button.MinHeight, button.Padding, button.IsVisible) = (InputSize.Height, InputSize.Height, InputSize.Height, new(0), Model.Files.Count > 1);
            button.HorizontalContentAlignment = HorizontalAlignment.Center;
            AutomationProperties.SetName(button, text.Get(help));
            ToolTip.SetTip(button, text.Get(help));
            Grid.SetColumn(button, column);
            files.Children.Add(button);
        }
        side.Children.Add(files);
        side.Children.Add(Muted(_axes));
        side.Children.Add(Row("PointSet.FileUp", _up));
        side.Children.Add(Row("PointSet.FileFront", _front));
        side.Children.Add(Row("PointSet.FileUnit", _unit));
        side.Children.Add(Units());
        side.Children.Add(Row("PointSet.FileMirror", _mirror));
        side.Children.Add(Row("PointSet.FileOrigin", _origin));
        side.Children.Add(Row("PointSet.FileMostPoints", _most));
        side.Children.Add(Row("PointSet.FilePointsFrom", _from));
        side.Children.Add(Row("PointSet.FileCount", _count));
        side.Children.Add(Row("PointSet.FileSeed", _seed));
        side.Children.Add(_summary);
        if (Model.Outside.Count > 0)
        {
            side.Children.Add(Muted(new TextBlock { Name = "PointFileOutside", TextWrapping = TextWrapping.Wrap, Text = text.Get("PointSet.File.Outside", string.Join(", ", Model.Outside.Take(3).Select(Path.GetFileName)) + (Model.Outside.Count > 3 ? " …" : "")) }));
            _copy.Content = new TextBlock { Text = text.Get("PointSet.File.Copy", PointFileCopy.Folder), TextWrapping = TextWrapping.Wrap };
            side.Children.Add(_copy);
        }

        _import.Content = Model.Files.Count == 1 ? text.Get("PointSet.File.Import") : text.Get("PointSet.File.ImportAll", Model.Files.Count);
        _import.Classes.Add("editor-action");
        _import.Classes.Add("transport-primary");
        _import.Click += (_, _) => Close(true);
        var cancel = new Button { Name = "PointFileCancel", Content = text.Get("PointSet.File.Cancel"), MinWidth = 80, IsCancel = true };
        cancel.Classes.Add("editor-action");
        cancel.Click += (_, _) => Close(false);
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, HorizontalAlignment = HorizontalAlignment.Right, Margin = new Thickness(14, 8, 14, 12) };
        buttons.Children.Add(_import);
        buttons.Children.Add(cancel);

        var right = new Grid { RowDefinitions = new("*,Auto") };
        right.Children.Add(new ScrollViewer { Content = side, HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled });
        Grid.SetRow(buttons, 1);
        right.Children.Add(buttons);
        var body = new Grid { ColumnDefinitions = new("*,388"), ClipToBounds = true };
        body.Children.Add(new Border { Background = new SolidColorBrush(Color.FromRgb(16, 18, 24)), Child = _picture });
        Grid.SetColumn(right, 1);
        body.Children.Add(right);
        Content = body;

        Model.PropertyChanged += (_, _) => ShowModel();
        Opened += (_, _) => _ = Model.RefreshAsync();
        ShowAnswers();
    }

    public PointFileImportViewModel Model { get; }

    // The controls follow the model, and only what an author does goes back to it.
    private void Answer(Func<PointFileSettings, PointFileSettings> change)
    {
        if (!_showing) Model.Settings = change(Model.Settings);
    }

    private void ShowModel()
    {
        ShowAnswers();
        _summary.Text = Model.Summary;
        _import.IsEnabled = Model.Files.Count > 1 || Model.Error is null;
        if (Model.IsReading) return; // the last picture stays until the next one is there
        _picture.ShowPoints = Model.Result is { Triangles: 0 };
        _picture.Show(Model.Result is { } result ? PointSetPreviewTable.FromBaked(Model.FileName, result.Bytes).Frame : null);
    }

    private void ShowAnswers()
    {
        var text = LocalizationService.Shared;
        var settings = Model.Settings;
        _showing = true;
        try
        {
            _name.Text = Model.Files.Count == 1 ? Model.FileName : text.Get("PointSet.File.OneOf", Model.FileName, Model.Index + 1, Model.Files.Count);
            ToolTip.SetTip(_name, Model.File);
            _axes.Text = text.Get(Model.SaysAxes ? "PointSet.File.AxesKnown" : "PointSet.File.AxesUnknown") +
                (Model.SameFormat > 1 ? " " + text.Get("PointSet.File.ForAll", Model.SameFormat) : "");
            _up.SelectedIndex = Index(settings.Up);
            _front.SelectedIndex = Index(settings.Front);
            _origin.SelectedIndex = (int)settings.Origin;
            if (_unit.Value != (decimal)settings.MetresPerUnit) _unit.Value = (decimal)settings.MetresPerUnit;
            if (_most.Value != settings.MostPoints) _most.Value = settings.MostPoints;
            _mirror.IsChecked = settings.Mirror;
            _from.SelectedIndex = (int)settings.From;
            if (_count.Value != settings.Count) _count.Value = settings.Count;
            if (_seed.Value != settings.Seed) _seed.Value = settings.Seed;
            (_most.IsEnabled, _count.IsEnabled, _seed.IsEnabled) = (!settings.Spreads, settings.Spreads, settings.Spreads);
            _before.IsEnabled = Model.Index > 0;
            _next.IsEnabled = Model.Index < Model.Files.Count - 1;
        }
        finally { _showing = false; }
    }

    private static int Index(int axis) => (Math.Abs(axis) - 1) * 2 + (axis < 0 ? 1 : 0);
    private static int Axis(ComboBox box) => PointFileSettings.Axis(PointFileSettings.AxisNames[Math.Max(0, box.SelectedIndex)]);

    private static ComboBox Choice(string name) => new() { Name = name, HorizontalAlignment = HorizontalAlignment.Stretch };
    private static NumericUpDown Number(string name, decimal least, decimal most, string format) => new()
    {
        Name = name, Minimum = least, Maximum = most, FormatString = format, ShowButtonSpinner = false, HorizontalAlignment = HorizontalAlignment.Stretch
    };

    private static TextBlock Muted(TextBlock block)
    {
        block.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        return block;
    }

    private static Grid Row(string label, Control editor)
    {
        var name = LocalizationService.Shared.Get(label);
        var row = new Grid { ColumnDefinitions = new("150,*"), ColumnSpacing = 8 };
        row.Children.Add(new TextBlock { Text = name, VerticalAlignment = VerticalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis });
        AutomationProperties.SetName(editor, name);
        Grid.SetColumn(editor, 1);
        row.Children.Add(editor);
        return row;
    }

    // The units that files usually have, one press each.
    private StackPanel Units()
    {
        var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4, Margin = new Thickness(158, 0, 0, 0) };
        foreach (var (name, metres) in new[] { ("m", 1m), ("cm", .01m), ("mm", .001m), ("inch", .0254m) })
        {
            var button = new Button { Content = name, MinHeight = InputSize.Height, Padding = new Thickness(8, 2) };
            button.Click += (_, _) => _unit.Value = metres;
            row.Children.Add(button);
        }
        return row;
    }
}
