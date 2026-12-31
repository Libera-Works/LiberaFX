using System.Diagnostics;

namespace LiberaFx.Services.Preview;

/// <summary>#621: the time at which the fields with a formula show their value: that of the timeline.</summary>
public static class FormulaClock
{
    private const double StepMilliseconds = 66; // so many times in a second is enough to read a number
    private static long _told;

    public static double Seconds { get; private set; }
    public static event Action? TimeChanged;

    public static void Follow(EditorPlayback playback)
    {
        void Take(bool now)
        {
            if (!now && playback.IsPlaying && Stopwatch.GetElapsedTime(_told).TotalMilliseconds < StepMilliseconds) return;
            _told = Stopwatch.GetTimestamp();
            Set(playback.TimeSeconds);
        }
        playback.PropertyChanged += (_, e) => { if (e.PropertyName is nameof(EditorPlayback.Frame) or nameof(EditorPlayback.IsPlaying)) Take(e.PropertyName == nameof(EditorPlayback.IsPlaying)); };
        Take(true);
    }

    internal static void Set(double seconds)
    {
        Seconds = seconds;
        TimeChanged?.Invoke();
    }
}
