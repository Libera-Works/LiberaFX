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
    // A listener on every network makes Windows ask about the firewall for each new folder the editor starts from.
    private static void VerifyLoopbackChoice()
    {
        const string loopback = "LIBERAFX_PREVIEW_LOOPBACK_ONLY", isolated = "LIBERAFX_DEBUG_ISOLATED_INSTANCE";
        var before = (Environment.GetEnvironmentVariable(loopback), Environment.GetEnvironmentVariable(isolated));
        try
        {
            foreach (var (own, instance, expected) in new (string?, string?, bool)[]
                { (null, null, false), ("1", null, true), (null, "1", true), ("0", "1", false) })
            {
                Environment.SetEnvironmentVariable(loopback, own);
                Environment.SetEnvironmentVariable(isolated, instance);
                if (PreviewHost.LoopbackOnly != expected)
                    throw new InvalidOperationException($"{loopback}={own}, {isolated}={instance}: loopback only must be {expected}.");
            }
        }
        finally
        {
            Environment.SetEnvironmentVariable(loopback, before.Item1);
            Environment.SetEnvironmentVariable(isolated, before.Item2);
        }
    }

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
            await Dispatcher.UIThread.InvokeAsync(() =>
            {
                model.Playback.Quality = 2; // Medium = tier 1
                model.Playback.LodDistanceText = "35"; // #146/#185 LOD distance preview, metres
                if (model.Playback.Snapshot.LodDistance != 35)
                    throw new InvalidOperationException("The LOD distance field does not set the preview distance.");
            });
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
            var distances = new List<double>();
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
                    if (control.RootElement.GetProperty("type").GetString() == "preview_lod_distance")
                        distances.Add(control.RootElement.GetProperty("distance").GetDouble());
                }
            }

            var first = await UntilProgramAsync();
            if (first.LastOrDefault(-2) != 1)
                throw new InvalidOperationException($"The tier did not reach the engine before its first program ({string.Join(",", first)}).");
            if (distances.LastOrDefault(-2) != 35)
                throw new InvalidOperationException($"The LOD distance did not reach the engine before its first program ({string.Join(",", distances)}).");
            await Dispatcher.UIThread.InvokeAsync(() =>
            {
                model.Playback.LodDistanceText = "Auto";
                if (model.Playback.Snapshot.LodDistance != -1) throw new InvalidOperationException("Auto does not clear the LOD distance.");
            });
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
