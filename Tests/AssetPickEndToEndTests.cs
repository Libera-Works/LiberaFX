using System.Buffers.Binary;
using System.Net;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Avalonia;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.Models.Commands;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Tests;

// #210: the editor's engine asset pick from start to end, on the real paths a user takes:
// - connect: a Godot editor connects to the preview host over its WebSocket (TLS, token) and says hello with assets and
//   resourceIdentity; the editor asks it for its project on its own;
// - pick: the Content window, opened for the Engine Model's asset slot, searches the engine and assigns its model;
//   the pick is recorded for the Godot project;
// - export: Export VFX writes AssetPick.godot.lfxp through the file picker;
// - play: Godot's asset_pick_play_smoke imports that file as a game does and draws the picked mesh
//   (CommentImageSmokeTests --asset-pick <dir> writes it).
// The Godot editor is played by this test: it answers the catalog, details and project requests as the Godot plugin does.
internal static class AssetPickEndToEndTests
{
    public const string MeshPath = "res://asset_pick_rock.tres";
    public const string FileName = "AssetPick.godot.lfxp";

    public static void Run(string directory)
    {
        Directory.CreateDirectory(directory);
        if (Application.Current is null)
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
        var task = RunAsync(Path.GetFullPath(directory));
        if (!task.IsCompleted)
        {
            var frame = new DispatcherFrame();
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(60));
            using var registration = timeout.Token.Register(() => Dispatcher.UIThread.Post(() => frame.Continue = false));
            _ = task.ContinueWith(_ => Dispatcher.UIThread.Post(() => frame.Continue = false), TaskScheduler.Default);
            Dispatcher.UIThread.PushFrame(frame);
        }
        if (!task.IsCompleted) throw new TimeoutException("The asset pick end-to-end test timed out.");
        task.GetAwaiter().GetResult();
        Console.WriteLine($"Asset pick end-to-end test passed: {Path.Combine(directory, FileName)}");
    }

    private static async Task RunAsync(string directory)
    {
        var projectId = Guid.NewGuid();
        var main = new MainViewModel();
        var coordinator = main.AssetBrowser;
        using var portProbe = new TcpListener(IPAddress.Loopback, 0);
        portProbe.Start();
        var port = ((IPEndPoint)portProbe.LocalEndpoint).Port;
        portProbe.Stop();
        using var preview = new PreviewHost(port);
        using var socket = new ClientWebSocket();
        socket.Options.SetRequestHeader("X-LiberaFx-Preview-Token", preview.AccessToken);
        socket.Options.RemoteCertificateValidationCallback = (_, certificate, _, _) =>
            certificate is not null && string.Equals(Convert.ToHexString(SHA256.HashData(certificate.GetRawCertData())),
                preview.Fingerprint, StringComparison.OrdinalIgnoreCase);
        using var stop = new CancellationTokenSource(TimeSpan.FromSeconds(50));
        Task? editor = null;
        Guid peer = Guid.Empty;
        try
        {
            // The user's project: a Direct Draw with an Engine Model, opened from disk.
            var file = Path.Combine(directory, FileName);
            var projectFile = Path.Combine(directory, "AssetPick" + ProjectFileService.FileExtension);
            var authored = new GraphWorkspaceViewModel(new UndoRedoManager());
            authored.InitializeFromSnapshot(DirectDrawTests.Sample(out _, "model"));
            await using (var stream = File.Create(projectFile))
                await new ProjectFileService().SaveAsync(stream, authored);
            main.SetStorageProvider(LocalPicker.Create(file));
            await main.OpenProjectPathAsync(projectFile);
            var graph = main.RequireGraph();
            Require(graph.SetTargetEngine("Unreal", false) && graph.SetTargetEngine("Unity", false), "Target Godot only.");
            var model = graph.Nodes.Single(node => node.Definition.TypeName == "EngineModel");

            // Connect.
            await preview.StartAsync(main);
            await socket.ConnectAsync(new Uri($"wss://127.0.0.1:{port}/preview?protocol=3"), stop.Token);
            await socket.SendAsync(Encoding.UTF8.GetBytes(
                """{"type":"hello","engine":"Godot","role":"editor","version":1,"capabilities":["assets","resourceIdentity"],"viewerName":"Godot pick"}"""),
                WebSocketMessageType.Text, true, stop.Token);
            editor = FakeGodotEditorAsync(socket, projectId, stop.Token);
            AssetBrowserCoordinator.EngineConnection? connection = null;
            for (var attempt = 0; attempt < 500 && connection?.ReadyProject is null; attempt++)
            {
                await Task.Delay(10, stop.Token);
                connection = coordinator.ConnectedEngines().SingleOrDefault();
            }
            Require(connection?.ReadyProject == new EngineProjectIdentity("Godot", projectId),
                "On connecting, the editor did not ask the Godot editor for its project.");
            peer = connection!.ClientId;

            // Pick: the Content window for the model's asset slot, as the inspector's Pick opens it.
            graph.SelectNode(model);
            var target = ResourceAssignment.TargetForParameter(model, "assetPath");
            Require(target is not null, "The Engine Model's asset slot is not a resource target.");
            coordinator.SelectPeer(peer);
            var request = coordinator.BeginForParameter(main.ActiveDocument!, graph, model, "assetPath", target!, "model", () => true);
            Require(request is not null, "The Content window did not open for the asset slot.");
            var window = coordinator.ViewModel;
            await window.SearchCommand.ExecuteAsync(null);
            Require(window.Assets.Count == 1 && window.Assets[0].Path == MeshPath, "The Godot catalog did not list the model.");
            // The user clicks the model in the list: the window asks the engine for its details.
            window.SelectedAsset = null;
            window.SelectedAsset = window.Assets[0];
            for (var attempt = 0; attempt < 500 && !window.AssignCommand.CanExecute(null); attempt++)
                await Task.Delay(10, stop.Token);
            Require(window.AssignCommand.CanExecute(null), $"The pick cannot be assigned: {window.Status}; {window.AssignmentHint}; {window.CallerHint}; stale {request!.IsStale}; targets {window.AssignmentTargets.Count}; peer {window.SelectedPeer?.ClientId == peer}; asset {window.SelectedAsset?.Path}");
            SteadyIds.GoOnAt(100_000); // the resource of the pick gets its id here
            window.AssignCommand.Execute(null);
            var identities = graph.ResourceIdentities;
            Require(identities is { Uses.Count: 1, ResourceBindings.Count: 1 } &&
                identities.Uses[0].NodeId == model.Id && identities.Uses[0].Location == "assetPath" &&
                identities.ResourceBindings[0].Project == new EngineProjectIdentity("Godot", projectId) &&
                identities.ResourceBindings[0].Binding.Value == MeshPath,
                $"The pick was not recorded for the Godot project ({window.Status}).");

            // Export: Export VFX, with the file picker answering a file in the directory.
            File.Delete(file);
            await main.ExportVfxAsync();
            Require(File.Exists(file), $"Export VFX did not write {FileName}: {main.FileStatus}");
            var bytes = await File.ReadAllBytesAsync(file, stop.Token);
            Require(SpawnableGroupPackageBinary.Deserialize(bytes).TargetEngine == "Godot", "The package does not name Godot.");
            Require(Encoding.UTF8.GetString(bytes).Contains(MeshPath, StringComparison.Ordinal),
                "The Godot package does not carry the picked model.");

            // #398: a package that Core refuses is not written; the file from before stays, and the status says why.
            var folder = Path.GetDirectoryName(file)!;
            var files = Directory.GetFiles(folder).Order().ToArray();
            LiberaFx.Services.Native.PackageLoadCheck.Loader = _ => 2;
            try { await main.ExportVfxAsync(); }
            finally { LiberaFx.Services.Native.PackageLoadCheck.Loader = null; }
            var kept = await File.ReadAllBytesAsync(file, stop.Token);
            Require(bytes.SequenceEqual(kept) &&
                files.SequenceEqual(Directory.GetFiles(folder).Order()), "A refused export leaves the file from before, and no other.");
            var name = EnginePackageExport.BaseName(main.ActiveDocument!.FileName);
            Require(main.FileStatus.Contains(LocalizationService.Shared.Get("Messages.Error.PackageInvalid", name, "Godot"), StringComparison.Ordinal),
                "The status names the effect and the reason: " + main.FileStatus);
        }
        finally
        {
            stop.Cancel();
            socket.Abort();
            if (editor is not null)
                try { await editor; }
                catch (OperationCanceledException) { }
                catch (WebSocketException) { }
                catch (ObjectDisposedException) { }
            await preview.StopAsync().WaitAsync(TimeSpan.FromSeconds(5));
            if (peer != Guid.Empty) main.PreviewAssets.Disconnect(peer);
            main.DisposeStorageFiles();
        }
    }

    // The Godot editor's side of the requests a pick makes (liberafx_live_preview.gd answers these in Godot).
    private static async Task FakeGodotEditorAsync(ClientWebSocket client, Guid project, CancellationToken cancellation)
    {
        var buffer = new byte[2 * 1024 * 1024];
        var asset = new { path = MeshPath, name = "Rock", assetClass = "model", engine = "Godot" };
        while (!cancellation.IsCancellationRequested && client.State == WebSocketState.Open)
        {
            var length = 0;
            WebSocketReceiveResult result;
            do
            {
                result = await client.ReceiveAsync(new ArraySegment<byte>(buffer, length, buffer.Length - length), cancellation);
                if (result.MessageType == WebSocketMessageType.Close) return;
                length += result.Count;
                if (length == buffer.Length) return;
            } while (!result.EndOfMessage);
            if (result.MessageType != WebSocketMessageType.Binary || length < CompiledPreviewProtocol.HeaderSize ||
                BinaryPrimitives.ReadUInt16LittleEndian(buffer.AsSpan(6)) != (ushort)CompiledPreviewKind.Scene)
                continue;
            var payloadLength = checked((int)BinaryPrimitives.ReadUInt32LittleEndian(buffer.AsSpan(44)));
            if (payloadLength <= 0 || payloadLength != length - CompiledPreviewProtocol.HeaderSize) continue;
            using var command = JsonDocument.Parse(buffer.AsMemory(CompiledPreviewProtocol.HeaderSize, payloadLength));
            var root = command.RootElement;
            if (!root.TryGetProperty("requestId", out var id)) continue;
            var requestId = id.GetGuid();
            object? response = root.GetProperty("type").GetString() switch
            {
                "resource_identity_project" => new
                {
                    type = "resource_identity_result", requestId, operation = root.GetProperty("operation").GetString(),
                    status = "Ready", projectState = "Ready", project = new { engine = "Godot", projectId = project.ToString("D") }
                },
                "asset_catalog" => new
                {
                    type = "asset_result", requestId, operation = "catalog", total = 1, offset = 0,
                    assets = new[] { asset }, error = (string?)null
                },
                "asset_details" => new { type = "asset_result", requestId, operation = "details", asset, error = (string?)null },
                "asset_thumbnail" => new { type = "asset_result", requestId, operation = "thumbnail", error = "No thumbnail in this test." },
                _ => null
            };
            if (response is not null)
                await client.SendAsync(JsonSerializer.SerializeToUtf8Bytes(response), WebSocketMessageType.Text, true, cancellation);
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    // The storage provider: opens local paths and answers Export VFX's save picker with one local file.
    public class LocalPicker : DispatchProxy
    {
        private string _path = "";

        public static IStorageProvider Create(string path)
        {
            var provider = DispatchProxy.Create<IStorageProvider, LocalPicker>();
            ((LocalPicker)(object)provider)._path = path;
            return provider;
        }

        protected override object? Invoke(MethodInfo? method, object?[]? args) => method?.Name switch
        {
            "get_CanSave" => true,
            "SaveFilePickerAsync" => Task.FromResult<IStorageFile?>(LocalFile.Create(_path)),
            "TryGetFileFromPathAsync" => Task.FromResult<IStorageFile?>(LocalFile.Create(((Uri)args![0]!).LocalPath)),
            _ => throw new NotSupportedException($"The test file picker does not answer {method?.Name}.")
        };
    }

    public class LocalFile : DispatchProxy
    {
        private string _path = "";

        public static IStorageFile Create(string path)
        {
            var file = DispatchProxy.Create<IStorageFile, LocalFile>();
            ((LocalFile)(object)file)._path = path;
            return file;
        }

        protected override object? Invoke(MethodInfo? method, object?[]? args) => method?.Name switch
        {
            "get_Name" => Path.GetFileName(_path),
            "get_Path" => new Uri(_path),
            "OpenReadAsync" => Task.FromResult<Stream>(File.OpenRead(_path)),
            "Dispose" => null,
            _ => throw new NotSupportedException($"The test file does not answer {method?.Name}.")
        };
    }
}
