using System.IO.Pipes;
using System.Text;

namespace LiberaFx.Services.Preview;

public sealed class PreviewDiscoveryPipe : IDisposable
{
    public const string Prefix = "LiberaFX.Preview.";
    public const string Request = "liberafx_preview_connection\n";
    /// <summary>#237: the public TLS certificate (PEM). Godot's WebSocket client cannot pin a fingerprint, so it
    /// asks for the certificate and checks its SHA-256 against the invitation's fingerprint before trusting it.</summary>
    public const string CertificateRequest = "liberafx_preview_certificate\n";
    private const int MaximumRequestBytes = 64;
    private readonly CancellationTokenSource _stop = new();
    private readonly NamedPipeServerStream? _pipe;
    private readonly Task _task;
    private int _disposed;
    public string Name { get; }

    public PreviewDiscoveryPipe(string endpoint, string accessToken, string fingerprint, string? name = null,
        string? certificatePem = null)
    {
        Name = name ?? Prefix + Environment.ProcessId;
        var invitation = PreviewConnectionInvitation.Create(endpoint, accessToken, fingerprint);
        var certificate = certificatePem is null ? null : Encoding.UTF8.GetBytes(certificatePem.Trim() + "\n");
        if (OperatingSystem.IsWindows())
            _pipe = new NamedPipeServerStream(Name, PipeDirection.InOut, 1,
                PipeTransmissionMode.Byte, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
        _task = OperatingSystem.IsWindows()
            ? Task.Run(() => ServeAsync(_pipe!, Encoding.UTF8.GetBytes(invitation + "\n"), certificate, _stop.Token))
            : Task.CompletedTask;
    }

    private static async Task ServeAsync(NamedPipeServerStream pipe, byte[] reply, byte[]? certificate,
        CancellationToken cancellation)
    {
        try
        {
            while (!cancellation.IsCancellationRequested)
            {
                await pipe.WaitForConnectionAsync(cancellation);
                using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellation);
                timeout.CancelAfter(TimeSpan.FromSeconds(2));
                try
                {
                    var request = await ReadRequestAsync(pipe, timeout.Token);
                    if (request == Request)
                        await pipe.WriteAsync(reply, timeout.Token);
                    else if (request == CertificateRequest && certificate is not null)
                        await pipe.WriteAsync(certificate, timeout.Token);
                }
                catch (IOException) { }
                catch (OperationCanceledException) when (!cancellation.IsCancellationRequested) { } // the client left or timed out: serve the next one
                finally
                {
                    if (pipe.IsConnected) pipe.Disconnect();
                }
            }
        }
        catch (OperationCanceledException) when (cancellation.IsCancellationRequested) { } // shutting down
    }

    /// <summary>One request line (at most 64 bytes, ending in a newline); anything else is no request.</summary>
    private static async Task<string?> ReadRequestAsync(NamedPipeServerStream pipe, CancellationToken cancellation)
    {
        var bytes = new byte[MaximumRequestBytes];
        var count = 0;
        var one = new byte[1];
        while (count < bytes.Length)
        {
            if (await pipe.ReadAsync(one, cancellation) == 0) return null;
            bytes[count++] = one[0];
            if (one[0] == (byte)'\n') return Encoding.ASCII.GetString(bytes, 0, count);
        }
        return null;
    }

    public void Dispose()
    {
        if (Interlocked.Exchange(ref _disposed, 1) != 0) return;
        _stop.Cancel();
        try { _task.GetAwaiter().GetResult(); }
        finally
        {
            _pipe?.Dispose();
            _stop.Dispose();
        }
    }
}
