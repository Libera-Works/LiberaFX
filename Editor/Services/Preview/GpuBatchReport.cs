using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Preview;

/// <summary>
/// #274 / #278 (docs/design/gpu-children.md §5, §8): whether a GPU Particle system runs with the others of its program
/// ("batch": its particles live in a slot of the shared GPU pool of its program content, any effect or package, and
/// the pool steps once per kernel a frame) or alone, and why. Core decides it per program (gpu_batch::programFallback,
/// LiberaGpuProgramInfo.batchFallback), so every engine reports the same reason. SlotBytes: the particles and custom
/// data of one running system, in its pool slot when batched, else in buffers of its own.
/// </summary>
public sealed record GpuBatchRow(Guid TemplateId, string TemplateName, Guid SystemId, string Name, string Batch,
    uint Capacity = 0, uint CustomFloatStride = 0, uint ParticleLayout = 0)
{
    public bool Batched => Batch == "batch";

    public long SlotBytes => (long)Capacity * (GpuParticleLayout.Bytes(ParticleLayout) + (long)CustomFloatStride * 4);

    /// <summary>A readable sentence for the reason (a current limit of the batch, not advice about nodes).</summary>
    public string Text => GpuBatchReport.Describe(Batch);

    /// <summary>The reason per engine: Core's reason on every engine (#278: Unity batches too).</summary>
    public IReadOnlyDictionary<string, string> Engines => new Dictionary<string, string>
    {
        ["unreal"] = Batch,
        ["godot"] = Batch,
        ["unity"] = Batch
    };
}

public static class GpuBatchReport
{
    // LiberaGpuProgramInfo (Core copies min(structSize, its size)).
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
        public double FieldSourceCell;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 14 * 16 + 2 * 16)] public byte[] MatricesAndBurst;
        public uint PointSetPublishCount, NodePackCount, EventSpawnSet, EventSpawnPerEvent, ConstraintCount, ParticleLayout;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct PayloadInfo
    {
        public uint StructSize, ContainerCount, ProgramCount, Fluid2DCount, Fluid3DCount;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ReadPayload(byte[] gpu, ulong gpuBytes,
        byte[] render, ulong renderBytes, uint featureLevel, out IntPtr payload, [Out] byte[] message, ulong messageCapacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate void DestroyPayload(IntPtr payload);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int PayloadInfoFunction(IntPtr payload, ref PayloadInfo info);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ProgramInfoFunction(IntPtr payload, uint program, ref ProgramInfo info);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate IntPtr FallbackName(uint fallback);

    /// <summary>Reason ids (Core gpu_batch::fallbackName) and their texts.</summary>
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
                var gpu = SpawnableGroupPackageBinary.GpuBlock(template.GpuContainers, template.GpuPrograms);
                var draws = SpawnableGroupPackageBinary.DrawBlock(template.RenderConfiguration);
                var result = read(gpu, (ulong)gpu.Length, draws, (ulong)draws.Length, 0, out var payload, message, (ulong)message.Length);
                if (result != 0 || payload == IntPtr.Zero)
                    throw new InvalidOperationException("Core rejected a template's GPU programs: " +
                        System.Text.Encoding.UTF8.GetString(message, 0, Math.Max(0, Array.IndexOf(message, (byte)0))));
                try
                {
                    var scope = new PayloadInfo { StructSize = (uint)Marshal.SizeOf<PayloadInfo>() };
                    if (info(payload, ref scope) != 0) continue;
                    for (var index = 0u; index < scope.ProgramCount; ++index)
                    {
                        var item = new ProgramInfo { StructSize = (uint)Marshal.SizeOf<ProgramInfo>(), NodeId = new byte[16], SpawnRateSource = new byte[16], MatricesAndBurst = new byte[16 * 16] };
                        if (program(payload, index, ref item) != 0) continue;
                        var id = new Guid(item.NodeId, bigEndian: true);
                        rows.Add(new(template.ContainerId, names.GetValueOrDefault(template.ContainerId) ?? template.ContainerId.ToString("D"),
                            id, names.GetValueOrDefault(id) ?? id.ToString("D"),
                            Marshal.PtrToStringUTF8(name(item.BatchFallback)) ?? "unknown", item.Capacity, item.CustomFloatStride, item.ParticleLayout));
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
