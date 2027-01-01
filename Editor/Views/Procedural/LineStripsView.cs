using LiberaFx.ViewModels.Graph;
using System.Globalization;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Layout;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Procedural;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Procedural;

/// <summary>#467: draws the lines of a Distance to Lines node: the picture with its strips, the numbers of the selected point, and what belongs to its strip.</summary>
public sealed class LineStripsView : StackPanel
{
    private readonly LineStripsViewModel _model;
    private readonly TextBox[] _numbers = [.. new[] { "LineAcross", "LineDown", "LineWidth", "LineFall" }.Select(name => new TextBox { Name = name, Width = 88 })];
    private readonly TextBlock[] _labels = [.. Enumerable.Range(0, 4).Select(_ => new TextBlock { VerticalAlignment = VerticalAlignment.Center })];
    private readonly TextBlock _count = new() { Name = "LineCount", VerticalAlignment = VerticalAlignment.Center }, _setLabel = new() { VerticalAlignment = VerticalAlignment.Center };
    private readonly CheckBox _closed = new() { Name = "LineClosed" };
    private readonly ComboBox _set = new() { Name = "LineSet", ItemsSource = Enumerable.Range(0, LineStripsParameter.Sets).ToArray() };
    private readonly Button _add = new() { Name = "LineAddStrip" }, _removeStrip = new() { Name = "LineRemoveStrip" };
    private bool _showing;

    public LineStripsView(LineStripsViewModel model)
    {
        _model = model;
        Spacing = 6;
        Canvas = new(model);
        Children.Add(new Border { Classes = { "editor-canvas" }, Child = Canvas });
        var point = new UniformGrid { Columns = 2, ColumnSpacing = 8, RowSpacing = 4, MaxWidth = 320, HorizontalAlignment = HorizontalAlignment.Left };
        for (var index = 0; index < _numbers.Length; ++index)
        {
            var box = _numbers[index];
            NumberDrag.Enable(box);
            box.LostFocus += (_, _) => ApplyNumbers();
            box.KeyDown += (_, e) => { if (e.Key == Key.Enter) { ApplyNumbers(); e.Handled = true; } };
            point.Children.Add(new StackPanel { Spacing = 2, Children = { _labels[index], box } });
        }
        Children.Add(point);
        var strip = Row();
        strip.Children.AddRange([_count, _closed, _setLabel, _set]);
        Children.Add(strip);
        var buttons = Row();
        buttons.Children.AddRange([_add, _removeStrip]);
        Children.Add(buttons);
        _closed.IsCheckedChanged += (_, _) => { if (!_showing && !_model.SetClosed(_closed.IsChecked == true)) ShowValue(); };
        _set.SelectionChanged += (_, _) => { if (!_showing && _set.SelectedIndex >= 0) _model.SetSet(_set.SelectedIndex); };
        _add.Click += (_, _) => _model.AddStrip();
        _removeStrip.Click += (_, _) => _model.RemoveStrip();
        PictureNodeText.Follow(this, ShowTexts);
        AttachedToVisualTree += (_, _) => _model.Changed += ShowValue;
        DetachedFromVisualTree += (_, _) => _model.Changed -= ShowValue;
    }

    internal LineStripsCanvas Canvas { get; }

    private static WrapPanel Row() => new() { Orientation = Orientation.Horizontal, ItemSpacing = 8, LineSpacing = 6 };

    private void ShowTexts()
    {
        PictureNodeText.Describe(Canvas, PictureNodeText.Get("Lines.Strips"), PictureNodeText.Get("Lines.DrawHelp"));
        foreach (var (index, key) in new[] { "Across", "Down", "Width", "Fall" }.Index())
        {
            _labels[index].Text = PictureNodeText.Get("Lines." + key);
            PictureNodeText.Describe(_numbers[index], _labels[index].Text!, key is "Width" or "Fall" ? PictureNodeText.Get($"Lines.{key}Help") : null);
        }
        _closed.Content = PictureNodeText.Get("Lines.Closed");
        PictureNodeText.Describe(_closed, PictureNodeText.Get("Lines.Closed"), PictureNodeText.Get("Lines.ClosedHelp"));
        _setLabel.Text = PictureNodeText.Get("Lines.Set");
        PictureNodeText.Describe(_set, PictureNodeText.Get("Lines.Set"), PictureNodeText.Get("Lines.SetHelp"));
        _add.Content = PictureNodeText.Get("Lines.AddStrip");
        PictureNodeText.Describe(_add, PictureNodeText.Get("Lines.AddStrip"), PictureNodeText.Get("Lines.AddStripHelp"));
        _removeStrip.Content = PictureNodeText.Get("Lines.RemoveStrip");
        PictureNodeText.Describe(_removeStrip, PictureNodeText.Get("Lines.RemoveStrip"));
        ShowValue();
    }

    private void ShowValue()
    {
        _showing = true;
        try
        {
            var point = _model.SelectedPoint ?? default;
            foreach (var (index, value) in new[] { point.X, point.Y, point.Width, point.Fall }.Index()) _numbers[index].Text = Text(value);
            _count.Text = PictureNodeText.Get("Lines.Count", _model.Strip + 1, _model.Strips.Length, _model.Point + 1, _model.SelectedStrip?.Points.Length ?? 0);
            _closed.IsChecked = _model.SelectedStrip?.Closed == true;
            _set.SelectedIndex = _model.SelectedStrip?.Set ?? 0;
            _removeStrip.IsEnabled = _model.CanRemoveStrip;
        }
        finally { _showing = false; }
    }

    private void ApplyNumbers()
    {
        if (_showing || _model.SelectedPoint is not { } point) return;
        float Number(int index, float shown) => float.TryParse(_numbers[index].Text, NumberStyles.Float, CultureInfo.InvariantCulture, out var number) &&
            Text(number) != Text(shown) ? number : shown;
        _model.SetPoint(new(Number(0, point.X), Number(1, point.Y), Number(2, point.Width), Number(3, point.Fall)));
        ShowValue(); // a number that cannot be used goes back
    }

    private static string Text(float value) => NumberText.Show(value, 4, CultureInfo.InvariantCulture);
}
