using System.Runtime.InteropServices;
using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Native;

/// <summary>What one scope of a package keeps on the GPU. Effect: "" while its name is not known. Group: the name of the Spawnable Group, or null for the effect itself.</summary>
public sealed record GpuScopeMemory(string Effect, string? Group, ulong Bytes)
{
    private string Scope => Group is null ? Effect.Length == 0 ? "The effect" : $"'{Effect}'" : $"The Spawnable Group '{Group}'" + (Effect.Length == 0 ? "" : $" of '{Effect}'");
    /// <summary>The Interpolate node that makes the most points, as a sentence, or "".</summary>
    public string Detail { get; init; } = "";
    /// <summary>In whole MiB, rounded up.</summary>
    public ulong MiB => (Bytes + 1024 * 1024 - 1) / (1024 * 1024);
    public static int LimitMiB => LimitRegistry.Count(GpuMemoryCheck.Limit);
    private const string Advice = "Lower the capacity of its GPU particles, the points of their Trails, the Pieces per link of Interpolate, or the grids of its fluids.";

    internal string Refusal => $"{Scope} needs {MiB} MiB of graphics memory, and one effect may hold {LimitMiB} MiB, so it would not play. {Advice}" +
        LimitRegistry.Cite(GpuMemoryCheck.Limit) + Detail;
    /// <summary>For a scope that needs more than half of the limit.</summary>
    public string Warning => $"{Scope} needs {MiB} MiB of the {LimitMiB} MiB of graphics memory that one effect may hold. " +
        (Group is null ? "What its Spawnable Groups need has to fit into the rest." : "Two instances of it do not fit at the same time.") +
        $" {Advice}" + LimitRegistry.Cite(GpuMemoryCheck.Limit);
}

/// <summary>One scope alone needs more than an effect may hold. The editor shows it in its language.</summary>
public sealed class GpuMemoryException(GpuScopeMemory scope) : InvalidOperationException(scope.Refusal)
{
    public GpuScopeMemory Scope => scope;
}

/// <summary>
/// Whether each scope of an exported package fits into the graphics memory of an effect. Core counts the bytes and decides (the same functions
/// as when a game plays the effect), so there is no second formula here. Not checked: a package that Core cannot load without the game (its own
/// C++ nodes), a scope with an operator of a project's node pack, a computer without the native library (<see cref="PackageLoadCheck"/> says so), how many instances run at once, and procedural resources.
/// </summary>
public static class GpuMemoryCheck
{
    public const string Limit = "effect-gpu-memory";
    private const int Unsupported = 3; // LiberaResult
    private const uint HighestFeatureLevel = 3; // there every draw is on

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Payload(ulong host, uint scope, uint featureLevel, out IntPtr payload, byte[]? message, ulong capacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int PayloadBytes(IntPtr payload, out ulong bytes);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void Destroy(IntPtr payload);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Refuse(byte[] effect, uint length, ulong held, ulong wanted, byte[]? text, uint capacity, out uint bytes);

    /// <summary>Throws for a scope that does not fit alone; returns those of which two do not fit.</summary>
    public static IReadOnlyList<GpuScopeMemory> Require(byte[] bytes, SpawnableGroupPackage package, string effect)
    {
        var large = Scopes(bytes, package, effect).Where(scope => !Fits(scope.Bytes, scope.Bytes)).ToArray();
        return large.FirstOrDefault(scope => !Fits(0, scope.Bytes)) is { } refused ? throw new GpuMemoryException(refused) : large;
    }

    /// <summary>The scopes with work on the GPU: the effect itself, then its groups in the order of the package.</summary>
    internal static IReadOnlyList<GpuScopeMemory> Scopes(byte[] bytes, SpawnableGroupPackage package, string effect)
    {
        var used = new List<(uint Index, string? Group, string Detail)>();
        if (package.RootGpuPrograms.Length > 0 || package.RootGpuContainers.Count > 0) used.Add((0, null, package.RootLargestInterpolate));
        for (var index = 0; index < package.Templates.Count; index++)
            if (package.Templates[index] is { } template && (template.GpuPrograms.Length > 0 || template.GpuContainers.Count > 0))
                used.Add(((uint)index + 1, template.Name is { Length: > 0 } name ? name : "Spawnable Group", template.LargestInterpolate));
        var found = new List<GpuScopeMemory>();
        if (used.Count == 0) return found;
        PackageLoadCheck.WithHost(bytes, host =>
        {
            foreach (var (index, group, detail) in used)
            {
                var message = new byte[1024];
                var result = CoreLibrary.Function<Payload>("libera_spawnable_host_gpu_payload")(host, index, HighestFeatureLevel, out var payload, message, (ulong)message.Length);
                if (result == Unsupported) continue; // an operator of a project's own node pack: only the game's shaders have it
                if (result != 0)
                    throw new InvalidOperationException($"The GPU work of '{group ?? effect}' cannot be read: {Encoding.UTF8.GetString(message).TrimEnd('\0')}");
                try
                {
                    if (CoreLibrary.Function<PayloadBytes>("libera_gpu_payload_bytes")(payload, out var size) == 0) found.Add(new(effect, group, size) { Detail = detail });
                }
                finally { CoreLibrary.Function<Destroy>("libera_gpu_payload_destroy")(payload); }
            }
        });
        return found;
    }

    /// <summary>Whether an effect that holds these bytes may take more.</summary>
    internal static bool Fits(ulong held, ulong wanted)
    {
        var result = CoreLibrary.Function<Refuse>("libera_effect_memory_refusal")([], 0, held, wanted, null, 0, out var length);
        return result == 0 ? length == 0 : throw new InvalidOperationException($"Core does not say whether {wanted} bytes fit ({result}).");
    }
}
