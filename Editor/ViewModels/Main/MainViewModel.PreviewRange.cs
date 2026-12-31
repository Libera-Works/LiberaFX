using System.ComponentModel;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Main;

// #178 the preview time range: the active document's saved range (or Auto) drives the shared playback, a range the
// user types is saved into the document (undoable), and Auto measures the effect's length on the native runtime in
// the background whenever the effect changes.
public partial class MainViewModel
{
    private const int PreviewLengthDebounceMs = 400;
    private GraphWorkspaceViewModel? _rangeDocument;
    private GraphSnapshot? _measuredContent;
    private CancellationTokenSource? _lengthMeasurement;
    private bool _previewRangeWired;

    private void WirePreviewRange()
    {
        if (_previewRangeWired) return;
        _previewRangeWired = true;
        FormulaClock.Follow(Playback); // #621: the fields with a formula show their value at this time
        Playback.UserRangeChanged += (_, range) =>
        {
            // Typing a range or choosing Auto is a document edit: it is saved with the effect and can be undone.
            if (_rangeDocument is { } document && document.PreviewRange != range) document.SetRootPreviewRange(range);
        };
        Playback.PropertyChanged += (_, e) =>
        {
            if (e.PropertyName == nameof(EditorPlayback.FramesPerSecond)) ScheduleEffectLength(force: true, reset: false);
        };
    }

    private void ObservePreviewRange(GraphWorkspaceViewModel? previous, GraphWorkspaceViewModel next)
    {
        WirePreviewRange();
        if (previous is not null)
        {
            previous.PropertyChanged -= OnRangeDocumentPropertyChanged;
            previous.History.StateChanged -= OnRangeDocumentHistoryChanged;
        }
        _rangeDocument = next;
        next.PropertyChanged += OnRangeDocumentPropertyChanged;
        next.History.StateChanged += OnRangeDocumentHistoryChanged;
        Playback.ApplyDocumentRange(next.PreviewRange);
        _measuredContent = null;
        ScheduleEffectLength(force: true, reset: true);
    }

    private void OnRangeDocumentPropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.PreviewRange) && sender is GraphWorkspaceViewModel document &&
            ReferenceEquals(document, _rangeDocument))
            Playback.ApplyDocumentRange(document.PreviewRange);
    }

    private void OnRangeDocumentHistoryChanged(object? sender, EventArgs e)
    {
        if (_rangeDocument is not { } document) return;
        // Undo/redo of a range edit restores the snapshot without a property-level setter.
        Playback.ApplyDocumentRange(document.PreviewRange);
        ScheduleEffectLength(force: false, reset: false);
    }

    /// <summary>Measures the active effect's length again (debounced); unchanged content is not measured twice. An edit
    /// keeps the last length until the new one arrives, so the range does not jump while measuring.</summary>
    private void ScheduleEffectLength(bool force, bool reset)
    {
        if (_rangeDocument is not { } document) return;
        GraphSnapshot content;
        try { content = PreviewMotionGraph.Strip(document.CreateSnapshot()) with { PreviewRange = null, PreviewMotion = null }; }
        catch (InvalidOperationException) { return; }
        if (!force && _measuredContent is { } measured && GraphSnapshot.ContentEquals(measured, content)) return;
        _measuredContent = content;
        _lengthMeasurement?.Cancel();
        var cancellation = _lengthMeasurement = new CancellationTokenSource();
        var fps = Playback.FramesPerSecond;
        if (reset)
        {
            Playback.SetAutoLength(EffectLength.Unknown);
            SetSlowStages([]);
            SetOwnFailure(null, []);
        }
        _ = MeasureEffectLengthAsync(content, fps, cancellation.Token);
    }

    // #328, #445: why the editor cannot play the effect itself, in the editor's language, with the node when one gave the error.
    internal static string DescribePlayError(Exception error, GraphSnapshot? graph = null) => error switch
    {
        NativeHostException { NeedsGameCode: true } => LocalizationService.Shared.Get("Editor.GameCode.CannotPlay"),
        NativeHostException { Failure: { } failure } => failure.Describe(graph is null ? null : failure.Locate(graph)),
        _ => error.Message
    };

    private async Task MeasureEffectLengthAsync(GraphSnapshot content, double fps, CancellationToken cancellation)
    {
        EffectLength length;
        try
        {
            await Task.Delay(PreviewLengthDebounceMs, cancellation);
            if (!PreviewNativeLibrary.TryResolveLibraryPath(out var library, out var error))
                length = new(EffectLengthKind.Unavailable, Reason: error);
            else
                length = await Task.Run(() => EffectLengthMeasurement.Measure(content, library!, fps,
                    cancellation: cancellation), cancellation);
        }
        catch (OperationCanceledException) { return; }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or NotSupportedException or
            ArgumentException or DllNotFoundException or EntryPointNotFoundException or BadImageFormatException)
        {
            length = new(EffectLengthKind.Unavailable, Reason: DescribePlayError(ex, content), Failure: (ex as NativeHostException)?.Failure);
        }
        if (cancellation.IsCancellationRequested) return;
        Dispatcher.UIThread.Post(() =>
        {
            if (cancellation.IsCancellationRequested) return;
            Playback.SetAutoLength(length);
            SetSlowStages(length.SlowStages ?? []);
            SetOwnFailure(length.Failure, length.Values ?? []);
        });
    }
}
