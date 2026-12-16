using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Preview;

// #271: a measurement (the Statistics card's CPU cost) holds the shared timeline: playback pauses, Play does nothing,
// and the transport says why, so a paused engine preview is not taken for a hang. Releasing the hold plays on when
// the timeline was playing. UI thread.
public sealed partial class EditorPlayback
{
    private string? _holdKey;
    private bool _resumeAfterHold;

    public bool IsHeld => _holdKey is not null;

    /// <summary>Why the timeline is held (empty when it is not).</summary>
    public string HoldText => _holdKey is null ? "" : LocalizationService.Shared.Get(_holdKey);

    /// <summary>Pauses and holds the timeline until the result is disposed; <paramref name="statusKey"/> says why.</summary>
    public IDisposable Hold(string statusKey)
    {
        if (_holdKey is not null) throw new InvalidOperationException("The timeline is already held.");
        _resumeAfterHold = _playing;
        Pause();
        _holdKey = statusKey;
        NotifyHold();
        return new HoldRelease(this);
    }

    private void EndHold()
    {
        if (_holdKey is null) return;
        _holdKey = null;
        NotifyHold();
        if (_resumeAfterHold) Play();
        _resumeAfterHold = false;
    }

    private void NotifyHold()
    {
        OnPropertyChanged(nameof(IsHeld));
        OnPropertyChanged(nameof(HoldText));
    }

    private sealed class HoldRelease(EditorPlayback playback) : IDisposable
    {
        private EditorPlayback? _playback = playback;
        public void Dispose() => Interlocked.Exchange(ref _playback, null)?.EndHold();
    }
}
