using System.Runtime.InteropServices;
using Avalonia.Threading;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #289 (docs/design/instance-tags-and-time.md), --game-tags. The effect's game tags: free text, normalized, one undo
// step (editor and MCP libera_game_tags), saved in the .lfxproj, baked into the root render configuration as "gameTags"
// and never mixed with the effect tags; the native runtime reads them and adds the tags the game gives at creation.
internal static class GameTagEditorTests
{
    public static void Run()
    {
        Normalization();
        Package();
        EditorAndMcp();
        Native();
        Console.WriteLine("Game tags: normalization, package, effect tags kept apart, editor / MCP / undo, save and load, " +
                          "native creation tags passed.");
    }

    private static GraphSnapshot Fountain()
    {
        var path = Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "CpuFountain.lfxproj");
        using var stream = new MemoryStream(File.ReadAllBytes(path));
        return ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
    }

    private static void Normalization()
    {
        Require(GameTags.Parse(" Battle.Enemy ,\nPlayer.Buff\r\n, ,Battle.Enemy") is ["Battle.Enemy", "Player.Buff"],
            "Trimmed, empties dropped, duplicates once, order kept.");
        Require(GameTags.Parse("  ") is null && GameTags.Normalize([]) is null, "No tags is null.");
        Require(GameTags.Error(Enumerable.Range(0, 65).Select(i => "T" + i).ToArray()) is not null, "At most 64.");
        Require(GameTags.Error([new string('x', 256)]) is not null, "At most 255 bytes.");
        Require(GameTags.Error(["戦闘.敵", "Any Free Text/With:Symbols"]) is null, "Free text, any characters.");
    }

    private static string? RenderTags(GraphSnapshot graph)
    {
        using var render = JsonDocument.Parse(SpawnableGroupPackage.Compile(graph).RootRenderConfiguration);
        return render.RootElement.TryGetProperty(GameTags.RenderProperty, out var value) ? value.GetRawText() : null;
    }

    private static void Package()
    {
        var root = Fountain();
        Require(RenderTags(root) is null, "No game tags, nothing written.");
        var tagged = root with { GameTags = ["Battle.Enemy", "Cutscene.Keep"] };
        Require(RenderTags(tagged) == "[\"Battle.Enemy\",\"Cutscene.Keep\"]", "Game tags reach the package.");
        var table = WorldFieldTable.Extract(tagged);
        Require(!table.EffectTags.Contains("Battle.Enemy"), "Game tags never become effect tags.");
    }

    private static void EditorAndMcp()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var provider = new ActiveGraphProvider(graph);
        var json = Mcp(LiberaFx.Services.Mcp.GameTagsMcpTools.GameTags(provider, "Battle.Enemy, Player"));
        Require(json.Contains("\"Battle.Enemy\"") && graph.GameTags is ["Battle.Enemy", "Player"], "MCP sets the tags: " + json);
        Require(graph.History.Undo() && graph.GameTags is null, "One undo step.");
        Require(graph.History.Redo() && graph.GameTags is ["Battle.Enemy", "Player"], "Redo.");
        var read = Mcp(LiberaFx.Services.Mcp.GameTagsMcpTools.GameTags(provider));
        Require(read.Contains("\"Player\""), "MCP reads the tags.");
        try
        {
            graph.SetRootGameTags(Enumerable.Range(0, 65).Select(i => "T" + i));
            throw new InvalidOperationException("65 tags were accepted.");
        }
        catch (ArgumentException)
        {
        }
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        Require(Encoding.UTF8.GetString(stream.ToArray()).Contains("\"GameTags\""), "Saved in the .lfxproj.");
        stream.Position = 0;
        var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
        Require(loaded.GameTags is ["Battle.Enemy", "Player"], "Loaded back.");
        _ = Mcp(LiberaFx.Services.Mcp.GameTagsMcpTools.GameTags(provider, ""));
        Require(graph.GameTags is null, "An empty string clears them.");
    }

    // The compiled package in the native runtime: the package's tags first, then the creation tags.
    private static void Native()
    {
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Fountain() with { GameTags = ["Battle"] }));
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            Check(Export<CreatePool>("libera_spawnable_host_pool_create")(bytes, (ulong)bytes.Length, IntPtr.Zero, out var pool), "pool");
            var tag = Marshal.StringToCoTaskMemUTF8("Player.Buff");
            var tags = Marshal.AllocCoTaskMem(IntPtr.Size);
            try
            {
                Marshal.WriteIntPtr(tags, tag);
                var options = new InstanceOptions { Size = (uint)Marshal.SizeOf<InstanceOptions>(), Tags = tags, Count = 1 };
                Check(Export<Acquire>("libera_spawnable_host_pool_acquire_with_options")(pool, ref options, out var host), "acquire");
                Check(Export<TagCount>("libera_spawnable_host_game_tag_count")(host, out var count), "count");
                var buffer = new byte[64];
                var names = new List<string>();
                for (var index = 0u; index < count; index++)
                {
                    Check(Export<TagAt>("libera_spawnable_host_game_tag")(host, index, buffer, (uint)buffer.Length, out var length), "tag");
                    names.Add(Encoding.UTF8.GetString(buffer, 0, (int)length));
                }
                Require(names is ["Battle", "Player.Buff"], "Package tags first, then the creation tags: " + string.Join(",", names));
                Check(Export<Release>("libera_spawnable_host_release")(host), "release host");
                Check(Export<Release>("libera_spawnable_host_pool_release")(pool), "release pool");
            }
            finally
            {
                Marshal.FreeCoTaskMem(tags);
                Marshal.FreeCoTaskMem(tag);
            }
        }
        finally
        {
            NativeLibrary.Free(library);
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct InstanceOptions
    {
        public uint Size;
        public IntPtr Tags;
        public uint Count;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreatePool(byte[] bytes, ulong length, IntPtr options, out ulong pool);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Acquire(ulong pool, ref InstanceOptions options, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int TagCount(ulong host, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int TagAt(ulong host, uint index, byte[] buffer, uint capacity, out uint length);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong handle);

    private static string Mcp(Task<string> task)
    {
        while (!task.IsCompleted) Dispatcher.UIThread.RunJobs();
        return task.GetAwaiter().GetResult();
    }

    private static void Check(int status, string step) => Require(status == 0, $"Native {step} failed: {status}");

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
