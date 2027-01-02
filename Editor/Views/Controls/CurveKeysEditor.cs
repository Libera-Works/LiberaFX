using LiberaFx.ViewModels.Graph;
using System.Globalization;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.Views.Gpu;

namespace LiberaFx.Views.Controls;

/// <summary>A small curve in an inspector: the picture with its keys, the numbers of the selected key, and three ready curves.</summary>
public sealed class CurveKeysEditor : StackPanel
{
    private readonly GpuCurveCanvas _canvas;
    private readonly TextBox _time = new() { Width = 64 }, _value = new() { Width = 64 };
    private readonly ComboBox _interpolation = new();
    private readonly TextBlock _note = new() { Name = "CurveNote", TextWrapping = Avalonia.Media.TextWrapping.Wrap };
    private readonly TextBlock _inputNote = new() { Name = "CurveInput", TextWrapping = Avalonia.Media.TextWrapping.Wrap, IsVisible = false };
    private readonly Button _fit = new() { Name = "CurveFit", IsVisible = false };
    private (double Low, double High)? _input;
    private double? _typed; // a place outside 0 to 1, until another key is chosen
    private bool _showing;

    /// <summary>An edit by the user.</summary>
    public event Action<GpuCurveData>? Committed;

    /// <summary>The labels name the two axes, for a curve that is not over time.</summary>
    public CurveKeysEditor(GpuCurveData curve, string timeLabel = "T", string valueLabel = "V")
    {
        Spacing = 4;
        _canvas = new GpuCurveCanvas { Curve = curve };
        Children.Add(new Border { Classes = { "editor-canvas" }, Child = _canvas });
        AutomationProperties.SetName(_time, timeLabel);
        AutomationProperties.SetName(_value, valueLabel);
        Procedural.PictureNodeText.Follow(this, ShowTexts);
        ShowTexts();
        _canvas.SelectionChanged += () => { _typed = null; ShowKey(); ShowNotes(); };
        _fit.Click += (_, _) => FitInput?.Invoke();
        _canvas.CurveCommitted += edited => Committed?.Invoke(edited);
        foreach (var box in new[] { _time, _value })
        {
            NumberDrag.Enable(box);
            box.LostFocus += (_, _) => ApplyKey();
            box.KeyDown += (_, e) => { if (e.Key == Key.Enter) { ApplyKey(); e.Handled = true; } };
        }
        _interpolation.SelectionChanged += (_, _) => ApplyKey();
        TextBlock Label(string text) => new() { Text = text, VerticalAlignment = VerticalAlignment.Center };
        Children.Add(new WrapPanel { Orientation = Orientation.Horizontal, ItemSpacing = 6, LineSpacing = 6, Children = { Label(timeLabel), _time, Label(valueLabel), _value, _interpolation } });
        var ready = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        void Ready(string label, params GpuCurveKey[] keys)
        {
            var button = new Button { Content = label };
            button.Click += (_, _) => _canvas.SetPreset(keys);
            ready.Children.Add(button);
        }
        Ready("0→1", new(0, 0), new(1, 1));
        Ready("1→0", new(0, 1), new(1, 0));
        Ready("0→1→0", new(0, 0), new(.5, 1), new(1, 0));
        Children.Add(ready);
        foreach (var control in new Control[] { _note, _inputNote, _fit }) Children.Add(control);
    }

    /// <summary>Somebody wants the wire brought to 0 to 1.</summary>
    public event Action? FitInput;

    /// <summary>What an input outside 0 to 1 gives (#531).</summary>
    public CurveOutside Outside
    {
        get => _canvas.Outside;
        set { _canvas.Outside = value; ShowNotes(); }
    }

    /// <summary>Between which numbers the wire gives the input, if that is known.</summary>
    /// <param name="canFit">A button offers to bring it to 0 to 1.</param>
    public void ShowInput((double Low, double High)? range, bool canFit)
    {
        (_input, _fit.IsVisible) = (range, canFit);
        ShowNotes();
    }

    private void ShowTexts()
    {
        ShowModes();
        Procedural.PictureNodeText.Describe(_fit, Procedural.PictureNodeText.Get("Curve.Fit"), Procedural.PictureNodeText.Get("Curve.FitHelp"));
        _fit.Content = Procedural.PictureNodeText.Get("Curve.Fit");
        ShowNotes();
    }

    private void ShowNotes()
    {
        static string Number(double number) => NumberText.Show(number, 3, CultureInfo.InvariantCulture);
        _note.Text = _typed is { } typed ? Procedural.PictureNodeText.Get("Curve.KeyOutside", Number(typed)) : Procedural.PictureNodeText.Get("Curve.Range." + Outside);
        _inputNote.Text = _input is { } range ? Procedural.PictureNodeText.Get(range.Low >= 0 && range.High <= 1 ? "Curve.InputFits" : "Curve.InputLeaves", Number(range.Low), Number(range.High)) : "";
        _inputNote.IsVisible = _input is not null;
    }

    internal GpuCurveCanvas Canvas => _canvas;

    /// <summary>The curve from outside, for example after undo.</summary>
    public GpuCurveData Curve
    {
        get => _canvas.Curve;
        set { _canvas.Curve = value; ShowKey(); }
    }

    // In the order of GpuCurveKey.Interpolation.
    private void ShowModes()
    {
        var modes = new[] { "Cubic", "Linear", "Constant" }.Select(mode => LocalizationService.Shared.Get("Editor.Option." + mode)).ToArray();
        _showing = true;
        try { _interpolation.ItemsSource = modes; }
        finally { _showing = false; }
        ShowKey();
    }

    private void ShowKey()
    {
        _showing = true;
        try
        {
            var key = _canvas.SelectedKey;
            _time.Text = NumberText.Show(key?.Time ?? 0, 3, CultureInfo.InvariantCulture);
            _value.Text = NumberText.Show(key?.Value ?? 0, 3, CultureInfo.InvariantCulture);
            _interpolation.SelectedIndex = key is null ? 0 : Math.Clamp(key.Interpolation, 0, 2);
        }
        finally { _showing = false; }
    }

    private void ApplyKey()
    {
        if (_showing || _canvas.SelectedKey is not { } key) return;
        double Number(string? text, double shown) => double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out var number) &&
            number.ToString("0.###", CultureInfo.InvariantCulture) != shown.ToString("0.###", CultureInfo.InvariantCulture) ? number : shown;
        var time = Number(_time.Text, key.Time);
        _typed = time is < 0 or > 1 ? time : null;
        ShowNotes();
        var next = key with
        {
            Time = Math.Clamp(time, 0, 1), Value = Number(_value.Text, key.Value), Interpolation = Math.Clamp(_interpolation.SelectedIndex, 0, 2)
        };
        if (next != key) _canvas.UpdateSelectedKey(next);
        else if (_typed is not null) ShowKey();
    }
}
