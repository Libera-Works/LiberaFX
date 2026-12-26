using Avalonia;
using Avalonia.Controls;
using LiberaFx.Services.Preview;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Timeline;

public partial class PlaybackTransport : UserControl
{
    public static readonly StyledProperty<bool> ShowFrameToolsProperty =
        AvaloniaProperty.Register<PlaybackTransport, bool>(nameof(ShowFrameTools));

    public bool ShowFrameTools
    {
        get => GetValue(ShowFrameToolsProperty);
        set => SetValue(ShowFrameToolsProperty, value);
    }

    public PlaybackTransport()
    {
        InitializeComponent();
        var playback = () => DataContext as EditorPlayback;
        ComboBoxTexts.KeepChoice(MotionKind, () => playback()?.Motion);
        ComboBoxTexts.KeepChoice(MotionRelease, () => playback()?.DragRelease);
        ComboBoxTexts.KeepChoice(MotionPathEnd, () => playback()?.PathEnd);
        ComboBoxTexts.KeepChoice(QualityBox, () => playback()?.Quality);
        MotionPanel.KeyDown += (_, e) =>
        {
            if (e.Key != Avalonia.Input.Key.Escape) return;
            MotionPopup.IsOpen = false;
            MotionButton.Focus();
            e.Handled = true;
        };
    }
}
