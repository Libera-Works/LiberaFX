using System.Globalization;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Data;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;
using Avalonia.VisualTree;
using LiberaFx.Models.Appearance;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Controls;

/// <summary>
/// #621: below a field with a formula: the value now, or what is wrong with it. While the row has the pointer or the keyboard, a small curve stands beside it, with the range of each
/// number. The room for them is always there, so nothing moves.
/// </summary>
internal sealed class FormulaNowLine : WrapPanel
{
    private readonly NodeParameterEditorViewModel _parameter;
    private readonly FormulaCurveView _curve;
    private readonly StackPanel _ranges = new() { Name = "FormulaRanges", Orientation = Orientation.Horizontal, Spacing = 10, VerticalAlignment = VerticalAlignment.Center };
    private IDisposable? _watch;
    private ParameterRow? _row;

    public FormulaNowLine(NodeParameterEditorViewModel parameter)
    {
        _parameter = parameter;
        Name = "FormulaNowLine";
        MinHeight = InputSize.Height;
        ItemSpacing = 10;
        this.Bind(IsVisibleProperty, new Binding(nameof(parameter.IsFormula)));
        var now = new TextBlock { Name = "FormulaNow", VerticalAlignment = VerticalAlignment.Center, FontFamily = FormulaInk.Code, MinHeight = InputSize.Height - 2, Padding = new Thickness(0, 2, 0, 0) };
        now.Bind(TextBlock.TextProperty, new Binding(nameof(parameter.FormulaNow)));
        now.Bind(ToolTip.TipProperty, new Binding(nameof(parameter.FormulaNowTip)));
        now.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("FormulaFunctionBrush"));
        now.Bind(IsVisibleProperty, new Binding("!" + nameof(parameter.HasFormulaMistake)));
        var mistake = new TextBlock { Name = "FormulaMistake", TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center };
        mistake.Bind(TextBlock.TextProperty, new Binding(nameof(parameter.FormulaMistake)));
        mistake.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("FormulaMistakeBrush"));
        mistake.Bind(IsVisibleProperty, new Binding(nameof(parameter.HasFormulaMistake)));
        foreach (var text in new[] { now, mistake }) text.Bind(TextBlock.FontSizeProperty, new DynamicResourceExtension("EditorSmallFontSize"));
        _curve = new FormulaCurveView(parameter) { Name = "FormulaCurve", Width = 96, Height = InputSize.Height, Opacity = 0, IsHitTestVisible = false };
        _ranges.Opacity = 0;
        Children.AddRange([now, _curve, _ranges, mistake]);
        parameter.PropertyChanged += (_, e) =>
        {
            if (e.PropertyName is nameof(parameter.FormulaNow) or nameof(parameter.HasFormulaMistake) or nameof(parameter.IsFormula)) Refresh();
        };
    }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        _row = this.FindAncestorOfType<ParameterRow>();
        if (_row is not null) _row.PropertyChanged += OnRowChanged;
        Refresh();
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        if (_row is not null) _row.PropertyChanged -= OnRowChanged;
        _row = null;
        _watch?.Dispose();
        _watch = null;
        base.OnDetachedFromVisualTree(e);
    }

    private void OnRowChanged(object? sender, AvaloniaPropertyChangedEventArgs e)
    {
        if (e.Property == IsPointerOverProperty || e.Property == IsKeyboardFocusWithinProperty) Refresh();
    }

    internal bool ForceDetails { get; set; } // for a picture

    internal void Refresh()
    {
        if (!this.IsAttachedToVisualTree()) return;
        // The value costs something, so only a row with a formula asks for it.
        if (!_parameter.IsFormula)
        {
            _watch?.Dispose();
            _watch = null;
            return;
        }
        _watch ??= _parameter.WatchFormula();
        var known = !_parameter.HasFormulaMistake && _parameter.FormulaResult is not null;
        var details = known && (ForceDetails || _row is { } row && (row.IsPointerOver || row.IsKeyboardFocusWithin));
        _curve.IsVisible = _ranges.IsVisible = known;
        _curve.Opacity = _ranges.Opacity = details ? 1 : 0;
        if (!known) return;
        // Their room is measured from the start; what they say is looked at only while they are seen.
        var width = _parameter.FormulaResult!.Count;
        if (!details && _ranges.Children.Count == width) return;
        var samples = _curve.Take();
        while (_ranges.Children.Count > width) _ranges.Children.RemoveAt(_ranges.Children.Count - 1);
        while (_ranges.Children.Count < width)
        {
            var text = new TextBlock { FontFamily = FormulaInk.Code, VerticalAlignment = VerticalAlignment.Center };
            text.Bind(TextBlock.FontSizeProperty, new DynamicResourceExtension("EditorSmallFontSize"));
            text.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension(width == 1 ? "FormulaFunctionBrush" : "FormulaAxis" + "XYZW"[_ranges.Children.Count] + "Brush"));
            _ranges.Children.Add(text);
        }
        for (var index = 0; index < width; index++)
            ((TextBlock)_ranges.Children[index]).Text = samples?.Range(index) is { } range && !FormulaCurveView.IsFlat(range)
                ? LocalizationService.Shared.Get("Formula.Range", NumberText.Brief(range.Low, CultureInfo.CurrentCulture), NumberText.Brief(range.High, CultureInfo.CurrentCulture)) : "";
    }
}

/// <summary>The course of a formula from one second ago to three seconds ahead. Each number has its own scale, and a dot is at now.</summary>
internal sealed class FormulaCurveView(NodeParameterEditorViewModel parameter) : Control
{
    private const int Points = 73;
    private FormulaSamples? _samples;

    /// <summary>A number that stays has no curve and no range.</summary>
    public static bool IsFlat((double Low, double High) range) => range.High - range.Low <= 1e-9 * Math.Max(1, Math.Abs(range.High));

    public FormulaSamples? Take()
    {
        _samples = parameter.FormulaCurve(Points);
        InvalidateVisual();
        return _samples;
    }

    public override void Render(DrawingContext context)
    {
        if (_samples is not { } samples || parameter.FormulaResult is not { } now) return;
        const double edge = 4;
        var (width, height) = (Bounds.Width, Bounds.Height);
        var place = Math.Clamp((FormulaClock.Seconds - samples.Start) / (samples.End - samples.Start), 0, 1) * width;
        for (var part = 0; part < samples.Width; part++)
        {
            if (samples.Range(part) is not { } range || IsFlat(range)) continue;
            var brush = this.TryFindResource(samples.Width == 1 ? "FormulaBorderBrush" : "FormulaAxis" + "XYZW"[part] + "Brush", ActualThemeVariant, out var found) && found is IBrush axis ? axis : Brushes.Gray;
            double Y(double value) => Math.Clamp(height - edge - (value - range.Low) / (range.High - range.Low) * (height - 2 * edge), 0, height);
            var line = new StreamGeometry();
            using (var draw = line.Open())
            {
                var open = false;
                for (var index = 0; index < samples.Values.Length; index++)
                {
                    var value = samples.Values[index][part];
                    if (!double.IsFinite(value)) { if (open) draw.EndFigure(false); open = false; continue; }
                    var point = new Point(width * index / (samples.Values.Length - 1), Y(value));
                    if (open) draw.LineTo(point);
                    else { draw.BeginFigure(point, false); open = true; }
                }
                if (open) draw.EndFigure(false);
            }
            context.DrawGeometry(null, new Pen(brush, 1.5), line);
            if (part < now.Count && double.IsFinite(now[part])) context.DrawEllipse(brush, null, new Point(place, Y(now[part])), 2.5, 2.5);
        }
    }
}
