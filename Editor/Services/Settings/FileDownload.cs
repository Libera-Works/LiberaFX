using System.Net.Http.Headers;

namespace LiberaFx.Services.Settings;

/// <summary>Gets a file after the user's click. The request says nothing about the user or the project.</summary>
internal static class FileDownload
{
    // A connection that gives nothing for this long is given up.
    private static readonly TimeSpan Silence = TimeSpan.FromSeconds(60);

    public static HttpMessageHandler Network() => new SocketsHttpHandler { UseCookies = false, ConnectTimeout = TimeSpan.FromSeconds(20) };

    /// <summary>Writes what is at <paramref name="address"/> to <paramref name="file"/>. Stops when it is longer than <paramref name="size"/>: the caller checks what came.</summary>
    /// <exception cref="HttpRequestException">It did not work, whatever the reason.</exception>
    public static async Task RunAsync(HttpMessageHandler handler, Uri address, long size, Stream file, IProgress<double>? progress, CancellationToken cancel)
    {
        using var client = new HttpClient(handler) { Timeout = Timeout.InfiniteTimeSpan };
        client.DefaultRequestHeaders.UserAgent.Add(new ProductInfoHeaderValue("LiberaFx", "1.0"));
        using var wait = CancellationTokenSource.CreateLinkedTokenSource(cancel);
        try
        {
            wait.CancelAfter(Silence);
            using var answer = await client.GetAsync(address, HttpCompletionOption.ResponseHeadersRead, wait.Token);
            answer.EnsureSuccessStatusCode();
            await using var from = await answer.Content.ReadAsStreamAsync(wait.Token);
            var buffer = new byte[1 << 16];
            while (file.Length <= size)
            {
                wait.CancelAfter(Silence);
                var read = await from.ReadAsync(buffer, wait.Token);
                if (read == 0) break;
                await file.WriteAsync(buffer.AsMemory(0, read), wait.Token);
                progress?.Report(Math.Min(1, (double)file.Length / size));
            }
            cancel.ThrowIfCancellationRequested();
        }
        catch (OperationCanceledException) when (!cancel.IsCancellationRequested) { throw new HttpRequestException("The server did not answer in time."); }
        catch (HttpIOException error) { throw new HttpRequestException(error.Message, error); }
    }
}
