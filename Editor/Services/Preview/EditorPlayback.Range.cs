using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Preview;

/// <summary>What the editor knows about how long an effect plays (#178 Auto preview range).</summary>
public enum EffectLengthKind
{
    /// <summary>Not measured yet (or the measurement is running).</summary>
    Unknown,
    /// <summary>The effect ends: the Core host's root finishes after <see cref="EffectLength.Seconds"/>.</summary>
    Ends,
    /// <summary>The effect never ends on its own (no lifetime): the preview plays on.</summary>
    NeverEnds,
    /// <summary>The editor cannot measure it (no native runtime, or the package does not load).</summary>
    Unavailable
}

/// <summary>An effect's length: <see cref="Reason"/> is a short, user-facing explanation for NeverEnds/Unavailable;
/// <see cref="Failure"/> (#445) is the error that stopped the effect while its length was measured;
/// <see cref="SlowStages"/> (#151) are the stages that calculated particles one by one in that run.</summary>
public sealed record EffectLength(EffectLengthKind Kind, double Seconds = 0, string? Reason = null, EffectFailure? Failure = null,
    IReadOnlyList<EffectValueNote>? Values = null, IReadOnlyList<SlowStage>? SlowStages = null)
{
    public static readonly EffectLength Unknown = new(EffectLengthKind.Unknown);
}

/// <summary>
/// #178 the preview time range. Auto (the default) plays until the effect ends, then starts over; the length comes
/// from the Core host (<see cref="EffectLengthMeasurement"/>), and an effect that never ends plays on. A range the
/// user types becomes Custom; it is document state (<see cref="PreviewTimeRange"/>), so the owner of the document
/// listens to <see cref="UserRangeChanged"/> and calls <see cref="ApplyDocumentRange"/> on load, undo and redo.
/// </summary>
public sealed partial class EditorPlayback
{
    // Until the length is known, Auto uses the classic 0..2 s range at 60 fps (120 frames).
    private const double FallbackEndFrames = 120;
    // An endless effect's timeline shows this many seconds past the playhead.
    private const double EndlessWindowSeconds = 2;
    private PreviewTimeRange? _customRange;
    private EffectLength _autoLength = EffectLength.Unknown;
    private bool _endless;
    private IRelayCommand? _useAutoRangeCommand;

    /// <summary>Raised when the user picks a range (Custom) or goes back to Auto (null); not raised by
    /// <see cref="ApplyDocumentRange"/> or <see cref="SetAutoLength"/>.</summary>
    public event EventHandler<PreviewTimeRange?>? UserRangeChanged;

    public bool IsAutoRange => _customRange is null;
    public bool IsEndless => _endless;
    public PreviewTimeRange? CustomRange => _customRange;
    public EffectLength AutoLength => _autoLength;

    /// <summary>Auto: "Auto 2.35 s", "Auto ∞" or "Auto …" while measuring; empty for a Custom range.</summary>
    public string AutoRangeText
    {
        get
        {
            if (!IsAutoRange) return "";
            var auto = LocalizationService.Shared.Get("Timeline.Auto");
            return _autoLength.Kind switch
            {
                EffectLengthKind.Ends => auto + " " + FormatTime(_autoLength.Seconds) + " " + TimeUnitLabel,
                EffectLengthKind.NeverEnds => auto + " ∞",
                EffectLengthKind.Unavailable => auto + " ?",
                _ => auto + " …"
            };
        }
    }

    public string AutoRangeTip => !IsAutoRange
        ? LocalizationService.Shared.Get("Timeline.UseAutoRange")
        : _autoLength.Kind switch
        {
            EffectLengthKind.Ends => LocalizationService.Shared.Get("Timeline.AutoEndsHelp"),
            EffectLengthKind.NeverEnds => LocalizationService.Shared.Get("Timeline.AutoNeverEndsHelp") +
                (_autoLength.Reason is { Length: > 0 } reason ? " (" + reason + ")" : ""),
            EffectLengthKind.Unavailable => LocalizationService.Shared.Get("Timeline.AutoUnavailableHelp") +
                (_autoLength.Reason is { Length: > 0 } why ? " (" + why + ")" : ""),
            _ => LocalizationService.Shared.Get("Timeline.AutoMeasuringHelp")
        };

    /// <summary>The Auto check box: on follows the effect's length and locks the range boxes; off keeps the range
    /// on screen as a Custom range the boxes can edit (an endless Auto range starts as 0 to its visible end).</summary>
    public bool AutoRange
    {
        get => IsAutoRange;
        set
        {
            if (value == IsAutoRange) return;
            if (value)
            {
                UseAutoRangeCommand.Execute(null);
                return;
            }
            SetUserRange(_start, _end);
            if (IsAutoRange) NotifyRangeMode();
        }
    }

