namespace LiberaFx.ViewModels.Procedural;

/// <summary>
/// Work that follows the edits without holding the editor: one at a time in the background, and after it only the newest
/// request. Used on the UI thread, where <paramref name="done"/> is called too.
/// </summary>
internal sealed class LatestWork<TRequest, TResult>(Func<TRequest, TResult> work, Action<TRequest, TResult> done)
{
    private (TRequest Request, bool Waits) _next;
    private Task _running = Task.CompletedTask;

    public Task Ask(TRequest request)
    {
        _next = (request, true);
        return _running.IsCompleted ? _running = RunAsync() : _running;
    }

    private async Task RunAsync()
    {
        while (_next.Waits)
        {
            var request = _next.Request;
            _next = default;
            done(request, await Task.Run(() => work(request)));
        }
    }
}
