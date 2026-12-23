using System.Net.Http.Headers;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Settings;

/// <summary>#327: gets the compiler for shader functions from its publisher, after the user's click only. The request says nothing about the user or the project.</summary>
public static class ShaderCheckCompilerDownload
{
    /// <summary>Tests answer the request here; nothing in the tests reaches the network.</summary>
    internal static Func<HttpMessageHandler> Handler { get; set; } = () => new SocketsHttpHandler { UseCookies = false, ConnectTimeout = TimeSpan.FromSeconds(20) };

    // A connection that gives nothing for this long is given up.
    private static readonly TimeSpan Silence = TimeSpan.FromSeconds(60);

    public static async Task RunAsync(IProgress<double> progress, CancellationToken cancel)
    {
        var expected = ShaderCheckCompiler.File;
        using var client = new HttpClient(Handler()) { Timeout = Timeout.InfiniteTimeSpan };
        client.DefaultRequestHeaders.UserAgent.Add(new ProductInfoHeaderValue("LiberaFx", "1.0"));
        using var wait = CancellationTokenSource.CreateLinkedTokenSource(cancel);
        try
        {
            wait.CancelAfter(Silence);
            using var answer = await client.GetAsync(expected.Address, HttpCompletionOption.ResponseHeadersRead, wait.Token);
            answer.EnsureSuccessStatusCode();
            await using var from = await answer.Content.ReadAsStreamAsync(wait.Token);
            await using var file = ShaderCheckCompiler.CreateDownload();
            var buffer = new byte[1 << 16];
            while (true)
            {
                wait.CancelAfter(Silence);
                var read = await from.ReadAsync(buffer, wait.Token);
                if (read == 0) break;
                await file.WriteAsync(buffer.AsMemory(0, read), wait.Token);
                // Longer than the expected file: Install refuses it, and the rest is not needed for that.
                if (file.Length > expected.Size) break;
                progress.Report((double)file.Length / expected.Size);
            }
            cancel.ThrowIfCancellationRequested();
            await Task.Run(() => ShaderCheckCompiler.Install(file), CancellationToken.None);
        }
        catch (OperationCanceledException) when (!cancel.IsCancellationRequested) { throw new HttpRequestException("The server did not answer in time."); }
        catch (HttpIOException error) { throw new HttpRequestException(error.Message, error); }
    }

    /// <summary>The same file, brought by the user: for a computer without internet.</summary>
    public static Task UseFileAsync(Stream zip) => Task.Run(() => ShaderCheckCompiler.Install(zip));
}
