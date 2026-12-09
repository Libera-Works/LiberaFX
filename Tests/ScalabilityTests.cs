using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Mcp;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #109 stage 1 (docs/design/scalability.md): the Scalability node compiles its five tier values into the program,
// and the platform profile parses through the C ABI the engines use.
internal static class ScalabilityTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Parse(byte[] text, uint length, out ulong profile, byte[] error, uint capacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Release(ulong profile);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Limit(ulong profile, uint limit, byte tier, out ulong value, out byte found);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int DefaultTier(ulong profile, out byte tier, out byte found);

    public static void Run()
    {
        // Compile: a Scalability node feeding Add carries Low..Cinematic as constants.
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager()) { AutoDestroyWhenIdle = false };
        var scalability = graph.CreateNode(new("Scalability"));
        var tier = graph.CreateNode(new("QualityTier"));
        var add = graph.CreateNode(GraphNodeKind.Add);
        foreach (var (id, value) in new[] { ("low", 11.5), ("medium", 22.5), ("high", 33.5), ("ultra", 44.5), ("cinematic", 55.5) })
        {
            var task = LiberaFxMcpTools.SetParameter(new ActiveGraphProvider(graph), scalability.Id.ToString(), id, JsonSerializer.SerializeToElement(value));
            Dispatcher.UIThread.RunJobs();
            task.GetAwaiter().GetResult();
        }
        if (!graph.TryConnectNodes(scalability, add, out var error, targetPortId: "a", sourcePortId: "value") ||
            !graph.TryConnectNodes(tier, add, out error, targetPortId: "b", sourcePortId: "value"))
            throw new Exception(error);
        var bytes = VfxProgram.Compile(graph.CreateSnapshot()).ToBinary();
        foreach (var expected in new[] { 11.5, 22.5, 33.5, 44.5, 55.5 })
            if (!Contains(bytes, BitConverter.GetBytes(expected)))
                throw new Exception($"Scalability value {expected} is missing from the compiled program.");

        // Profile through the C ABI.
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var parse = Export<Parse>("libera_runtime_profile_parse");
        var release = Export<Release>("libera_runtime_profile_release");
        var limit = Export<Limit>("libera_runtime_profile_limit");
        var defaultTier = Export<DefaultTier>("libera_runtime_profile_default_tier");
        var text = Encoding.UTF8.GetBytes("[profile]\nname = Handheld\ndefaultTier = Medium\n[limits]\nmaxCpuParticles = 20000\n[tier.Low]\nmaxCpuParticles = 8000\n");
        var message = new byte[256];
        if (parse(text, (uint)text.Length, out var profile, message, (uint)message.Length) != 0)
            throw new Exception("Profile parse failed: " + Encoding.UTF8.GetString(message).TrimEnd('\0'));
        if (limit(profile, 4, 0, out var low, out var lowFound) != 0 || lowFound != 1 || low != 8000 ||
            limit(profile, 4, 2, out var high, out _) != 0 || high != 20000 ||
            limit(profile, 6, 2, out _, out var fluidFound) != 0 || fluidFound != 0 ||
            defaultTier(profile, out var tierValue, out var tierFound) != 0 || tierFound != 1 || tierValue != 1)
            throw new Exception("Profile limits read back wrong.");
        if (release(profile) != 0 || release(profile) == 0) throw new Exception("Profile release is not single-use.");
        var bad = Encoding.UTF8.GetBytes("[limits]\nmaxEffects = lots\n");
        if (parse(bad, (uint)bad.Length, out _, message, (uint)message.Length) != 1 ||
            !Encoding.UTF8.GetString(message).StartsWith("line 2:", StringComparison.Ordinal))
            throw new Exception("A bad profile must fail with its line number.");
        // Editor tier preview: index 0 = engine (-1), 1..5 = Low..Cinematic.
        var playback = new EditorPlayback();
        if (playback.Snapshot.QualityTier != -1 || playback.QualityOptions.Count != 6) throw new Exception("Tier preview must start at Engine.");
        playback.Quality = 4;
        if (playback.Snapshot.QualityTier != 3) throw new Exception("Tier preview Ultra must send tier 3.");
        playback.Quality = 9;
        if (playback.Quality != 4) throw new Exception("An out-of-range tier preview must be ignored.");
        // GPU programs: the Scalability op lowers to the qualityTier uniform (slot 22), and the MCP description lists both.
        var gpuUpdate = LiberaGpu.Core.GpuDsl.Compile("@Custom0 = scalability(1, 2, 3, 4, 5);", "update", LiberaGpu.Core.KernelStage.Update);
        var gpuSample = LiberaGpu.Core.GpuSamples.CreateEmitter();
        var gpuCompiled = LiberaGpu.Core.GpuCompiler.Compile(gpuSample with { Kernels = [gpuSample.Kernels[0], gpuUpdate] });
        if (!gpuCompiled.RegisterKernels.Single(k => k.Stage == LiberaGpu.Core.KernelStage.Update).Instructions.Any(i =>
                i.Opcode == LiberaGpu.Core.GpuInstructionOpcode.ReadUniform && i.Aux == (uint)LiberaGpu.Core.GpuUniformSlot.QualityTier))
            throw new Exception("GPU Scalability must read the quality tier uniform.");
        var describe = GpuParticleMcpTools.Describe();
        if (!describe.Contains("\"Scalability\"", StringComparison.Ordinal) || !describe.Contains("qualityTier", StringComparison.Ordinal))
            throw new Exception("gpu_describe must list Scalability and qualityTier.");
        Console.WriteLine("Scalability: tier values compiled (CPU and GPU); profile parsed, limits per tier, errors with line numbers.");
    }

    private static bool Contains(byte[] haystack, byte[] needle)
    {
        for (var i = 0; i + needle.Length <= haystack.Length; i++)
            if (haystack.AsSpan(i, needle.Length).SequenceEqual(needle)) return true;
        return false;
    }
}
