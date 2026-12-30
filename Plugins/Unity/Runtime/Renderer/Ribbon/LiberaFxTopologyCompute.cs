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

    /// <summary>Where a Ribbon renderer's particle topology was built (libera_ribbon_adapter_topology_status).</summary>
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    public struct LiberaFxTopologyStatus
    {
        public uint structSize, backend, lastOnCompute, fallback;
        public ulong computeUpdates, cpuUpdates;
    }

    internal static unsafe class NativeTopologyCompute
    {
        internal static string FallbackName(uint fallback) => Marshal.PtrToStringAnsi((IntPtr)LiberaNative.libera_topology_fallback_name(fallback));
    }

    /// <summary>
    /// #88 ComputeOnly in Unity: runs the gpu-topology kernels Core lists for one Ribbon renderer's CPU particle topology
    /// (LiberaGpuTopology.compute) and reads the built points back in the same update. Main thread only.
    /// </summary>
    internal sealed unsafe class LiberaFxTopologyCompute : IDisposable
    {
        static readonly int ParticleLayoutId = Shader.PropertyToID("_ParticleLayout"), ParticlesId = Shader.PropertyToID("_Particles"), HistoryId = Shader.PropertyToID("_History"),
            MetaId = Shader.PropertyToID("_Meta"), PointsId = Shader.PropertyToID("_Points"), SegmentsId = Shader.PropertyToID("_Segments"),
            CountersId = Shader.PropertyToID("_Counters"), PointRowsId = Shader.PropertyToID("_PointRows"), DrawnId = Shader.PropertyToID("_Drawn"),
            PointValuesId = Shader.PropertyToID("_PointValues");
        static readonly int[] ConstantIds = Array.ConvertAll(new[] { "_Capacity", "_Rule", "_TrailPoints", "_PointCapacity",
            "_SegmentCapacity", "_Planes", "_UvMode", "_Reset", "_Time", "_MaxAge", "_MinDistance", "_MaxSegment",
            "_TailWidth", "_TailAlpha", "_WidthScale" }, Shader.PropertyToID);
        static readonly int[] VectorIds = Array.ConvertAll(new[] { "_Uv", "_Tint", "_Center", "_Neighbors" }, Shader.PropertyToID);
        static readonly NativeTopologyComputeRun RunCallback = RunNative;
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

        [AOT.MonoPInvokeCallback(typeof(NativeTopologyComputeRun))]
        static NativeResult RunNative(IntPtr user, NativeTopologyComputeFrame* frame, ref NativeTopologyComputeReadback readback)
        {
            try
            {
                var owner = user == IntPtr.Zero ? null : GCHandle.FromIntPtr(user).Target as LiberaFxTopologyCompute;
                if (owner == null || frame == null) return NativeResult.InvalidArgument;
                fixed (NativeTopologyComputeReadback* place = &readback) return place == null ? NativeResult.InvalidArgument : owner.Execute(frame, place);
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
                frame->particleCount != frame->constants.capacity || (frame->particleCount != 0 && frame->particles == null))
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
            var layout = frame->constants.particleLayout;
            var wordCount = particleCount * LiberaGpuLayout.Rows(layout) * 4;
            if (particleWords.Length < wordCount) particleWords = new uint[wordCount];
            Array.Clear(particleWords, 0, wordCount);
            if (frame->particleCount != 0)
                fixed (uint* words = particleWords)
                    Buffer.MemoryCopy((void*)frame->particles, words, (long)particleWords.Length * 4, (long)frame->particleCount * LiberaGpuLayout.Rows(layout) * LiberaGpuLayout.RowStride);
            var rows = new uint[12];
            fixed (uint* target = rows) Buffer.MemoryCopy(frame->pointRows, target, 48, 48);
            var particles = LiberaGpuLayout.NewParticles(particleCount, layout);
            var pointBuffer = new ComputeBuffer(pointCount, 16);
            var segments = new ComputeBuffer(segmentCount, 4);
            var counters = new ComputeBuffer(counterCount, 4);
            var pointRows = new ComputeBuffer(3, 16);
            var pointValues = new ComputeBuffer(1, 4); // #225: a CPU topology has no value rows, but every buffer of a kernel must be set
            try
            {
                particles.SetData(particleWords, 0, 0, wordCount);
                counters.SetData(new uint[counterCount]);
                pointRows.SetData(rows);
                pointValues.SetData(new uint[1]);
                var constants = (uint*)&frame->constants; // in the shader's order
                for (var lane = 0; lane < 8; ++lane) shader.SetInt(ConstantIds[lane], (int)constants[lane]);
                for (var lane = 8; lane < 15; ++lane) shader.SetFloat(ConstantIds[lane], AsFloat(constants[lane]));
                shader.SetInt(ParticleLayoutId, (int)layout);
                for (var vector = 0; vector < 4; ++vector)
                    shader.SetVector(VectorIds[vector], new Vector4(AsFloat(constants[16 + vector * 4]), AsFloat(constants[17 + vector * 4]),
                        AsFloat(constants[18 + vector * 4]), AsFloat(constants[19 + vector * 4])));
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
                    shader.SetBuffer(kernel, PointValuesId, pointValues);
                }
                var groups = (int)Math.Max(1u, (frame->constants.capacity + 63u) / 64u);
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
                    counters = (uint*)pinnedCounters.AddrOfPinnedObject(), points = (float*)pinnedPoints.AddrOfPinnedObject(), pointFloats = (ulong)floats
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
                pointValues.Release();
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
