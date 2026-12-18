using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;

// #141 Tune while playing: the asset identity packages carry, the document keeping it, the Transfer compile, and the
// Live Game window's Transfer / Revoke / Revoke all against Core's real endpoint (liberafx_native through the C ABI;
// LIBERAFX_NATIVE_TEST_LIBRARY or LIBERAFX_PREVIEW_NATIVE_LIBRARY). No engine is launched.
internal static class LiveGameAssetOverrideTests
{
    public static async Task RunAsync(string isolatedRoot)
    {
        if (!Path.IsPathFullyQualified(isolatedRoot)) throw new ArgumentException("Supply an isolated absolute directory.");
        Directory.CreateDirectory(isolatedRoot);
        PackageIdentity();
        await DocumentIdentityAsync();
        TransferCompile();
        await EndToEndAsync(isolatedRoot);
        Console.WriteLine("PASS live game asset override: package identity, document identity, transfer compile, Transfer/Revoke against Core's endpoint.");
    }

    private static GraphWorkspaceViewModel Graph(Guid? assetId)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager()) { AutoDestroyWhenIdle = false };
        var scalar = graph.CreateNode(new("Float"));
        graph.SetParameter(scalar, "value", JsonSerializer.SerializeToElement(1d));
        graph.AssetId = assetId;
        return graph;
    }

    private static void PackageIdentity()
    {
        var plain = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Graph(null).CreateSnapshot()));
        Require((plain[20] & 1) == 0 && SpawnableGroupPackageBinary.Deserialize(plain).AssetId == Guid.Empty,
            "A package without a saved asset gained an identity.");
        var id = Guid.Parse("141a0001-0000-4000-8000-000000000141");
        var stamped = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Graph(id).CreateSnapshot()));
        Require(stamped.Length == plain.Length + 16 && stamped[20] == (plain[20] | 1) &&
            stamped.AsSpan(stamped.Length - 16).SequenceEqual(id.ToByteArray(bigEndian: true)),
            "The asset identity is not the header flag plus the closing 16 big-endian bytes.");
        Require(SpawnableGroupPackageBinary.Deserialize(stamped).AssetId == id, "The asset identity did not round-trip.");
        var zero = stamped.ToArray();
        zero.AsSpan(zero.Length - 16).Clear();
        Throws<InvalidDataException>(() => SpawnableGroupPackageBinary.Deserialize(zero), "An all-zero identity was accepted.");
    }

    private static async Task DocumentIdentityAsync()
    {
        // The identity is document state outside history: undo never takes it away.
        var id = Guid.NewGuid();
        var graph = Graph(id);
        graph.CreateNode(new("Float"));
        graph.History.Undo();
        Require(graph.CreateSnapshot().AssetId == id, "Undo lost the asset identity.");

        // Saving gives an identity once and keeps it; the saved file reads it back.
        var unsaved = Graph(null);
        var files = new ProjectFileService();
        await using var first = new MemoryStream();
        await files.SaveAsync(first, unsaved);
        var assigned = unsaved.AssetId ?? throw new InvalidOperationException("Saving did not give the asset an identity.");
        await using var second = new MemoryStream();
        await files.SaveAsync(second, unsaved);
        Require(unsaved.AssetId == assigned, "A second save changed the asset identity.");
        second.Position = 0;
        Require((await files.LoadAsync(second)).Graph.AssetId == assigned, "The saved project lost its asset identity.");

        // An export before the first save gives the identity and asks for a save; Save As renews it.
        var document = new GraphDocumentViewModel(Graph(null));
        Require(!document.IsDirty, "A new document starts dirty.");
        var ensured = document.EnsureAssetId();
        Require(document.IsDirty && document.EnsureAssetId() == ensured, "EnsureAssetId did not keep and mark the identity.");
        document.RenewAssetId();
        Require(document.Workspace.AssetId is { } renewed && renewed != ensured, "Save As did not renew the identity.");
    }

    private static void TransferCompile()
    {
        var id = Guid.NewGuid();
        Throws<InvalidOperationException>(() => LiveGameGraphCompiler.CompileAssetOverride(
            new(Graph(null).CreateSnapshot(), "Fire"), "Unreal"), "An asset without identity was transferred.");
        var graph = Graph(id);
        var unrealOnly = graph.CreateSnapshot() with { TargetEngines = ["Unreal"] };
        Throws<InvalidDataException>(() => LiveGameGraphCompiler.CompileAssetOverride(new(unrealOnly, "Fire"), "Unity"),
            "A transfer for an engine the effect does not target was compiled.");
        var package = SpawnableGroupPackageBinary.Deserialize(
            LiveGameGraphCompiler.CompileAssetOverride(new(graph.CreateSnapshot(), "Fire"), "Unity"));
        Require(package.AssetId == id && package.TargetEngine == "Unity",
            "The transfer is not the Unity export of the asset.");
        // A spawned test instance is not the asset: the game must never swap it for the asset's override.
        Require(SpawnableGroupPackageBinary.Deserialize(LiveGameGraphCompiler.Compile(new(graph.CreateSnapshot(), "Fire")))
            .AssetId == Guid.Empty, "A test instance package carries the asset identity.");
    }

    // ---- Core's endpoint through the C ABI ----
    private static unsafe class NativeGame
    {

        [StructLayout(LayoutKind.Sequential)]
        private struct EngineTable
        {
            public uint StructSize, Reserved;
            public IntPtr User, Create, Commit, Finish, Finished, RenderCount, ClearDebugDraw, Release, Ready, HasAsset;
        }

        private const string Native = "liberafx_native";
        [DllImport(Native, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libera_live_game_create(IntPtr limits, ref EngineTable engine, out IntPtr game);
        [DllImport(Native, CallingConvention = CallingConvention.Cdecl)]
        private static extern void libera_live_game_destroy(IntPtr game);
        [DllImport(Native, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libera_live_game_endpoint_open(IntPtr game, byte* root, ulong rootLength, byte* engine,
            ulong engineLength, uint processId);
        [DllImport(Native, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libera_live_game_endpoint_pump(IntPtr game);
        [DllImport(Native, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libera_live_game_endpoint_close(IntPtr game);
        [DllImport(Native, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libera_live_game_endpoint_text(IntPtr game, uint which, byte* destination, ulong capacity,
            out ulong count);
        [DllImport(Native, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libera_asset_override_copy(byte* asset, byte* destination, ulong capacity, out ulong count);
        [DllImport(Native, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libera_asset_override_count(out uint count, out ulong revision);
        [DllImport(Native, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libera_asset_override_revoke_all(out uint removed);

        public static volatile string MissingAsset = "";
        private static long playbacks;
        public static long Playbacks => Interlocked.Read(ref playbacks);

        [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
        private static int Create(void* user, byte* bytes, ulong count, uint debugDraw, ulong* playback, byte* error, ulong capacity)
        { *playback = (ulong)Interlocked.Increment(ref playbacks); return 0; }
        [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
        private static int Finish(void* user, ulong playback, double seconds) => 0;
        [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
        private static uint Finished(void* user, ulong playback) => 0;
        [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
        private static uint RenderCount(void* user, ulong playback) => 1;
        [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
        private static void Release(void* user, ulong playback) { }
        [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
        private static uint HasAsset(void* user, uint kind, byte* path, ulong length) =>
            Encoding.UTF8.GetString(path, (int)length) == MissingAsset ? 0u : 1u;

        public static byte[]? OverrideOf(Guid asset)
        {
            var id = asset.ToByteArray(bigEndian: true);
            fixed (byte* key = id)
            {
                var result = libera_asset_override_copy(key, null, 0, out var size);
                if (result == 8) return null; // LIBERA_NODE_NOT_FOUND
                Require(result == 4, "Override size query failed: " + result);
                var bytes = new byte[size];
                fixed (byte* destination = bytes)
                    Require(libera_asset_override_copy(key, destination, size, out _) == 0, "Override copy failed.");
                return bytes;
            }
        }

        public static uint OverrideCount()
        {
            Require(libera_asset_override_count(out var count, out _) == 0, "Override count failed.");
            return count;
        }


        public static IntPtr Open(string root)
        {
            var table = new EngineTable
            {
                StructSize = (uint)sizeof(EngineTable),
                Create = (IntPtr)(delegate* unmanaged[Cdecl]<void*, byte*, ulong, uint, ulong*, byte*, ulong, int>)&Create,
                Finish = (IntPtr)(delegate* unmanaged[Cdecl]<void*, ulong, double, int>)&Finish,
                Finished = (IntPtr)(delegate* unmanaged[Cdecl]<void*, ulong, uint>)&Finished,
                RenderCount = (IntPtr)(delegate* unmanaged[Cdecl]<void*, ulong, uint>)&RenderCount,
                Release = (IntPtr)(delegate* unmanaged[Cdecl]<void*, ulong, void>)&Release,
                HasAsset = (IntPtr)(delegate* unmanaged[Cdecl]<void*, uint, byte*, ulong, uint>)&HasAsset
            };
            Require(libera_live_game_create(IntPtr.Zero, ref table, out var game) == 0, "Native Live Game create failed.");
            var rootBytes = Encoding.UTF8.GetBytes(root);
            var engineBytes = "Unreal"u8.ToArray();
            fixed (byte* r = rootBytes)
            fixed (byte* e = engineBytes)
                Require(libera_live_game_endpoint_open(game, r, (ulong)rootBytes.Length, e, (ulong)engineBytes.Length,
                    (uint)Environment.ProcessId) == 0, "Native endpoint open failed.");
            return game;
        }

        public static string Directory(IntPtr game)
        {
            Require(libera_live_game_endpoint_text(game, 0, null, 0, out var count) == 4, "Endpoint directory query failed.");
            var text = new byte[count];
            fixed (byte* d = text) libera_live_game_endpoint_text(game, 0, d, count, out _);
            return Encoding.UTF8.GetString(text);
        }

        public static void Pump(IntPtr game) => libera_live_game_endpoint_pump(game);

        public static void Close(IntPtr game)
        {
            libera_asset_override_revoke_all(out _);
            libera_live_game_endpoint_close(game);
            libera_live_game_destroy(game);
        }
    }

    private static async Task EndToEndAsync(string isolatedRoot)
    {
        var root = Path.Combine(isolatedRoot, "spool-" + Guid.NewGuid().ToString("N")[..8]);
        System.IO.Directory.CreateDirectory(root);
        var game = NativeGame.Open(root);
        var endpointDirectory = NativeGame.Directory(game);

        // The game's owner thread: pumps the endpoint every few milliseconds.
        using var stop = new CancellationTokenSource();
        var pump = Task.Run(async () =>
        {
            while (!stop.IsCancellationRequested)
            {
                NativeGame.Pump(game);
                try { await Task.Delay(5, stop.Token); } catch (OperationCanceledException) { }
            }
        });
        try
        {
            var id = Guid.NewGuid();
            var graph = Graph(id);
                // The deadline is not under test here; 5 s was too short on a loaded machine running suites in parallel.
            var model = new LiveGameWindowViewModel(() => new(graph.CreateSnapshot(), "magic.fire.lfxproj"),
                TimeSpan.FromSeconds(30));
            try
            {
                model.EndpointDirectory = endpointDirectory;
                model.Consent = true;
                await model.ConnectCommand.ExecuteAsync(null);
                Require(model.Connected && model.SupportsAssetOverride && model.TransferCommand.CanExecute(null),
                    "Core's endpoint did not offer asset transfers: " + model.Status);
                Require(!model.RevokeAllCommand.CanExecute(null), "Revoke all was offered with no override.");

                await model.TransferCommand.ExecuteAsync(null);
                var transferred = NativeGame.OverrideOf(id) ?? throw new InvalidOperationException("The game holds no override: " + model.Status);
                var package = SpawnableGroupPackageBinary.Deserialize(transferred);
                Require(package.AssetId == id && package.TargetEngine == "Unreal",
                    "The override is not the asset's Unreal export.");
                Require(model.Overrides.Count == 1 && model.Overrides[0].Label == "magic.fire" &&
                    model.Overrides[0].Asset == id.ToString("D") && model.Overrides[0].Bytes == transferred.Length,
                    "The window does not list the game's override.");
                Require(NativeGame.Playbacks == 0, "A transfer made or replaced a running instance.");

                // A transfer referencing a mesh the game project lacks is refused; nothing changes in the game.
                DrawJson.PlacedModel(graph, "/Game/Missing/SM_Missing.SM_Missing");
                NativeGame.MissingAsset = "/Game/Missing/SM_Missing.SM_Missing";
                await model.TransferCommand.ExecuteAsync(null);
                Require(model.Status.Contains("NodeNotFound", StringComparison.Ordinal) &&
                    model.Status.Contains(NativeGame.MissingAsset, StringComparison.Ordinal),
                    "A missing engine asset did not refuse the transfer visibly: " + model.Status);
                Require(NativeGame.OverrideOf(id)!.SequenceEqual(transferred) && model.Overrides.Count == 1,
                    "A refused transfer changed the game's override.");
                NativeGame.MissingAsset = "";

                // Revoke the selected override; then transfer twice (same asset: still one) and revoke all.
                model.SelectedOverride = model.Overrides[0];
                await model.RevokeCommand.ExecuteAsync(null);
                Require(NativeGame.OverrideOf(id) is null && model.Overrides.Count == 0, "Revoke left the override: " + model.Status);
                await model.TransferCommand.ExecuteAsync(null);
                await model.TransferCommand.ExecuteAsync(null);
                Require(NativeGame.OverrideCount() == 1 && model.Overrides.Count == 1, "A second transfer of one asset added an override.");
                await model.RevokeAllCommand.ExecuteAsync(null);
                Require(NativeGame.OverrideCount() == 0 && model.Overrides.Count == 0, "Revoke all left overrides.");

                // Overrides outlive the editor connection.
                await model.TransferCommand.ExecuteAsync(null);
                model.DisconnectCommand.Execute(null);
                await model.DebugDisconnectCompletion;
                Require(!model.Connected && NativeGame.OverrideCount() == 1, "Disconnecting the editor revoked the game's override.");
            }
            finally { model.Dispose(); }
        }
        finally
        {
            stop.Cancel();
            await pump;
            NativeGame.Close(game);
        }
    }

    private static void Throws<T>(Action action, string message) where T : Exception
    {
        try { action(); }
        catch (T) { return; }
        throw new InvalidOperationException(message);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
