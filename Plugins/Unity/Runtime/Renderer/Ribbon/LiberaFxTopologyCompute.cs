using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>A component's choice: the project's <see cref="LiberaFxTopology.DefaultBackend"/>, or its own.</summary>
    public enum LiberaFxTopologyBackendChoice { ProjectDefault = 0, Parent = 1, ComputeOnly = 2 }

    /// <summary>The project's topology backend (#88). Set it before effects start playing, for example from a
    /// [RuntimeInitializeOnLoadMethod]; effects read it when they play.</summary>
    public static class LiberaFxTopology
    {
        public static LiberaFxTopologyBackend DefaultBackend { get; set; } = LiberaFxTopologyBackend.Parent;

        internal static LiberaFxTopologyBackend Resolve(LiberaFxTopologyBackendChoice choice) =>
            choice == LiberaFxTopologyBackendChoice.Parent ? LiberaFxTopologyBackend.Parent :
            choice == LiberaFxTopologyBackendChoice.ComputeOnly ? LiberaFxTopologyBackend.ComputeOnly : DefaultBackend;
    }

    // liberafx/Renderer.h (#88).
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeTopologyComputeFrame
    {
        public uint structSize, version;
        public fixed uint constants[32]; // LiberaTopologyComputeConstants, in the shader's order
        public fixed float pointRows[12];
        public IntPtr particles;
        public uint particleCount, historyCount, metaCount, pointCount, segmentCount, counterCount, keepState, dispatchCount;
        public IntPtr dispatches;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeTopologyComputeDispatch
    {
        public uint kernel, rule, repeat, reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativeTopologyComputeReadback
    {
        public uint structSize, counterCount;
        public IntPtr counters, points;
        public ulong pointFloats;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativeTopologyComputeExecutor
    {
        public uint structSize, reserved;
        public IntPtr run, user;
    }

    /// <summary>Where a Ribbon renderer's particle topology was built (libera_ribbon_adapter_topology_status).</summary>
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    public struct LiberaFxTopologyStatus
    {
        public uint structSize, backend, lastOnCompute, fallback;
        public ulong computeUpdates, cpuUpdates;
    }

    internal static unsafe class NativeTopologyCompute
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate NativeResult Run(IntPtr user, NativeTopologyComputeFrame* frame, NativeTopologyComputeReadback* readback);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_set_topology_compute(IntPtr adapter, ref NativeTopologyComputeExecutor executor);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_topology_status(IntPtr adapter, ref LiberaFxTopologyStatus status);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_wants_topology_compute(IntPtr adapter, ulong host, out uint wants);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_take_fallback(IntPtr adapter, out uint fallback);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_topology_backend(ulong host, out uint backend);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern IntPtr libera_topology_fallback_name(uint fallback);

        internal static string FallbackName(uint fallback) => Marshal.PtrToStringAnsi(libera_topology_fallback_name(fallback));

        static NativeTopologyCompute()
        {
            if (sizeof(NativeTopologyComputeFrame) != 232 || sizeof(NativeTopologyComputeReadback) != 32 ||
                sizeof(NativeTopologyComputeExecutor) != 24 || sizeof(LiberaFxTopologyStatus) != 32)
                throw new InvalidOperationException("The topology compute structs are not the C layout.");
        }
    }

    /// <summary>
    /// #88 ComputeOnly in Unity: runs the gpu-topology kernels Core lists for one Ribbon renderer's CPU particle topology
    /// (LiberaGpuTopology.compute) and reads the built points back in the same update. Main thread only.
    /// </summary>
    internal sealed unsafe class LiberaFxTopologyCompute : IDisposable
    {
        static readonly int ParticlesId = Shader.PropertyToID("_Particles"), HistoryId = Shader.PropertyToID("_History"),
            MetaId = Shader.PropertyToID("_Meta"), PointsId = Shader.PropertyToID("_Points"), SegmentsId = Shader.PropertyToID("_Segments"),
            CountersId = Shader.PropertyToID("_Counters"), PointRowsId = Shader.PropertyToID("_PointRows"), DrawnId = Shader.PropertyToID("_Drawn");
        static readonly int[] ConstantIds = Array.ConvertAll(new[] { "_Capacity", "_Rule", "_TrailPoints", "_PointCapacity",
            "_SegmentCapacity", "_Planes", "_UvMode", "_Reset", "_Time", "_MaxAge", "_MinDistance", "_MaxSegment",
            "_TailWidth", "_TailAlpha", "_WidthScale" }, Shader.PropertyToID);
        static readonly int[] VectorIds = Array.ConvertAll(new[] { "_Uv", "_Tint", "_Center", "_Neighbors" }, Shader.PropertyToID);
        static readonly NativeTopologyCompute.Run RunCallback = RunNative;
        static readonly IntPtr RunPointer = Marshal.GetFunctionPointerForDelegate(RunCallback);

        readonly ComputeShader shader;
        readonly int[] kernels = new int[5];
        GCHandle self;
        ComputeBuffer history, meta;
        uint[] particleWords = Array.Empty<uint>(), counterWords = new uint[1];
        float[] points = Array.Empty<float>();
        GCHandle pinnedCounters, pinnedPoints;

        /// <summary>Null when this device has no compute shaders or the kernels are missing (the topology then stays on the CPU).</summary>
        internal static LiberaFxTopologyCompute TryCreate()
        {
            if (!SystemInfo.supportsComputeShaders) return null;
            var source = Resources.Load<ComputeShader>("LiberaGpuTopology");
            return source ? new LiberaFxTopologyCompute(source) : null;
        }

        LiberaFxTopologyCompute(ComputeShader source)
        {
            shader = LiberaComputeClone.Of(source);
            shader.hideFlags = HideFlags.HideAndDontSave;
            var names = new[] { "Trail", "Neighbors", "Seed", "Relax", "Build" };
            for (var kernel = 0; kernel < 5; ++kernel) kernels[kernel] = shader.FindKernel(names[kernel]);
            self = GCHandle.Alloc(this);
        }

        internal NativeTopologyComputeExecutor Executor => new NativeTopologyComputeExecutor
        {
            structSize = (uint)sizeof(NativeTopologyComputeExecutor), run = RunPointer, user = GCHandle.ToIntPtr(self)
        };

        [AOT.MonoPInvokeCallback(typeof(NativeTopologyCompute.Run))]
        static NativeResult RunNative(IntPtr user, NativeTopologyComputeFrame* frame, NativeTopologyComputeReadback* readback)
        {
            try
            {
                var owner = user == IntPtr.Zero ? null : GCHandle.FromIntPtr(user).Target as LiberaFxTopologyCompute;
                return owner == null || frame == null || readback == null ? NativeResult.InvalidArgument : owner.Execute(frame, readback);
            }
            catch (Exception error)
            {
                Debug.LogException(error);
                return NativeResult.InternalError;
            }
        }

        NativeResult Execute(NativeTopologyComputeFrame* frame, NativeTopologyComputeReadback* readback)
        {
            if (frame->structSize < sizeof(NativeTopologyComputeFrame) || frame->version != 1 ||
                frame->particleCount != frame->constants[0] || (frame->particleCount != 0 && frame->particles == IntPtr.Zero))
                return NativeResult.InvalidArgument;
            var historyCount = (int)Math.Max(frame->historyCount, 1u);
            var metaCount = (int)Math.Max(frame->metaCount, 1u);
            var pointCount = (int)Math.Max(frame->pointCount, 3u);
            var segmentCount = (int)Math.Max(frame->segmentCount, 1u);
            var counterCount = (int)Math.Max(frame->counterCount, 16u);
            if (frame->keepState == 0 || history == null || history.count != historyCount || meta == null || meta.count != metaCount)
            {
                history?.Release();
                meta?.Release();
                history = new ComputeBuffer(historyCount, 16);
                meta = new ComputeBuffer(metaCount, 16);
                history.SetData(new uint[historyCount * 4]);
                meta.SetData(new uint[metaCount * 4]);
            }
            var particleCount = (int)Math.Max(frame->particleCount, 1u);
            if (particleWords.Length < particleCount * LiberaGpuLayout.ParticleWords) particleWords = new uint[particleCount * LiberaGpuLayout.ParticleWords];
            Array.Clear(particleWords, 0, particleCount * LiberaGpuLayout.ParticleWords);
            if (frame->particleCount != 0)
                fixed (uint* words = particleWords)
                    Buffer.MemoryCopy((void*)frame->particles, words, (long)particleWords.Length * 4, (long)frame->particleCount * LiberaGpuLayout.ParticleStride);
            var rows = new uint[12];
            fixed (uint* target = rows) Buffer.MemoryCopy(frame->pointRows, target, 48, 48);
            var particles = LiberaGpuLayout.NewParticles(particleCount);
            var pointBuffer = new ComputeBuffer(pointCount, 16);
            var segments = new ComputeBuffer(segmentCount, 4);
            var counters = new ComputeBuffer(counterCount, 4);
            var pointRows = new ComputeBuffer(3, 16);
            try
            {
                particles.SetData(particleWords, 0, 0, particleCount * LiberaGpuLayout.ParticleWords);
                counters.SetData(new uint[counterCount]);
                pointRows.SetData(rows);
                for (var lane = 0; lane < 8; ++lane) shader.SetInt(ConstantIds[lane], (int)frame->constants[lane]);
                for (var lane = 8; lane < 15; ++lane) shader.SetFloat(ConstantIds[lane], AsFloat(frame->constants[lane]));
                for (var vector = 0; vector < 4; ++vector)
                    shader.SetVector(VectorIds[vector], new Vector4(AsFloat(frame->constants[16 + vector * 4]), AsFloat(frame->constants[17 + vector * 4]),
                        AsFloat(frame->constants[18 + vector * 4]), AsFloat(frame->constants[19 + vector * 4])));
                foreach (var kernel in kernels)
                {
                    shader.SetBuffer(kernel, ParticlesId, particles);
                    shader.SetBuffer(kernel, HistoryId, history);
                    shader.SetBuffer(kernel, MetaId, meta);
                    shader.SetBuffer(kernel, PointsId, pointBuffer);
                    shader.SetBuffer(kernel, SegmentsId, segments);
                    shader.SetBuffer(kernel, CountersId, counters);
                    shader.SetBuffer(kernel, PointRowsId, pointRows);
                    shader.SetBuffer(kernel, DrawnId, particles); // #277: the points show the same particles
                }
                var groups = (int)Math.Max(1u, (frame->constants[0] + 63u) / 64u);
                var dispatches = (NativeTopologyComputeDispatch*)frame->dispatches;
                for (var index = 0u; index < frame->dispatchCount; ++index)
                {
                    var dispatch = dispatches[index];
                    if (dispatch.kernel > 4) return NativeResult.InvalidArgument;
                    shader.SetInt(ConstantIds[1], (int)dispatch.rule);
                    for (var repeat = 0u; repeat < dispatch.repeat; ++repeat) shader.Dispatch(kernels[dispatch.kernel], groups, 1, 1);
                }
                counters.GetData(counterWords, 0, 0, 1);
                var floats = (int)Math.Min((long)counterWords[0] * 12, (long)pointCount * 4);
                if (points.Length < Math.Max(floats, 1))
                {
                    if (pinnedPoints.IsAllocated) pinnedPoints.Free();
                    points = new float[Math.Max(floats, 1)];
                }
                if (floats > 0) pointBuffer.GetData(points, 0, 0, floats);
                if (!pinnedCounters.IsAllocated) pinnedCounters = GCHandle.Alloc(counterWords, GCHandleType.Pinned);
                if (!pinnedPoints.IsAllocated) pinnedPoints = GCHandle.Alloc(points, GCHandleType.Pinned);
                *readback = new NativeTopologyComputeReadback
                {
                    structSize = (uint)sizeof(NativeTopologyComputeReadback), counterCount = 1,
                    counters = pinnedCounters.AddrOfPinnedObject(), points = pinnedPoints.AddrOfPinnedObject(), pointFloats = (ulong)floats
                };
                return NativeResult.Ok;
            }
            finally
            {
                particles.Release();
                pointBuffer.Release();
                segments.Release();
                counters.Release();
                pointRows.Release();
            }
        }

        static float AsFloat(uint bits) => *(float*)&bits;

        public void Dispose()
        {
            history?.Release();
            meta?.Release();
            history = meta = null;
            if (pinnedCounters.IsAllocated) pinnedCounters.Free();
            if (pinnedPoints.IsAllocated) pinnedPoints.Free();
            if (self.IsAllocated) self.Free();
            if (shader) UnityEngine.Object.DestroyImmediate(shader);
        }
    }
}
