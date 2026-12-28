using LiberaFx.ViewModels.Graph;
using System.Globalization;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Procedural;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Windows;

namespace LiberaFx.Views.Procedural;

/// <summary>#356: a colour ramp with any number of keys: the picture with its keys, and the position and colour of the selected key.</summary>
public sealed class ColorRampView : StackPanel
{
    private readonly ColorRampViewModel _model;
    private readonly TextBlock _positionLabel = new() { VerticalAlignment = VerticalAlignment.Center };
    private readonly TextBox _position = new() { Name = "RampPosition", Width = 64 };
    private readonly ColorSwatch _swatch = new();
    private readonly Button _color = new() { Name = "RampColor", Padding = new Thickness(4) };
    private readonly IconButton _add = new() { Name = "RampAdd", Icon = EditorIcon.Add };
    private readonly IconButton _remove = new() { Name = "RampRemove", Icon = EditorIcon.Delete };
    private readonly ComboBox _interpolation = new() { Name = "RampInterpolation", MinWidth = 96 };
    private bool _showing;

    public ColorRampView(ColorRampViewModel model)
    {
        _model = model;
        Spacing = 6;
        PickColor = PickInWindow;
        Strip = new ColorRampStrip(model);
        Strip.ColorRequested += EditColor;
        Children.Add(Strip);
        _color.Content = new Border { Width = 32, Height = 20, BorderBrush = Brushes.Gray, BorderThickness = new Thickness(1), Child = _swatch };
        var row = new WrapPanel { Orientation = Orientation.Horizontal, ItemSpacing = 6, LineSpacing = 6 };
        row.Children.AddRange([_positionLabel, _position, _color, _add, _remove, _interpolation]);
        foreach (var item in row.Children) item.VerticalAlignment = VerticalAlignment.Center;
        Children.Add(row);

        Controls.NumberDrag.Enable(_position, minimum: 0, maximum: 1);
        _position.LostFocus += (_, _) => ApplyPosition();
        _position.KeyDown += (_, e) => { if (e.Key == Key.Enter) { ApplyPosition(); e.Handled = true; } };
        _color.Click += (_, _) => EditColor();
        _add.Click += (_, _) => _model.AddNextToSelected();
        _remove.Click += (_, _) => _model.RemoveSelected();
        _interpolation.SelectionChanged += (_, _) =>
        {
            if (!_showing && _interpolation.SelectedIndex >= 0) _model.Interpolation = (ColorRampInterpolation)_interpolation.SelectedIndex;
        };
        PictureNodeText.Follow(this, ShowTexts);
        AttachedToVisualTree += (_, _) => _model.PropertyChanged += OnModelChanged;
        DetachedFromVisualTree += (_, _) => _model.PropertyChanged -= OnModelChanged;
    }

    internal ColorRampStrip Strip { get; }

    /// <summary>Asks for a colour; null when the user cancels. The colour window by default.</summary>
    internal Func<RgbaColor, Task<RgbaColor?>> PickColor { get; set; }

    private void OnModelChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e) => ShowKey();

    private void ShowTexts()
    {
        string T(string key) => PictureNodeText.Get("Ramp." + key);
        _positionLabel.Text = T("Position");
        AutomationProperties.SetName(_position, T("Position"));
        PictureNodeText.Describe(_add, T("Add"));
        PictureNodeText.Describe(_remove, T("Remove"));
        PictureNodeText.Describe(_interpolation, T("Between"), T("BetweenHelp"));
        _showing = true;
        try { _interpolation.ItemsSource = Enum.GetNames<ColorRampInterpolation>().Select(T).ToArray(); }
        finally { _showing = false; }
        ShowKey();
    }

    private void ShowKey()
    {
        _showing = true;
        try
        {
            var key = _model.SelectedKey;
            _position.Text = Shown(key.Position);
            _swatch.Color = key.Color.Preview;
            var number = CultureInfo.InvariantCulture;
            PictureNodeText.Describe(_color, PictureNodeText.Get("Ramp.Color", string.Join(", ", key.Color.Components.Select(part => part.ToString("0.###", number)))));
            _remove.IsEnabled = _model.CanRemove;
            _interpolation.SelectedIndex = (int)_model.Interpolation;
        }
        finally { _showing = false; }
    }

    private static string Shown(double number) => NumberText.Show(number, 3, CultureInfo.InvariantCulture);

    private void ApplyPosition()
    {
        var shown = _model.SelectedKey.Position;
        // The box shows three digits: text that was not edited must not round the key.
        if (double.TryParse(_position.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out var number) && double.IsFinite(number) && Shown(number) != Shown(shown))
            _model.SetPosition(number);
        ShowKey();
    }

    private async void EditColor()
    {
        // An undo while the window is open can change the key; the colour then goes nowhere.
        var (ramp, index) = (_model.Value, _model.SelectedIndex);
        if (await PickColor(_model.SelectedKey.Color) is { } color && ramp.Equals(_model.Value) && index == _model.SelectedIndex) _model.SetColor(color);
    }

    private async Task<RgbaColor?> PickInWindow(RgbaColor color) =>
        TopLevel.GetTopLevel(this) is Window owner ? await new ColorEditorWindow(color).ShowDialog<RgbaColor?>(owner) : null;
}
