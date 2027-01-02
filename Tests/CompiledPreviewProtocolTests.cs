using System.Buffers.Binary;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Converter.Cpu;

internal static class CompiledPreviewProtocolTests
{
    public static void Run()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.CreateNode(GraphNodeKind.Float);
        var snapshot = graph.CreateSnapshot();
        PreviewPublication Publication(long sequence, GraphSnapshot value) =>
            new(sequence, "package", value, new(true, 30, 60, 0, 120, true));
        var sender = new PackagePreviewSender();
        var first = sender.Prepare(Publication(1, snapshot), false)!;
        Require(first.Kind == CompiledPreviewKind.Program && first.Bytes.AsSpan(48, 4).SequenceEqual("LFXP"u8),
            "Program must contain an LFXP package.");
        Require(U16(first.Bytes, 4) == 1 && U16(first.Bytes, 6) == 1 && U64(first.Bytes, 8) == 1 &&
            U64(first.Bytes, 16) == 0 && U32(first.Bytes, 44) == first.Bytes.Length - 48,
            "The binary header is incorrect.");
        sender.Sent(first);
        var tick = sender.Prepare(Publication(9, snapshot), false)!;
        Require(tick.Kind == CompiledPreviewKind.Playback && U64(tick.Bytes, 16) == 1,
            "Playback must use the last sent sequence.");
        sender.Sent(tick);
        var scalar = graph.Nodes.Single();
        graph.SetParameter(scalar, "value", JsonSerializer.SerializeToElement(4d));
        var edited = graph.CreateSnapshot();
        var delta = sender.Prepare(Publication(10, edited), false)!;
        Require(delta.Kind == CompiledPreviewKind.Scene && U64(delta.Bytes, 8) == 10,
            "An eligible edit must emit a sequenced package delta.");
        sender.Sent(delta);
        var afterDelta = sender.Prepare(Publication(11, edited), false)!;
        Require(afterDelta.Kind == CompiledPreviewKind.Playback && U64(afterDelta.Bytes, 16) == 10,
            "Playback after a delta must use the delta's sent sequence.");
        sender.Sent(afterDelta);
        graph.SetParameter(scalar, "value", JsonSerializer.SerializeToElement(5d));
        var newer = graph.CreateSnapshot();
        Require(sender.Prepare(Publication(12, newer), false, supportsParameterDelta: false)!.Kind == CompiledPreviewKind.Program,
            "An engine without atomic parameter deltas must receive a full package.");
        var differentPlayback = new PreviewPublication(12, "package", newer,
            new(false, 40, 60, 0, 120, true));
        Require(sender.Prepare(differentPlayback, false)!.Kind == CompiledPreviewKind.Program,
            "A coalesced playback change must not be lost in a parameter delta.");
        Require(sender.Prepare(Publication(12, edited), true)!.Kind == CompiledPreviewKind.Program,
            "Resync must send a full package.");
        var liveGraph = edited with { AutoDestroyWhenIdle = false };
        var livePackage = LiveGameGraphCompiler.Compile(new(liveGraph, "live"));
        Require(livePackage.AsSpan(0, 4).SequenceEqual("LFXP"u8),
            "Live Game must accept a pure numeric current-version package.");
        // Core's validateLiveRestart loads any current-format root program, curves included: a restarted instance
        // evaluates its curves again from age zero.
        graph.CreateNode(GraphNodeKind.FloatFCurve);
        Require(LiveGameGraphCompiler.Compile(new(graph.CreateSnapshot() with { AutoDestroyWhenIdle = false }, "curve"))
            .AsSpan(0, 4).SequenceEqual("LFXP"u8), "Live Game must accept a current-format curve program.");
        // Game I/O cannot be restarted: the game holds the port's values, so the editor refuses it before sending.
        graph.SetParameter(graph.CreateNode(GraphNodeKind.InputProperty), "name", JsonSerializer.SerializeToElement("speed"));
        try
        {
            _ = LiveGameGraphCompiler.Compile(new(graph.CreateSnapshot() with { AutoDestroyWhenIdle = false }, "game-io"));
            throw new InvalidOperationException("Live Game accepted a program with game I/O.");
        }
        catch (NotSupportedException)
        {
        }
        VerifyEditorSendKeepsPlaybackSequence();
        VerifyPackageSize();
        VerifyLoopAfterChangedValue();
    }

    // #145: Program -> Editor Send -> Playback. Control frames carry sequence 0 and no engine's cursor records them,
    // so the Playback after an Editor Send must still build on the Program (Unity rejected it for good otherwise).
    private static void VerifyEditorSendKeepsPlaybackSequence()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.CreateNode(GraphNodeKind.Float);
        var snapshot = graph.CreateSnapshot();
        var signal = Guid.NewGuid();
        PreviewPublication Publication(long sequence, long sends) =>
            new(sequence, "send", snapshot, new(true, sequence, 60, 0, 120, true))
            {
                SignalRequests = sends == 0 ? [] : [new(1, signal)],
                SignalRequestSequence = sends
            };
        var package = new PackagePreviewSender();
        var bindings = new PackagePreviewSender("unity_preview_signals", withBindings: true);
        var plain = package.Prepare(Publication(1, 0), false)!.Bytes.AsSpan(CompiledPreviewProtocol.HeaderSize);
        var wrapped = bindings.Prepare(Publication(1, 0), false)!.Bytes.AsSpan(CompiledPreviewProtocol.HeaderSize);
        Require(wrapped[..4].SequenceEqual("LFXU"u8) && wrapped[(8 + BitConverter.ToInt32(wrapped[4..8]))..].SequenceEqual(plain),
            "with bindings the package is the same, after the bindings.");
        foreach (var (name, prepare, sent) in new (string, Func<PreviewPublication, CompiledPreviewMessage?>, Action<CompiledPreviewMessage>)[]
                 {
                     ("package", publication => package.Prepare(publication, false), package.Sent),
                     ("packageWithBindings", publication => bindings.Prepare(publication, false), bindings.Sent)
                 })
        {
            var program = prepare(Publication(1, 0))!;
            Require(program.Kind == CompiledPreviewKind.Program, name + ": the first frame must be a Program.");
            sent(program);
            var send = prepare(Publication(2, 1))!;
            Require(send.Kind == CompiledPreviewKind.Control && U64(send.Bytes, 8) == 0,
                name + ": Editor Send must be a control frame outside the frame sequence.");
            sent(send);
            var playback = prepare(Publication(3, 1))!;
            Require(playback.Kind == CompiledPreviewKind.Playback && U64(playback.Bytes, 8) == 3 && U64(playback.Bytes, 16) == 1,
                $"{name}: Playback after Editor Send must build on the Program (base {U64(playback.Bytes, 16)}).");
            sent(playback);
            var next = prepare(Publication(4, 1))!;
            Require(next.Kind == CompiledPreviewKind.Playback && U64(next.Bytes, 16) == 3,
                name + ": the next Playback must build on the last Playback.");
        }
    }

    // #647: 16 MiB was the limit of two engines; now every engine takes what Core's library takes.
    private static void VerifyPackageSize()
    {
        Require(PackagePreviewSender.TooLarge(17 * 1024 * 1024) is null &&
            PackagePreviewSender.TooLarge(CompiledPreviewProtocol.MaxProgramBytes) is null, "a package up to the limit is sent.");
        Require(PackagePreviewSender.TooLarge(CompiledPreviewProtocol.MaxProgramBytes + 1L) is { } reason &&
            reason.Contains("129 MiB") && reason.Contains("128 MiB") && reason.Contains("live-preview-size"),
            "a larger package says its size and names the limit.");

        // #647: no engine reserves memory for the largest package, so a long one goes out in messages that every socket takes.
        var header = File.ReadAllText(Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(),
            "Core", "include", "liberafx", "LivePreview.h"));
        Require(header.Contains("LIBERA_LIVE_PREVIEW_MAXIMUM_MESSAGE = 1024 * 1024 }") &&
            CompiledPreviewProtocol.MaxMessageBytes == 1024 * 1024, "the editor and the engines agree on the longest message.");
        foreach (var size in new[] { CompiledPreviewProtocol.HeaderSize, CompiledPreviewProtocol.MaxMessageBytes,
                     CompiledPreviewProtocol.MaxMessageBytes + 1, 3 * CompiledPreviewProtocol.MaxMessageBytes })
        {
            var bytes = new byte[size];
            new Random(647).NextBytes(bytes);
            var messages = CompiledPreviewProtocol.Messages(bytes).ToArray();
            Require(messages.SkipLast(1).All(message => message.Length == CompiledPreviewProtocol.MaxMessageBytes) &&
                messages[^1].Length is > 0 and <= CompiledPreviewProtocol.MaxMessageBytes &&
                messages.SelectMany(message => message.ToArray()).SequenceEqual(bytes),
                "a long package goes out in full messages and a last one.");
        }
    }

    // #138: the engines start over with the last package when the time goes back, so after a value was changed they need a new one.
    private static void VerifyLoopAfterChangedValue()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.CreateNode(GraphNodeKind.Float);
        var before = graph.CreateSnapshot();
        graph.SetParameter(graph.Nodes.Single(), "value", JsonSerializer.SerializeToElement(4d));
        var after = graph.CreateSnapshot();
        var package = new PackagePreviewSender();
        var bindings = new PackagePreviewSender("unity_preview_signals", withBindings: true);
        foreach (var (name, prepare, sent) in new (string, Func<PreviewPublication, CompiledPreviewMessage?>, Action<CompiledPreviewMessage>)[]
                 {
                     ("package", publication => package.Prepare(publication, false), package.Sent),
                     ("packageWithBindings", publication => bindings.Prepare(publication, false), bindings.Sent)
                 })
        {
            var sequence = 0L;
            void Step(GraphSnapshot snapshot, double frame, CompiledPreviewKind wanted, string message)
            {
                var sentNow = prepare(new(++sequence, "loop", snapshot, new(true, frame, 60, 0, 120, true)))!;
                Require(sentNow.Kind == wanted, $"{name}: {message} ({sentNow.Kind}).");
                sent(sentNow);
            }
            Step(before, 10, CompiledPreviewKind.Program, "the first frame is a Program");
            Step(before, 0, CompiledPreviewKind.Playback, "a loop without a changed value needs no package");
            Step(before, 10, CompiledPreviewKind.Playback, "the time goes on");
            Step(after, 10, CompiledPreviewKind.Scene, "a changed value goes out alone");
            Step(after, 20, CompiledPreviewKind.Playback, "the time goes on after a changed value");
            Step(after, 0, CompiledPreviewKind.Program, "the first loop after a changed value brings a package that has it");
            Step(after, 20, CompiledPreviewKind.Playback, "the time goes on after the loop");
            Step(after, 0, CompiledPreviewKind.Playback, "the next loop needs no package");
        }
    }

    public static void RunUnityMappedPackage() => RunWithDispatcher(VerifyUnityMappedPackageAsync(), 210);

    private static async Task VerifyUnityMappedPackageAsync()
    {
        string Env(string name) => Environment.GetEnvironmentVariable(name) ??
            throw new InvalidOperationException("Set " + name + " to an isolated verification path.");
        var executable = Env("LIBERAFX_UNITY_EDITOR");
        var projectPath = Env("LIBERAFX_VERIFICATION_PROJECT");
        var scratch = Env("LIBERAFX_RESOURCE_WSS_FIXTURE");
        Require(Path.IsPathFullyQualified(executable) && File.Exists(executable) &&
                Path.IsPathFullyQualified(projectPath) && Directory.Exists(projectPath) &&
                Path.IsPathFullyQualified(scratch) && !Directory.Exists(scratch) && !File.Exists(scratch),
            "Use an isolated Unity project and a fresh absolute fixture directory.");
        Directory.CreateDirectory(scratch);
        var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        var port = ((IPEndPoint)listener.LocalEndpoint).Port;
        listener.Stop();
        using var host = new PreviewHost(port);
        var model = new MainViewModel();
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(150));
        var stop = timeout.Token;
        Process? engine = null;
        try
        {
            await host.StartAsync(model);
            var start = new ProcessStartInfo(executable) { UseShellExecute = false };
            foreach (var argument in new[] { "-projectPath", projectPath, "-batchmode", "-force-d3d11",
                         "-enable-builtin-rp-fallback", "-executeMethod",
                         "LiberaFx.Unity.Editor.LiberaFxResourceIdentityVerification.RunMappedPackageWssBatch",
                         "-logFile", Path.Combine(scratch, "unity.log") })
            {
                start.ArgumentList.Add(argument);
            }
            start.Environment["LIBERAFX_RESOURCE_WSS_ENDPOINT"] = $"wss://127.0.0.1:{port}/preview?protocol=3";
            start.Environment["LIBERAFX_RESOURCE_WSS_TOKEN"] = host.AccessToken;
            start.Environment["LIBERAFX_RESOURCE_WSS_FINGERPRINT"] = host.Fingerprint;
            engine = Process.Start(start) ?? throw new InvalidOperationException("Unity did not start.");
            var identityPath = Path.Combine(scratch, "unity-bindings.json");
            Guid? peer = null;
            while (!engine.HasExited && (!File.Exists(identityPath) || peer is null))
            {
                peer = model.PreviewTelemetry.Clients().FirstOrDefault(client =>
                    client.Engine == "Unity" && client.Role == "editor" &&
                    client.Capabilities.Contains("unityPackagePreview"))?.ClientId;
                await Task.Delay(50, stop);
            }
            Require(!engine.HasExited && peer.HasValue, "Unity did not connect; see the isolated unity.log.");
            var clientId = peer!.Value;
            var state = await model.PreviewAssets.EngineProjectAsync(clientId, cancellation: stop);
            if (state.ProjectState == "Unregistered")
            {
                state = await model.PreviewAssets.EngineProjectAsync(clientId, "initialize", stop);
            }
            var project = state.Project;
            Require(state.ProjectState == "Ready" && project is not null,
                "The isolated Unity project identity is not ready: " + state.ProjectState);
            using var identities = JsonDocument.Parse(await File.ReadAllTextAsync(identityPath, stop));
            const string assetFormat = "unity.asset-guid-local-id.v1";
            const string legacy = "/Game/Test/MissingLegacyModel.MissingLegacyModel";
            const string legacyMaterial = "/Game/Test/MissingLegacyMaterial.MissingLegacyMaterial";
            var mesh = new OpaqueBinding(assetFormat, identities.RootElement.GetProperty("mesh").GetString()!);
            var replacement = new OpaqueBinding(assetFormat, identities.RootElement.GetProperty("replacement").GetString()!);
            var material = new OpaqueBinding(assetFormat, identities.RootElement.GetProperty("material").GetString()!);
            var meshId = Guid.NewGuid();
            var materialId = Guid.NewGuid();
            GraphNodeViewModel? trigger = null;
            var document = await Dispatcher.UIThread.InvokeAsync(() =>
            {
                // What Editor Send fires, and the answer that Unity hears.
                var workspace = model.RequireGraph();
                trigger = workspace.CreateNode(new("InputSignal"));
                var echo = workspace.CreateNode(new("OutputSignal"));
                workspace.SetParameter(trigger, "name", JsonSerializer.SerializeToElement("trigger"));
                workspace.SetParameter(echo, "name", JsonSerializer.SerializeToElement("echo"));
                Require(workspace.TryConnectNodes(trigger, echo, out _, "signal", "then"), "Could not connect the Signals of the live preview.");
                var draw = RenderNodeAuthoring.CreateModel(model.RequireGraph(), new EngineAsset(legacy, "Legacy mesh", "model", "Unreal",
                    Materials: [new EngineMaterial(0, legacyMaterial, "Legacy material", [])]));
                var mappings = new ResourceIdentityDocument(1,
                    [new(meshId, "model", "Mapped cube"), new(materialId, "material", "Mapped material")],
                    [new(project!, meshId, "model", mesh), new(project!, materialId, "material", material)],
                    [], [new(draw.Id, "assetPath", meshId), new(draw.Id, "material:0", materialId)], []);
                model.RequireGraph().SetResourceIdentityDocument(mappings, "Map Unity fixture mesh and material");
                return mappings;
            });
            async Task WaitForUnityAsync(string marker)
            {
                var path = Path.Combine(scratch, marker);
                while (!engine.HasExited && !File.Exists(path))
                {
                    await Task.Delay(50, stop);
                }
                Require(File.Exists(path), "Unity did not confirm " + marker + "; see the isolated unity.log.");
            }
            async Task<long?> WaitForAcknowledgementAsync()
            {
                PreviewPeer CurrentPeer() => model.PreviewTelemetry.Clients().Single(item => item.ClientId == clientId);
                while (!engine.HasExited && CurrentPeer().AwaitingProgramAcknowledgement)
                {
                    await Task.Delay(50, stop);
                }
                return CurrentPeer().AcknowledgedProgramSequence;
            }
            await WaitForUnityAsync("unity-live-first.ok");
            var firstSequence = await WaitForAcknowledgementAsync();
            await Dispatcher.UIThread.InvokeAsync(() =>
            {
                model.RequireGraph().SetResourceIdentityDocument(document with
                {
                    ResourceBindings = [new(project! with { ProjectId = Guid.NewGuid() }, meshId, "model", mesh),
                        new(project!, materialId, "material", material)]
                }, "Reject a same-path mapping owned by the wrong Unity project");
            });
            await WaitForUnityAsync("unity-live-rejected.ok");
            var graph = await Dispatcher.UIThread.InvokeAsync(() =>
            {
                model.RequireGraph().SetResourceIdentityDocument(document with
                {
                    ResourceBindings = [new(project!, meshId, "model", replacement),
                        new(project!, materialId, "material", material)]
                }, "Replace the live Unity model binding");
                return model.RequireGraph().CreateSnapshot();
            });
            await WaitForUnityAsync("unity-live-second.ok");
            var finalSequence = await WaitForAcknowledgementAsync();
            Require(firstSequence is not null && finalSequence > firstSequence,
                "Unity did not acknowledge both live preview packages.");
            await Dispatcher.UIThread.InvokeAsync(() => { model.Playback.TimeSeconds = .25; });
            await WaitForUnityAsync("unity-live-seek.ok");
            await Dispatcher.UIThread.InvokeAsync(() =>
            {
                trigger!.SendPreviewSignalCommand.Execute(null);
                model.Playback.TimeSeconds = .5;
            });
            await WaitForUnityAsync("unity-live-signal.ok");
            await Dispatcher.UIThread.InvokeAsync(() => { model.Playback.TimeSeconds = 0; });
            await WaitForUnityAsync("unity-live-rewind.ok");
            // #97: the model is an Engine Model node feeding a Direct Draw, as in the editor's own resolvers.
            var context = EnginePackageExport.PreviewContext(graph, "Unity", project);
            var package = SpawnableGroupPackage.Compile(graph, resourceContext: context);
            var delivered = await model.PreviewAssets.DeliverUnityBindingsAsync(clientId, project!,
                [new(meshId, "model", replacement, []), new(materialId, "material", material, [])]);
            Require(delivered == "Assets/LiberaFx/LiberaFxBindings.asset",
                "Unity did not acknowledge the actual runtime binding asset.");
            var temporary = Path.Combine(scratch, "unity-mapped.tmp");
            await File.WriteAllBytesAsync(temporary, SpawnableGroupPackageBinary.Serialize(package), stop);
            File.Move(temporary, Path.Combine(scratch, "unity-mapped.lfxp"));
            await engine.WaitForExitAsync(stop);
            var proof = Path.Combine(scratch, "unity-result.txt");
            Require(engine.ExitCode == 0 && File.Exists(proof) &&
                File.Exists(Path.Combine(scratch, "unity-mapped.png")),
                "Unity runtime package verification failed; see the isolated unity.log.");
            Console.Write(await File.ReadAllTextAsync(proof, stop));
        }
        finally
        {
            await host.StopAsync();
            if (engine is not null)
            {
                if (!engine.HasExited)
                {
                    if (!engine.WaitForExit(5000))
                    {
                        engine.Kill();
                    }
                    await engine.WaitForExitAsync();
                }
                engine.Dispose();
            }
            await Dispatcher.UIThread.InvokeAsync(model.DisposeStorageFiles);
        }
    }

    internal static void RunWithDispatcher(Task task, int timeoutSeconds = 35)
    {
        if (!task.IsCompleted)
        {
            var frame = new DispatcherFrame();
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(timeoutSeconds));
            using var registration = timeout.Token.Register(() => Dispatcher.UIThread.Post(() => frame.Continue = false));
            _ = task.ContinueWith(_ => Dispatcher.UIThread.Post(() => frame.Continue = false), TaskScheduler.Default);
            Dispatcher.UIThread.PushFrame(frame);
        }
        if (!task.IsCompleted) throw new TimeoutException("Compiled preview transport timed out.");
        task.GetAwaiter().GetResult();
    }

    private static async Task<byte[]> ReceiveAsync(ClientWebSocket socket, CancellationToken token)
    {
        using var stream = new MemoryStream();
        var buffer = new byte[8192];
        ValueWebSocketReceiveResult result;
        do
        {
            result = await socket.ReceiveAsync(buffer.AsMemory(), token);
            if (result.MessageType != WebSocketMessageType.Binary ||
                stream.Length + result.Count > CompiledPreviewProtocol.MaxProgramBytes + 48)
                throw new InvalidDataException("Invalid binary preview message.");
            stream.Write(buffer, 0, result.Count);
        } while (!result.EndOfMessage);
        return stream.ToArray();
    }

    private static ushort U16(byte[] bytes, int offset) => BinaryPrimitives.ReadUInt16LittleEndian(bytes.AsSpan(offset));
    private static uint U32(byte[] bytes, int offset) => BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(offset));
    private static ulong U64(byte[] bytes, int offset) => BinaryPrimitives.ReadUInt64LittleEndian(bytes.AsSpan(offset));
    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
