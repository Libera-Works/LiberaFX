using System.Net;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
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
            // The variable, then an isolated instance, then the setting (#339), which is off by default.
            foreach (var (own, instance, allowed, expected) in new (string?, string?, bool, bool)[]
                { (null, null, false, true), (null, null, true, false), ("1", null, true, true), (null, "1", true, true), ("0", "1", false, false) })
            {
                Environment.SetEnvironmentVariable(loopback, own);
                Environment.SetEnvironmentVariable(isolated, instance);
                using var host = new PreviewHost(allowOtherComputers: allowed);
                if (host.LoopbackOnly != expected || host.ActualEndpoint.Contains("<editor-ip>", StringComparison.Ordinal) == expected)
                    throw new InvalidOperationException($"{loopback}={own}, {isolated}={instance}, setting {allowed}: loopback only must be {expected}.");
            }
        }
        finally
        {
            Environment.SetEnvironmentVariable(loopback, before.Item1);
            Environment.SetEnvironmentVariable(isolated, before.Item2);
        }
    }

    // #339: off at first, saved at once without the ports being edited, and the saved ports do not lose it.
    private static void VerifyOtherComputersSetting()
    {
        var directory = Path.Combine(Path.GetTempPath(), $"liberafx-server-settings-{Guid.NewGuid():N}");
        var path = Path.Combine(directory, "server-settings.json");
        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException("Server settings: " + message);
        }
        try
        {
            Directory.CreateDirectory(directory);
            File.WriteAllText(path, """{"McpPort": 9001, "PreviewPort": 9002}"""); // a file from before the setting
            var settings = new ServerSettingsService(path);
            Require(!settings.AllowPreviewFromOtherComputers && settings.StartupPreviewPort == 9002, "other computers are not allowed at first.");
            var changes = 0;
            settings.PropertyChanged += (_, e) => changes += e.PropertyName == nameof(ServerSettingsService.AllowPreviewFromOtherComputers) ? 1 : 0;
            settings.PreviewPort = "9003";
            settings.AllowPreviewFromOtherComputers = true;
            settings.AllowPreviewFromOtherComputers = true;
            var next = new ServerSettingsService(path);
            Require(changes == 1 && next.AllowPreviewFromOtherComputers, "switching it on is saved at once.");
            Require(next.StartupPreviewPort == 9002, "switching it does not save an edited port.");
            settings.Save();
            next = new ServerSettingsService(path);
            Require(next.StartupPreviewPort == 9003 && next.AllowPreviewFromOtherComputers, "saving the ports keeps it.");
            next.AllowPreviewFromOtherComputers = false;
            Require(!new ServerSettingsService(path).AllowPreviewFromOtherComputers, "switching it off is saved.");
        }
        finally { Directory.Delete(directory, true); }
    }

    // #339: the port opens for this PC only; the setting applies while the server runs, and engines on this PC stay connected.
    // "Every network" is ::1 here, so that Windows does not ask about the firewall.
    private static async Task VerifyPreviewAccessChangeAsync()
    {
        const string loopback = "LIBERAFX_PREVIEW_LOOPBACK_ONLY";
        var before = Environment.GetEnvironmentVariable(loopback);
        Environment.SetEnvironmentVariable(loopback, null);
        var probe = new TcpListener(IPAddress.Loopback, 0);
        probe.Start();
        var port = ((IPEndPoint)probe.LocalEndpoint).Port;
        probe.Stop();
        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException("Preview access: " + message);
        }
        string Listening() => string.Join(" ", System.Net.NetworkInformation.IPGlobalProperties.GetIPGlobalProperties().GetActiveTcpListeners()
            .Where(endpoint => endpoint.Port == port).Select(endpoint => endpoint.Address.ToString()).Distinct().Order(StringComparer.Ordinal));
        using var host = new PreviewHost(port) { Everywhere = IPAddress.IPv6Loopback };
        using var cancellation = new CancellationTokenSource(TimeSpan.FromSeconds(25));
        var token = cancellation.Token;
        async Task<ClientWebSocket> ConnectAsync(string address)
        {
            var socket = new ClientWebSocket();
            socket.Options.SetRequestHeader("X-LiberaFx-Preview-Token", host.AccessToken);
            socket.Options.RemoteCertificateValidationCallback = (_, certificate, _, _) => certificate is not null &&
                Convert.ToHexString(SHA256.HashData(certificate.GetRawCertData())) == host.Fingerprint;
            try { await socket.ConnectAsync(new Uri($"wss://{address}:{port}/preview?protocol=3&unrealPackagePreview=1"), token); }
            catch { socket.Dispose(); throw; }
            return socket;
        }
        async Task<CompiledPreviewKind> KindAsync(ClientWebSocket socket)
        {
            using var message = new MemoryStream();
            var buffer = new byte[16384];
            WebSocketReceiveResult part;
            do
            {
                part = await socket.ReceiveAsync(buffer, token);
                message.Write(buffer, 0, part.Count);
            } while (!part.EndOfMessage);
            return (CompiledPreviewKind)message.ToArray()[6];
        }
        async Task NextAsync(ClientWebSocket socket, CompiledPreviewKind expected, string when)
        {
            CompiledPreviewKind kind;
            while ((kind = await KindAsync(socket)) == CompiledPreviewKind.Control) { }
            Require(kind == expected, $"{when}: {expected} must come next, not {kind}.");
        }
        try
        {
            var model = new MainViewModel();
            await host.StartAsync(model);
            Require(Listening() == "127.0.0.1 ::1", "the port is open for this PC only at first, not on " + Listening());
            using var four = await ConnectAsync("127.0.0.1");
            using var six = await ConnectAsync("[::1]");
            await NextAsync(four, CompiledPreviewKind.Program, "connected");
            await NextAsync(six, CompiledPreviewKind.Program, "connected");

            await host.AllowOtherComputersAsync(true);
            Require(Listening() == "::1", "the setting opens the other listener, not " + Listening());
            Require(host.ActualEndpoint == $"wss://<editor-ip>:{port}/preview", "the shown address follows the setting.");
            // The open connections carry on: the next frame is this playback change, not a new program.
            await Dispatcher.UIThread.InvokeAsync(() => model.Playback.Frame = 5);
            await NextAsync(four, CompiledPreviewKind.Playback, "switched on");
            await NextAsync(six, CompiledPreviewKind.Playback, "switched on");
            host.IsThisPc = _ => false;
            using var away = await ConnectAsync("[::1]");
            await NextAsync(away, CompiledPreviewKind.Program, "another computer");
            host.IsThisPc = IPAddress.IsLoopback;

            await host.AllowOtherComputersAsync(false);
            Require(Listening() == "127.0.0.1 ::1", "switched off, the port is open for this PC only, not on " + Listening());
            Require(host.ActualEndpoint == $"wss://127.0.0.1:{port}/preview", "the shown address follows the setting back.");
            var closed = false;
            try { while (!closed) closed = (await away.ReceiveAsync(new byte[16384], token)).MessageType == WebSocketMessageType.Close; }
            catch (WebSocketException) { closed = true; }
            Require(closed, "another computer is disconnected when the setting goes off.");
            await Dispatcher.UIThread.InvokeAsync(() => model.Playback.Frame = 6);
            await NextAsync(four, CompiledPreviewKind.Playback, "switched off");
            await NextAsync(six, CompiledPreviewKind.Playback, "switched off");
            using (var again = await ConnectAsync("127.0.0.1")) await NextAsync(again, CompiledPreviewKind.Program, "a new connection");

            await host.StopAsync();
            Require(Listening().Length == 0, "nothing listens after the stop.");

            // A port that cannot be opened that way (an address this PC does not have): an error, and the preview listens as before.
            using var refused = new PreviewHost(port) { Everywhere = IPAddress.Parse("192.0.2.1") };
            await refused.StartAsync(model);
            try
            {
                var failed = false;
                try { await refused.AllowOtherComputersAsync(true); }
                catch (Exception) { failed = true; }
                Require(failed && refused.LoopbackOnly && Listening() == "127.0.0.1 ::1", "a failed change must keep the port, not " + Listening());
            }
            finally { await refused.StopAsync(); }
        }
        finally
        {
            await host.StopAsync();
            Environment.SetEnvironmentVariable(loopback, before);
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
