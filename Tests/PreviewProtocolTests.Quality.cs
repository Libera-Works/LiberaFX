using System.Net;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Main;

internal static partial class PreviewProtocolTests
{
    // #145: the editor's tier reaches an engine before the program it applies to, so an engine that starts playing while
    // it loads the program spawns its first particles at the chosen tier.
    private static async Task VerifyQualityBeforeProgramAsync()
    {
        var probe = new TcpListener(IPAddress.Loopback, 0);
        probe.Start();
        var port = ((IPEndPoint)probe.LocalEndpoint).Port;
        probe.Stop();
        using var host = new PreviewHost(port);
        var model = new MainViewModel();
        using var cancellation = new CancellationTokenSource(TimeSpan.FromSeconds(25));
        var token = cancellation.Token;
        try
        {
            await host.StartAsync(model);
            await Dispatcher.UIThread.InvokeAsync(() => model.Playback.Quality = 2); // Medium = tier 1
            var fingerprint = Convert.FromHexString(host.Fingerprint);
            using var socket = new ClientWebSocket();
            socket.Options.SetRequestHeader("X-LiberaFx-Preview-Token", host.AccessToken);
            socket.Options.RemoteCertificateValidationCallback = (_, certificate, _, _) =>
                certificate is not null && CryptographicOperations.FixedTimeEquals(
                    SHA256.HashData(certificate.GetRawCertData()), fingerprint);
            await socket.ConnectAsync(new Uri($"wss://localhost:{port}/preview?protocol=3&unrealPackagePreview=1"), token);
            await socket.SendAsync(Encoding.UTF8.GetBytes("""
                {"type":"hello","engine":"Unreal","role":"editor","version":1,"capabilities":["unrealPackagePreview"]}
                """), WebSocketMessageType.Text, true, token);

            // Frames up to and including the next Program; the quality controls seen on the way.
            async Task<List<int>> UntilProgramAsync()
            {
                var tiers = new List<int>();
                while (true)
                {
                    using var stream = new MemoryStream();
                    var buffer = new byte[16384];
                    ValueWebSocketReceiveResult result;
                    do
                    {
                        result = await socket.ReceiveAsync(buffer.AsMemory(), token);
                        stream.Write(buffer, 0, result.Count);
                    } while (!result.EndOfMessage);
                    var bytes = stream.ToArray();
                    if (result.MessageType != WebSocketMessageType.Binary || bytes.Length < CompiledPreviewProtocol.HeaderSize) continue;
                    var kind = (CompiledPreviewKind)bytes[6];
                    if (kind == CompiledPreviewKind.Program) return tiers;
                    if (kind != CompiledPreviewKind.Control) continue;
                    using var control = JsonDocument.Parse(bytes.AsMemory(CompiledPreviewProtocol.HeaderSize));
                    if (control.RootElement.GetProperty("type").GetString() == "preview_quality")
                        tiers.Add(control.RootElement.GetProperty("tier").GetInt32());
                }
            }

            var first = await UntilProgramAsync();
            if (first.LastOrDefault(-2) != 1)
                throw new InvalidOperationException($"The tier did not reach the engine before its first program ({string.Join(",", first)}).");
            await Dispatcher.UIThread.InvokeAsync(() => model.RequireGraph().CreateNode(GraphNodeKind.Float));
            var second = await UntilProgramAsync();
            if (second.LastOrDefault(-2) != 1)
                throw new InvalidOperationException($"A replaced program did not follow the tier ({string.Join(",", second)}).");
            socket.Abort();
        }
        finally
        {
            await host.StopAsync();
            await Dispatcher.UIThread.InvokeAsync(model.DisposeStorageFiles);
        }
    }
}
