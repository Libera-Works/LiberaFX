using System.ComponentModel;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

/// <summary>#448: the curve of an Ease card: time to the right, the result upwards. The two lines are 0 and 1; a curve that passes them
/// gets the room for it.</summary>
public sealed class EaseCurveView : Control
{
    private const int Points = 65;
    private GraphNodeViewModel? _node;
    private (int Type, float Start, float End) _shown;
    private float[]? _values;

    protected override void OnDataContextChanged(EventArgs e)
    {
        if (_node is not null) _node.PropertyChanged -= Changed;
        _node = DataContext as GraphNodeViewModel;
        if (_node is not null) _node.PropertyChanged += Changed;
        Refresh(true);
        base.OnDataContextChanged(e);
    }

    /// <summary>What it draws, for tests.</summary>
    internal IReadOnlyList<float>? Values => _values;

    private void Changed(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(GraphNodeViewModel.Parameters)) Refresh(false);
    }

    private void Refresh(bool always)
    {
        if (_node is null || !EaseSchema.Is(_node.BaseDefinition.Kind)) { _values = null; return; }
        float Number(string id) => _node.Parameters?.FirstOrDefault(parameter => parameter.Id == id) is { Value.ValueKind: JsonValueKind.Number } stored
            ? (float)stored.Value.GetDouble() : 0;
        var next = ((int)Number(EaseSchema.TypeParameter), Number(EaseSchema.StartSpeed), Number(EaseSchema.EndSpeed));
        if (!always && next == _shown) return;
        _shown = next;
        try { _values = CoreEase.Curve(next.Item1, next.Item2, next.Item3, Points); }
        catch (Exception error) when (error is InvalidOperationException or DllNotFoundException or BadImageFormatException) { _values = null; } // no Core library: no picture
        InvalidateVisual();
    }

    public override void Render(DrawingContext context)
    {
        base.Render(context);
        context.FillRectangle(Brushes.Transparent, new Rect(Bounds.Size));
        if (_values is not { } values) return;
        var (low, high) = (Math.Min(0, values.Min()), Math.Max(1, values.Max()));
        const double room = 6;
        Point At(double time, double value) => new(room + time * (Bounds.Width - 2 * room), Bounds.Height - room - (value - low) / (high - low) * (Bounds.Height - 2 * room));
        var ends = new Pen(ThemeSettingsService.EditorBrush("CurveAxis"), 1);
        context.DrawLine(ends, At(0, 0), At(1, 0));
        context.DrawLine(ends, At(0, 1), At(1, 1));
        var line = new StreamGeometry();
        using (var stream = line.Open())
        {
            stream.BeginFigure(At(0, values[0]), false);
            for (var index = 1; index < values.Length; index++) stream.LineTo(At(index / (values.Length - 1d), values[index]));
        }
        context.DrawGeometry(null, new Pen(ThemeSettingsService.EditorBrush("GraphParameter"), 2), line);
    }
}