    /// <summary>Back to Auto: the range follows the effect's length again.</summary>
    public IRelayCommand UseAutoRangeCommand => _useAutoRangeCommand ??= new RelayCommand(() =>
    {
        if (IsAutoRange) return;
        _customRange = null;
        ApplyAutoRange(seek: true);
        UserRangeChanged?.Invoke(this, null);
    });

    /// <summary>The document's range (null = Auto), applied without raising <see cref="UserRangeChanged"/>.</summary>
    public void ApplyDocumentRange(PreviewTimeRange? range)
    {
        PreviewTimeRange.Validate(range);
        if (range == _customRange) return;
        _customRange = range;
        if (range is null) ApplyAutoRange(seek: true);
        else ApplyCustomRange(range);
    }

    /// <summary>The effect's measured length; used only while the range is Auto.</summary>
    public void SetAutoLength(EffectLength length)
    {
        if (length == _autoLength) return;
        _autoLength = length;
        if (IsAutoRange) ApplyAutoRange(seek: false);
        else NotifyRangeMode();
    }

    private void SetUserRange(double start, double end)
    {
        var wasEndless = _endless;
        _endless = false;
        if (!SetRange(start, end))
        {
            _endless = wasEndless;
            return;
        }
        _customRange = new PreviewTimeRange(_start / _fps, _end / _fps);
        NotifyRangeMode();
        UserRangeChanged?.Invoke(this, _customRange);
    }

    private void ApplyCustomRange(PreviewTimeRange range)
    {
        _endless = false;
        SetRange(range.Start * _fps, range.End * _fps);
        NotifyRangeMode();
    }

    private void ApplyAutoRange(bool seek)
    {
        switch (_autoLength.Kind)
        {
            case EffectLengthKind.Ends:
                _endless = false;
                // The last frame is the first one at or after the end, so the whole effect is seen.
                SetRangeQuietly(0, Math.Max(1, Math.Ceiling(_autoLength.Seconds * _fps - 1e-9)), seek);
                break;
            case EffectLengthKind.NeverEnds:
                _endless = true;
                SetRangeQuietly(0, Math.Max(1, Math.Ceiling(Math.Max(Frame / _fps, 0) + EndlessWindowSeconds) * _fps), seek);
                break;
            default:
                _endless = false;
                if (_start != 0 || _end != FallbackEndFrames * _fps / 60)
                    SetRangeQuietly(0, Math.Max(1, FallbackEndFrames * _fps / 60), seek);
                break;
        }
        NotifyRangeMode();
    }

    // Changes the range without restarting the effect unless asked: a new measurement must not rewind a playing
    // preview, it only moves the point where the next pass starts.
    private void SetRangeQuietly(double start, double end, bool seek)
    {
        if (start == _start && end == _end) return;
        if (seek) { SetRange(start, end); return; }
        _start = start;
        _end = end;
        if (!_endless && Frame > _end) SetFrame(_end);
        OnPropertyChanged(nameof(RangeStart));
        OnPropertyChanged(nameof(RangeEnd));
        OnPropertyChanged(nameof(RangeStartSeconds));
        OnPropertyChanged(nameof(RangeEndSeconds));
        OnPropertyChanged(nameof(StartText));
        OnPropertyChanged(nameof(EndText));
        StateChanged?.Invoke(this, EventArgs.Empty);
    }

    private void GrowEndlessWindow()
    {
        var wanted = Math.Ceiling(Frame / _fps + EndlessWindowSeconds) * _fps;
        if (wanted <= _end || wanted > 1_000_000) return;
        _end = wanted;
        OnPropertyChanged(nameof(RangeEnd));
        OnPropertyChanged(nameof(RangeEndSeconds));
    }

    private void RescaleRangeForFps()
    {
        if (_customRange is { } custom)
        {
            _start = custom.Start * _fps;
            _end = custom.End * _fps;
        }
        else if (_autoLength.Kind == EffectLengthKind.Ends)
        {
            _start = 0;
            _end = Math.Max(1, Math.Ceiling(_autoLength.Seconds * _fps - 1e-9));
        }
        else return;
        SetFrame(Math.Clamp(Frame, _start, _endless ? double.MaxValue : _end));
        OnPropertyChanged(nameof(RangeStart));
        OnPropertyChanged(nameof(RangeEnd));
        OnPropertyChanged(nameof(RangeStartSeconds));
        OnPropertyChanged(nameof(RangeEndSeconds));
    }

    private void NotifyRangeMode()
    {
        OnPropertyChanged(nameof(IsAutoRange));
        OnPropertyChanged(nameof(AutoRange));
        OnPropertyChanged(nameof(IsEndless));
        OnPropertyChanged(nameof(AutoRangeText));
        OnPropertyChanged(nameof(AutoRangeTip));
        OnPropertyChanged(nameof(EndText));
    }
}
