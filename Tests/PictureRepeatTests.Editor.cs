using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Security.Cryptography;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Procedural;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

// The editor while the steps of a repeated picture run: the window goes on, and a newer edit ends what an older one began.
internal static partial class PictureRepeatTests
{
    /// <summary>A sprite with a material that shows one repeated texture.</summary>
    private static (GraphSnapshot Graph, Guid Texture) Effect(ProceduralRecipe recipe)
    {
        var texture = Texture(recipe);
        var graph = MaterialParameterFixtures.RendererGraph("cpu-sprite", new ProceduralRecipe { Operations = [Op(30, 0, 0, 0)], OutputRegister = 1 });
        var material = graph.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial").Id;
        return (graph with { TargetEngines = ["Godot"], Nodes = [.. graph.Nodes, texture], Connections = [.. graph.Connections, new(texture.Id, material, "texture0", "value")] }, texture.Id);
    }

    /// <summary>Runs the window until <paramref name="done"/>, and gives the longest time that it could not answer.</summary>
    private static double Pump(Func<bool> done, string what, double seconds = 60)
    {
        var (whole, longest) = (Stopwatch.StartNew(), 0d);
        while (!done())
        {
            Require(whole.Elapsed.TotalSeconds < seconds, what + " does not come.");
            var turn = Stopwatch.StartNew();
            Dispatcher.UIThread.RunJobs();
            longest = Math.Max(longest, turn.Elapsed.TotalMilliseconds);
            Thread.Sleep(2);
        }
        return longest;
    }

