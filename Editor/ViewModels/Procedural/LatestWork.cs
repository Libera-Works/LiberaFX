using LiberaFx.Converter.Cpu;

namespace LiberaFx.ViewModels.Procedural;

/// <summary>
/// Work that follows the edits without holding the editor: one at a time in the background, and after it only the newest
/// request. A newer request ends the steps of repeated pictures (#542) that the older one waits for, and the older one is
/// then not done. Used on the UI thread, where <paramref name="done"/> is called too.
/// </summary>
internal sealed class LatestWork<TRequest, TResult>(Func<TRequest, TResult> work, Action<TRequest, TResult> done)
{
    private (TRequest Request, bool Waits) _next;
    private Task _running = Task.CompletedTask;
    private CancellationTokenSource? _older;

    public Task Ask(TRequest request)
    {
        _next = (request, true);
        _older?.Cancel();
        return _running.IsCompleted ? _running = RunAsync() : _running;
    }

    private async Task RunAsync()
    {
        while (_next.Waits)
        {
            var request = _next.Request;
            _next = default;
            using var stop = _older = new();
            TResult result;
            try
            {
                result = await Task.Run(() =>
                {
                    using var _ = PictureRepeats.Until(stop.Token);
                    return work(request);
                });
            }
            catch (OperationCanceledException) when (stop.IsCancellationRequested) { continue; }
            finally { _older = null; }
            done(request, result);
        }
    }
}
