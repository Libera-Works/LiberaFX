using System.Runtime.InteropServices;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Preview;

/// <summary>
/// #274 (docs/design/gpu-children.md §5): whether the instances of a Spawnable template run each GPU Particle system
/// in one dispatch per step ("batch") or one system per instance, and why. Core decides it per program
/// (gpu_batch::programFallback, LiberaGpuProgramInfo.batchFallback), so every engine reports the same reason.
/// </summary>
public sealed record GpuBatchRow(Guid TemplateId, string TemplateName, Guid SystemId, string Name, string Batch)
{
    public bool Batched => Batch == "batch";

    /// <summary>A readable sentence for the reason (a current limit of the batch, not advice about nodes).</summary>
    public string Text => GpuBatchReport.Describe(Batch);

    /// <summary>
    /// The reason per engine: Core's reason, except where an engine does not batch yet (Unity batches GPU children from
    /// stage 2, the pool as the particle storage: <see cref="GpuBatchReport.EngineStage1Unsupported"/>).
    /// </summary>
    public IReadOnlyDictionary<string, string> Engines => new Dictionary<string, string>
    {
        ["unreal"] = Batch,
        ["godot"] = Batch,
        ["unity"] = Batched ? GpuBatchReport.EngineStage1Unsupported : Batch
    };
}

public static class GpuBatchReport
{
    // The leading members of LiberaGpuProgramInfo up to batchFallback (Core copies min(structSize, its size)).
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct ProgramInfo
    {
        public uint StructSize, Flags;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] NodeId;
        public uint Capacity, CustomFloatStride;
        public double SpawnRate;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] SpawnRateSource;
        public uint SpawnRateComponent, ResourceCount, RendererCount, TopologyDrawCount, ParticleFieldCount;
        public uint FieldSourceTagCount, FieldSourceSlots, BatchFallback;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct PayloadInfo
    {
        public uint StructSize, ContainerCount, ProgramCount, Fluid2DCount, Fluid3DCount;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ReadPayload(byte[] containers, ulong containerBytes, byte[] programs, ulong programBytes,
        byte[] render, ulong renderBytes, out IntPtr payload, [Out] byte[] message, ulong messageCapacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate void DestroyPayload(IntPtr payload);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int PayloadInfoFunction(IntPtr payload, ref PayloadInfo info);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ProgramInfoFunction(IntPtr payload, uint program, ref ProgramInfo info);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate IntPtr FallbackName(uint fallback);

    /// <summary>
    /// An engine difference, not a Core reason: the engine has no batch over a scratch pool (stage 1) and batches from
    /// stage 2 (Unity: buffers are copied whole only, so the copies would cost more than the batch saves).
    /// </summary>
    public const string EngineStage1Unsupported = "engineStage1Unsupported";

    /// <summary>Reason ids (Core gpu_batch::fallbackName, and the engine difference) and their texts.</summary>
    public static string Describe(string batch) => batch switch
    {
        "batch" => "the instances run together, one dispatch per step",
        "single" => "one instance: nothing to batch",
        "disabled" => "batching turned off by the host",
        "topology" => "GPU topologies (Ribbon renderers, custom topology) still run per instance",
        "constraints" => "the constraint solver still runs per instance",
        "events" => "GPU event spawn and Event Points still run per instance",
        "pointSetPublish" => "systems that publish a GPU Point Set still run per instance",
        "particleFields" => "Particle Fields and field readback still run per instance",
        "instanceFluid" => "a texture slot reads a fluid of the instance: still per instance",
        "worldFields" => "World Field and Point Set reads still run per instance",
        EngineStage1Unsupported => "this engine batches GPU children from stage 2 (the pool as the particle storage); per instance until then",
        _ => batch
    };

    /// <summary>
    /// One row per GPU Particle system of every template, read through Core (<paramref name="nativeLibrary"/>);
    /// empty when the library is older than #274.
    /// </summary>
    public static IReadOnlyList<GpuBatchRow> Read(SpawnableGroupPackage package, string nativeLibrary,
        IReadOnlyDictionary<Guid, string> names)
    {
        var rows = new List<GpuBatchRow>();
        var library = NativeLibrary.Load(nativeLibrary);
        try
        {
            if (!NativeLibrary.TryGetExport(library, "libera_gpu_batch_fallback_name", out var nameExport)) return rows;
            var read = Marshal.GetDelegateForFunctionPointer<ReadPayload>(NativeLibrary.GetExport(library, "libera_gpu_payload_read"));
            var destroy = Marshal.GetDelegateForFunctionPointer<DestroyPayload>(NativeLibrary.GetExport(library, "libera_gpu_payload_destroy"));
            var info = Marshal.GetDelegateForFunctionPointer<PayloadInfoFunction>(NativeLibrary.GetExport(library, "libera_gpu_payload_info"));
            var program = Marshal.GetDelegateForFunctionPointer<ProgramInfoFunction>(NativeLibrary.GetExport(library, "libera_gpu_payload_program"));
            var name = Marshal.GetDelegateForFunctionPointer<FallbackName>(nameExport);
            var message = new byte[512];
            foreach (var template in package.Templates)
            {
                if (template.GpuPrograms.Length == 0) continue;
                Array.Clear(message);
                var containers = SpawnableGroupPackageBinary.GpuContainerBytes(template.GpuContainers);
                var result = read(containers, (ulong)containers.Length, template.GpuPrograms, (ulong)template.GpuPrograms.Length, template.RenderConfiguration,
                    (ulong)template.RenderConfiguration.Length, out var payload, message, (ulong)message.Length);
                if (result != 0 || payload == IntPtr.Zero)
                    throw new InvalidOperationException("Core rejected a template's GPU programs: " +
                        System.Text.Encoding.UTF8.GetString(message, 0, Math.Max(0, Array.IndexOf(message, (byte)0))));
                try
                {
                    var scope = new PayloadInfo { StructSize = (uint)Marshal.SizeOf<PayloadInfo>() };
                    if (info(payload, ref scope) != 0) continue;
                    for (var index = 0u; index < scope.ProgramCount; ++index)
                    {
                        var item = new ProgramInfo { StructSize = (uint)Marshal.SizeOf<ProgramInfo>(), NodeId = new byte[16], SpawnRateSource = new byte[16] };
                        if (program(payload, index, ref item) != 0) continue;
                        var id = new Guid(item.NodeId, bigEndian: true);
                        rows.Add(new(template.ContainerId, names.GetValueOrDefault(template.ContainerId) ?? template.ContainerId.ToString("D"),
                            id, names.GetValueOrDefault(id) ?? id.ToString("D"),
                            Marshal.PtrToStringUTF8(name(item.BatchFallback)) ?? "unknown"));
                    }
                }
                finally
                {
                    destroy(payload);
                }
            }
        }
        finally
        {
            NativeLibrary.Free(library);
        }
        return rows;
    }
}
