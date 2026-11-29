using System.ComponentModel;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Media;
using Avalonia.Media.Immutable;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Views.Timeline;

/// <summary>Horizontal color gradient bar aligned with the F-Curve time axis for RGBA color curves.</summary>
public sealed class CurveColorBar : Control
{
    private CurveEditorViewModel? _model;
    private double _originX = 50;
    private double _scaleX = 5;

    public CurveColorBar()
    {
        ClipToBounds = true;
        Cursor = new Cursor(StandardCursorType.Hand);
    }

    public void SyncView(double originX, double scaleX)
    {
        if (Math.Abs(_originX - originX) < 1e-6 && Math.Abs(_scaleX - scaleX) < 1e-6) return;
        _originX = originX;
        _scaleX = scaleX;
        InvalidateVisual();
    }

    protected override void OnDataContextChanged(EventArgs e)
    {
        if (_model is not null) _model.PropertyChanged -= OnModelChanged;
        _model = DataContext as CurveEditorViewModel;
        if (_model is not null) _model.PropertyChanged += OnModelChanged;
        InvalidateVisual();
        base.OnDataContextChanged(e);
    }

    private void OnModelChanged(object? sender, PropertyChangedEventArgs e) => InvalidateVisual();

    private double DisplayTime(double timeSeconds) => _model?.Playback?.DisplayUnits(timeSeconds) ?? timeSeconds;
    private double TimeSeconds(double displayTime) => _model?.Playback?.TimeSecondsFromDisplay(displayTime) ?? displayTime;

    public override void Render(DrawingContext context)
    {
        base.Render(context);
        if (_model is not { IsColorBarVisible: true } || Bounds.Width <= 0 || Bounds.Height <= 0) return;

        var rect = new Rect(0, 0, Bounds.Width, Bounds.Height);
        var borderPen = new Pen(new ImmutableSolidColorBrush(Color.FromRgb(80, 86, 104)), 1);
        const double step = 3;

        if (_model.SelectedColorBarMode == ColorBarDisplayMode.SplitRgbAlpha)
        {
            var rgbHeight = Math.Max(1, Math.Round(Bounds.Height * 0.62));
            var alphaTop = rgbHeight;
            var alphaHeight = Math.Max(1, Bounds.Height - alphaTop);
            for (double x = 0; x < Bounds.Width; x += step)
            {
                var displayTime = (x + step * 0.5 - _originX) / _scaleX;
                var seconds = TimeSeconds(displayTime);
                var color = _model.EvaluateColorAtTime(seconds);
                var w = Math.Min(step + 0.5, Bounds.Width - x);
                context.DrawRectangle(new ImmutableSolidColorBrush(Color.FromRgb(color.R, color.G, color.B)), null,
                    new Rect(x, 0, w, rgbHeight));
                context.DrawRectangle(new ImmutableSolidColorBrush(Color.FromRgb(color.A, color.A, color.A)), null,
                    new Rect(x, alphaTop, w, alphaHeight));
            }
            context.DrawLine(borderPen, new Point(0, rgbHeight), new Point(Bounds.Width, rgbHeight));
        }
        else
        {
            // Alpha checkerboard background
            const double cell = 6;
            var dark = new ImmutableSolidColorBrush(Color.FromRgb(42, 45, 54));
            var light = new ImmutableSolidColorBrush(Color.FromRgb(64, 68, 82));
            context.DrawRectangle(dark, null, rect);
            for (double y = 0; y < Bounds.Height; y += cell)
            {
                var row = (int)(y / cell);
                for (double x = (row % 2) * cell; x < Bounds.Width; x += cell * 2)
                {
                    context.DrawRectangle(light, null,
                        new Rect(x, y, Math.Min(cell, Bounds.Width - x), Math.Min(cell, Bounds.Height - y)));
                }
            }

            // Sample color gradient across visible width
            for (double x = 0; x < Bounds.Width; x += step)
            {
                var displayTime = (x + step * 0.5 - _originX) / _scaleX;
                var seconds = TimeSeconds(displayTime);
                var color = _model.EvaluateColorAtTime(seconds);
                var w = Math.Min(step + 0.5, Bounds.Width - x);
                context.DrawRectangle(new ImmutableSolidColorBrush(color), null, new Rect(x, 0, w, Bounds.Height));
            }
        }

        // Keyframe tick markers
        var outerPen = new Pen(Brushes.Black, 2);
        var innerPen = new Pen(Brushes.White, 1);
        foreach (var timeSeconds in _model.ColorKeyTimes())
        {
            var x = _originX + DisplayTime(timeSeconds) * _scaleX;
            if (x < -4 || x > Bounds.Width + 4) continue;
            context.DrawLine(outerPen, new Point(x, 0), new Point(x, Bounds.Height));
            context.DrawLine(innerPen, new Point(x, 1), new Point(x, Bounds.Height - 1));
        }

        // Playhead indicator
        if (_model.Playback is { } playback)
        {
            var px = _originX + DisplayTime(playback.TimeSeconds) * _scaleX;
            if (px >= 0 && px <= Bounds.Width)
            {
                context.DrawLine(new Pen(Brushes.Orange, 1.5), new Point(px, 0), new Point(px, Bounds.Height));
            }
        }

        context.DrawRectangle(null, borderPen, rect);
    }

    protected override void OnPointerPressed(PointerPressedEventArgs e)
    {
        base.OnPointerPressed(e);
        if (_model is not { IsColorCurve: true } || !e.GetCurrentPoint(this).Properties.IsLeftButtonPressed) return;
        var pos = e.GetPosition(this);
        var displayTime = (pos.X - _originX) / _scaleX;
        if (_model.SnapToFrames) displayTime = Math.Round(displayTime);
        var seconds = TimeSeconds(displayTime);
        var current = _model.EvaluateColorAtTime(seconds);

        var picker = new LiberaFx.Views.Controls.UeColorPickerView { Width = 430 };
        picker.SetInitialColor(LiberaFx.Models.Graph.RgbaColor.FromColor(current));

        var applyButton = new Button
        {
            Content = "Apply",
            MinWidth = 76,
            IsDefault = true
        };
        applyButton.Classes.Add("accent");
        var cancelButton = new Button
        {
            Content = "Cancel",
            MinWidth = 76,
            IsCancel = true
        };
        var actions = new StackPanel
        {
            Orientation = Avalonia.Layout.Orientation.Horizontal,
            HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Right,
            Spacing = 8,
            Children = { cancelButton, applyButton }
        };
        var content = new StackPanel
        {
            Spacing = 10,
            Children = { picker, actions }
        };
        content.AttachedToVisualTree += (_, _) =>
        {
            if (content.Parent is FlyoutPresenter presenter)
            {
                presenter.MaxWidth = 600;
            }
        };

        var flyout = new Flyout
        {
            Content = content,
            Placement = PlacementMode.Top
        };
        applyButton.Click += (_, _) =>
        {
            _model.SetColorKeyAtTime(seconds, picker.SelectedColor.Preview);
            flyout.Hide();
        };
        cancelButton.Click += (_, _) => flyout.Hide();
        flyout.ShowAt(this, true);
        e.Handled = true;
    }
}
