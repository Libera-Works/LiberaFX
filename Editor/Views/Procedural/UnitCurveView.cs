using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Procedural;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Procedural;

/// <summary>#356: the F-Curve editor on a card, with the input from 0 to 1 on the horizontal axis, and what happens outside that range.</summary>
public sealed class UnitCurveView : StackPanel
{
    private readonly UnitCurveViewModel _model;
    private readonly ContentControl _curveHost = new() { HorizontalContentAlignment = HorizontalAlignment.Stretch };
    private readonly TextBlock _outsideLabel = new() { VerticalAlignment = VerticalAlignment.Center };
    private readonly ComboBox _outside = new() { Name = "CurveOutside", MinWidth = 120 };
    private bool _showing;

    public UnitCurveView(UnitCurveViewModel model)
    {
        _model = model;
        Spacing = 6;
        Children.Add(_curveHost);
        Children.Add(new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6, Children = { _outsideLabel, _outside } });
        _outside.SelectionChanged += (_, _) => { if (!_showing && _outside.SelectedIndex >= 0) _model.SetRepeat(_outside.SelectedIndex == 1); };
        // The curve leaves Delete alone when one key is left; the workspace would then remove the card.
        _curveHost.KeyDown += (_, e) => { if (e.Key is Key.Delete or Key.Back && e.Source is not TextBox) e.Handled = true; };
        PictureNodeText.Follow(this, ShowTexts);
        AttachedToVisualTree += (_, _) => _model.PropertyChanged += OnModelChanged;
        DetachedFromVisualTree += (_, _) => _model.PropertyChanged -= OnModelChanged;
    }

    internal CurveKeysEditor? Editor { get; private set; }

    private void OnModelChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e) => ShowValue();

    private void ShowTexts()
    {
        Editor = new CurveKeysEditor(_model.Value.Curve, PictureNodeText.Get("Curve.In"), PictureNodeText.Get("Curve.Out"));
        Editor.Committed += _model.SetCurve;
        PictureNodeText.Describe(Editor.Canvas, PictureNodeText.Get("Curve.Name"), PictureNodeText.Get("Curve.Help"));
        _curveHost.Content = Editor;
        _outsideLabel.Text = PictureNodeText.Get("Curve.Outside");
        PictureNodeText.Describe(_outside, PictureNodeText.Get("Curve.Outside"), PictureNodeText.Get("Curve.OutsideHelp"));
        _showing = true;
        try { _outside.ItemsSource = new[] { PictureNodeText.Get("Curve.Hold"), PictureNodeText.Get("Curve.Repeat") }; }
        finally { _showing = false; }
        ShowValue();
    }

    private void ShowValue()
    {
        _showing = true;
        try
        {
            if (Editor is { } editor && !editor.Curve.Keys.SequenceEqual(_model.Value.Curve.Keys)) editor.Curve = _model.Value.Curve;
            _outside.SelectedIndex = _model.Value.Repeat ? 1 : 0;
            if (Editor is not null) Editor.Outside = _model.Value.Repeat ? CurveOutside.Repeat : CurveOutside.Hold;
        }
        finally { _showing = false; }
    }
}