    /// <summary>What the user does with an effect whose pictures nobody has calculated, and how long the window stands still at most.</summary>
    private static void InEditor(Func<ProceduralRecipe> fresh, Action<string, double, bool> found)
    {
        var folder = Path.Combine(Path.GetTempPath(), "liberafx-repeats-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(folder);
        var ui = Environment.CurrentManagedThreadId;
        void Try(string name, Func<MainViewModel, GraphWorkspaceViewModel, Guid, Func<bool>> act)
        {
            var main = new MainViewModel();
            var (effect, texture) = Effect(fresh());
            var authored = new GraphWorkspaceViewModel(new UndoRedoManager());
            authored.InitializeFromSnapshot(effect);
            var project = Path.Combine(folder, "crystals" + ProjectFileService.FileExtension);
            using (var stream = File.Create(project)) new ProjectFileService().SaveAsync(stream, authored).GetAwaiter().GetResult();
            main.SetStorageProvider(AssetPickEndToEndTests.LocalPicker.Create(Path.Combine(folder, "crystals.godot.lfxp")));
            var open = main.OpenProjectPathAsync(project);
            Pump(() => open.IsCompleted, "The project");
            var graph = main.RequireGraph();
            Require(graph.Nodes.Any(node => node.Id == texture), "the project is open: " + main.FileStatus);
            var blocked = false;
            PictureRepeats.Asked = () => blocked |= Environment.CurrentManagedThreadId == ui;
            try
            {
                var watch = Stopwatch.StartNew();
                var done = act(main, graph, texture);
                var longest = watch.Elapsed.TotalMilliseconds;
                found(name, Math.Max(longest, Pump(done, name)), blocked);
            }
            finally { PictureRepeats.Asked = null; }
        }
        try
        {
            Try("Export", (main, _, _) =>
            {
                var file = Path.Combine(folder, "crystals.godot.lfxp");
                var export = main.ExportVfxAsync();
                return () => export.IsCompleted && (File.Exists(file) ? true : throw new InvalidOperationException("Repeated pictures: no export: " + main.FileStatus));
            });
            Window? window = null;
            Try("Write Pictures", (main, graph, texture) =>
            {
                window = new WritePicturesWindow(graph, texture, main);
                window.Show();
                var write = window.GetVisualDescendants().OfType<Button>().Single(button => button.Name == "WritePictures");
                return () => write.IsEnabled;
            });
            window!.Close();
            ProceduralWorkspaceView? view = null;
            Try("Open the texture", (_, graph, texture) =>
            {
                view = new ProceduralWorkspaceView();
                window = new Window { Content = view, Width = 1120, Height = 760 };
                window.Show();
                view.Open(graph, texture);
                window.UpdateLayout();
                return () => Preview(view).Source is not null && view.RunningPreviews == 0;
            });
            view!.CloseWorkspace();
            window.Close();
            Try("Compile", (_, graph, texture) =>
            {
                view = new ProceduralWorkspaceView();
                window = new Window { Content = view, Width = 1120, Height = 760 };
                window.Show();
                view.Open(graph, texture);
                window.UpdateLayout();
                view.CheckCompiles();
                return () => !view.IsCompiling && view.RunningPreviews == 0;
            });
            view!.CloseWorkspace();
            window.Close();
        }
        finally { Directory.Delete(folder, true); }
    }

    private static void Editor()
    {
        // Every one of these stood still before, however short the steps are.
        InEditor(() => Blinks(40, 24), (what, _, blocked) => Require(!blocked, what + ": the window's thread must not wait for steps."));
        Stops();
        Shared();
        NewerWork();
        NewerPicture();
        RunAsync(NewerPackage(), "The newer package");
    }

    /// <summary>Each cell turns over in each step, so it never comes to rest. No run before had the same start.</summary>
    private static ProceduralRecipe Blinks(int count, int cells)
    {
        var steps = new Steps();
        var start = steps.Add(Op(Constant, 0, 0, Random.Shared.NextSingle(), Random.Shared.NextSingle(), 0, 1));
        var next = steps.Add(Op(Subtract, steps.Add(Op(Constant, 0, 0, 1, 1, 1, 2)), steps.Add(Beside(1, 0))));
        return steps.Recipe(steps.Add(Beside(0, 0, 0)), new() { Start = start, Next = next, Steps = count, Cells = cells });
    }
    private static ProceduralRecipe Endless() => Blinks(100000, 256);

    // Who goes no longer waits, and the steps end when nobody waits.
    private static double Stops()
    {
        var recipe = Endless();
        using var edit = new CancellationTokenSource();
        var watch = Stopwatch.StartNew();
        var asks = Task.Run(() => ProceduralTexturePreview.Render(Texture(recipe), 0, edit.Token));
        Wait(() => PictureRepeats.Running == 1, "The calculation");
        watch.Restart();
        edit.Cancel();
        try { asks.Wait(10000); throw new InvalidOperationException("Repeated pictures: a cancelled picture came."); }
        catch (AggregateException error) when (error.InnerException is OperationCanceledException) { }
        Wait(() => PictureRepeats.Running == 0, "The end of the older calculation");
        var ends = watch.Elapsed.TotalMilliseconds;
        Require(ends < 10000, "it ends at once.");
        Require(PictureRepeats.Token == default, "the token stays with the work that has it.");
        return ends;
    }

    private static void Shared()
    {
        var recipe = Blinks(1500, 256);
        var before = PictureRepeats.Calculated;
        using var edit = new CancellationTokenSource();
        var texture = Texture(recipe);
        var goes = Task.Run(() => ProceduralTexturePreview.Render(texture, 0, edit.Token));
        Wait(() => PictureRepeats.Running == 1, "The calculation");
        var asked = 0;
        PictureRepeats.Asked = () => Interlocked.Increment(ref asked);
        var stays = Task.Run(() => ProceduralTexturePreview.Render(texture, 0, default));
        Wait(() => Volatile.Read(ref asked) > 0, "The second one");
        PictureRepeats.Asked = null;
        Thread.Sleep(20);
        edit.Cancel();
        Require(stays.Wait(60000) && stays.Result.Pixels.Length > 0, "the other one still gets the picture.");
        try { goes.Wait(10000); } catch (AggregateException error) when (error.InnerException is OperationCanceledException) { }
        Require(PictureRepeats.Calculated == before + 1, "it was calculated once.");
    }

    private static void Wait(Func<bool> done, string what)
    {
        var watch = Stopwatch.StartNew();
        while (!done()) { Require(watch.Elapsed.TotalSeconds < 30, what + " does not come."); Thread.Sleep(1); }
    }

    // The costs and the problems of pictures.
    private static void NewerWork()
    {
        var answers = new List<int>();
        var work = new ViewModels.Procedural.LatestWork<int, int>(request =>
        {
            ProceduralTexturePreview.Key(Texture(request == 1 ? Endless() : Blinks(3, 16)));
            return request;
        }, (request, _) => answers.Add(request));
        var all = work.Ask(1);
        Pump(() => PictureRepeats.Running == 1, "The first work");
        work.Ask(2);
        Pump(() => all.IsCompleted, "The newer work", 20);
        Require(answers.SequenceEqual([2]) && PictureRepeats.Running == 0, "only the newer work is done: " + string.Join(", ", answers));
    }

    // The texture that is open: the last picture stays while the steps run, and the next edit does not wait for them.
    private static void NewerPicture()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = graph.CreateNode(new("ProceduralTexture"));
        graph.ApplyProceduralRecipe(node, Blinks(5, 16));
        var view = new ProceduralWorkspaceView();
        var window = new Window { Content = view, Width = 1120, Height = 760 };
        window.Show();
        try
        {
            view.Open(graph, node.Id);
            window.UpdateLayout();
            Pump(() => Preview(view).Source is not null && view.RunningPreviews == 0, "The first picture");
            var first = Preview(view).Source;
            graph.ApplyProceduralRecipe(node, Endless());
            Pump(() => PictureRepeats.Running > 0, "The long calculation");
            for (var turn = 0; turn < 50; ++turn) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(2); }
            Require(ReferenceEquals(Preview(view).Source, first), "the last picture stays until the new one is there.");
            graph.ApplyProceduralRecipe(node, Blinks(6, 16));
            Pump(() => !ReferenceEquals(Preview(view).Source, first) && view.RunningPreviews == 0 && PictureRepeats.Running == 0, "The newest picture", 20);
            Require(Preview(view).Source is not null, "it is a picture.");
        }
        finally { view.CloseWorkspace(); window.Close(); }
        Pump(() => view.RunningPreviews == 0, "The end of the previews");
    }

    private static void RunAsync(Task task, string what)
    {
        Pump(() => task.IsCompleted, what);
        task.GetAwaiter().GetResult();
    }

    // The engine that is connected: it keeps its effect, and gets the newest one without the steps of the one between.
    private static async Task NewerPackage()
    {
        var probe = new TcpListener(IPAddress.Loopback, 0);
        probe.Start();
        var port = ((IPEndPoint)probe.LocalEndpoint).Port;
        probe.Stop();
        using var host = new PreviewHost(port);
        var main = new MainViewModel();
        var graph = main.RequireGraph();
        graph.DeleteNodes(graph.Nodes.ToArray());
        main.Playback.Pause();
        var (effect, texture) = Effect(Blinks(5, 16));
        graph.PasteSnapshot(effect, 0, 0);
        var node = graph.Nodes.Single(item => ProceduralResourceSchema.Name(item.BaseDefinition.Kind) == "ProceduralTexture");
        using var stop = new CancellationTokenSource(TimeSpan.FromSeconds(50));
        await host.StartAsync(main);
        using var socket = new ClientWebSocket();
        socket.Options.SetRequestHeader("X-LiberaFx-Preview-Token", host.AccessToken);
        socket.Options.RemoteCertificateValidationCallback = (_, certificate, _, _) =>
            certificate is not null && Convert.ToHexString(SHA256.HashData(certificate.GetRawCertData())).Equals(host.Fingerprint, StringComparison.OrdinalIgnoreCase);
        await socket.ConnectAsync(new Uri($"wss://localhost:{port}/preview?protocol=3&godotPackagePreview=1"), stop.Token);
        var programs = 0;
        var problem = "";
        async Task ReceiveAsync()
        {
            var bytes = new byte[1 << 20];
            while (!stop.IsCancellationRequested)
            {
                var length = 0;
                WebSocketReceiveResult part;
                do { part = await socket.ReceiveAsync(new ArraySegment<byte>(bytes, length, bytes.Length - length), stop.Token); length += part.Count; } while (!part.EndOfMessage);
                var kind = (CompiledPreviewKind)System.Buffers.Binary.BinaryPrimitives.ReadUInt16LittleEndian(bytes.AsSpan(6));
                if (part.MessageType != WebSocketMessageType.Binary) continue;
                if (bytes.AsSpan(CompiledPreviewProtocol.HeaderSize, 4).SequenceEqual("LFXP"u8)) Interlocked.Increment(ref programs);
                else if (kind == CompiledPreviewKind.CompileError) problem = System.Text.Encoding.UTF8.GetString(bytes, CompiledPreviewProtocol.HeaderSize, length - CompiledPreviewProtocol.HeaderSize);
            }
        }
        var receives = ReceiveAsync();
        async Task Until(Func<bool> done, string what)
        {
            var watch = Stopwatch.StartNew();
            while (!done()) { Require(watch.Elapsed.TotalSeconds < 20 && problem == "", $"{what} does not come. {problem}"); await Task.Delay(5); }
        }
        await Until(() => Volatile.Read(ref programs) > 0, "The first package");
        await Task.Delay(300);
        var had = Volatile.Read(ref programs);
        graph.ApplyProceduralRecipe(node, Endless());
        await Until(() => PictureRepeats.Running > 0, "The long calculation");
        // Frames that play are no newer effect.
        main.Playback.Frame = 3;
        await Task.Delay(200);
        Require(PictureRepeats.Running > 0 && Volatile.Read(ref programs) == had, "it goes on while the effect plays.");
        graph.ApplyProceduralRecipe(node, Blinks(7, 16));
        await Until(() => Volatile.Read(ref programs) > had && PictureRepeats.Running == 0, "The newest package");
        stop.Cancel();
        try { await receives; } catch (Exception error) when (error is OperationCanceledException or WebSocketException) { }
        socket.Abort();
        await Task.Delay(100); // the host lets go of the client
    }

    private static Image Preview(ProceduralWorkspaceView view) => view.GetVisualDescendants().OfType<Image>().Single(item => item.Name == "TexturePreviewImage");
}
