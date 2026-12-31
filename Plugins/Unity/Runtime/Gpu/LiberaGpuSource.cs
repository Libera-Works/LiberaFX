using System;
using System.Collections.Generic;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// The copies on their way from the graphics card to Core (liberafx/Readbacks.h): Core names each with a tag, and the bytes go back with it.
    /// All of Unity's lists run in one place for the effects of all worlds, so every tag is one of world 0. Main thread.
    /// </summary>
    internal static unsafe class LiberaGpuCopies
    {
        // Kept with its delegate: a new one for each copy would be garbage.
        sealed class Copy
        {
            internal uint tag;
            internal readonly Action<AsyncGPUReadbackRequest> arrived;
            internal Copy() => arrived = Arrived;

            void Arrived(AsyncGPUReadbackRequest request)
            {
                var asked = tag;
                free.Push(this);
                if (request.hasError || LoseNext > 0)
                {
                    if (LoseNext > 0) --LoseNext;
                    Lost(asked);
                    return;
                }
                var data = request.GetData<byte>();
                LiberaNative.libera_effect_world_give(0, asked, (IntPtr)data.GetUnsafeReadOnlyPtr(), (ulong)data.Length);
            }
        }

        static readonly Stack<Copy> free = new Stack<Copy>();

        /// <summary>Tests: how many of the next read-backs fail.</summary>
        internal static int LoseNext { get; set; }

        /// <summary>No bytes come for this tag. That nobody waits for one any more is no error.</summary>
        internal static void Lost(uint tag) => LiberaNative.libera_effect_world_give(0, tag, IntPtr.Zero, 0);

        /// <summary>Copies the first bytes of a buffer as it is now; 0: all of it.</summary>
        internal static void Ask(ComputeBuffer compute, GraphicsBuffer graphics, uint bytes, uint tag)
        {
            if (!SystemInfo.supportsAsyncGPUReadback)
            {
                Lost(tag);
                return;
            }
            var copy = free.Count != 0 ? free.Pop() : new Copy();
            copy.tag = tag;
            if (graphics != null) AsyncGPUReadback.Request(graphics, bytes != 0 ? (int)bytes : graphics.count * graphics.stride, 0, copy.arrived);
            else AsyncGPUReadback.Request(compute, bytes != 0 ? (int)bytes : compute.count * compute.stride, 0, copy.arrived);
        }
    }

    /// <summary>The scope that a source plays in. container null: the effect itself. host null: a check without one, which has no sources.</summary>
    internal readonly struct LiberaGpuSourceScope
    {
        internal readonly NativeInstance.NativeSpawnableHostBase host;
        internal readonly byte[] container;
        internal readonly ulong instance;

        internal LiberaGpuSourceScope(NativeInstance.NativeSpawnableHostBase host, byte[] container, ulong instance)
        {
            this.host = host;
            this.container = container;
            this.instance = instance;
        }
    }

    /// <summary>
    /// What the CPU reads of a GPU particle system or a fluid. Core has all of it (LbGpuSource.h): when it is wanted, what is on its way, and what
    /// came back. The owner of the system places it, gives it to the lists of its steps and lets go of it.
    /// </summary>
    internal sealed unsafe class LiberaGpuSource : IDisposable
    {
        internal readonly uint kind;
        // The table that a list makes for it: each source has one of its own.
        internal readonly LiberaGpuKeptBuffers work = new LiberaGpuKeptBuffers();

        internal IntPtr Handle { get; private set; }

        LiberaGpuSource(IntPtr handle, uint kind)
        {
            Handle = handle;
            this.kind = kind;
        }

        /// <summary>Of an entry of the payload; null without a host. kind, owner: LIBERA_GPU_SOURCE_*.</summary>
        internal static LiberaGpuSource Of(in LiberaGpuSourceScope scope, NativeGpuPayload payload, uint owner, uint index, uint kind, uint entry = 0)
        {
            if (scope.host == null) return null;
            // A Point Set has readers on the GPU too.
            if (kind != LiberaNative.LIBERA_GPU_SOURCE_POINT_SET && !SystemInfo.supportsAsyncGPUReadback)
                throw new InvalidOperationException("The sources of World Fields on the GPU need AsyncGPUReadback.");
            var input = new NativeGpuSourceInput
            {
                structSize = (uint)sizeof(NativeGpuSourceInput), kind = kind, payload = payload.Handle, owner = owner, index = index, entry = entry,
                instanceId = scope.container == null ? 0ul : scope.instance
            };
            for (var at = 0; scope.container != null && at < 16; ++at) input.containerId[at] = scope.container[at];
            NativeDescriptions.Require(LiberaNative.libera_gpu_source_create(0, scope.host.RuntimeHandle, &input, out var handle), "libera_gpu_source_create");
            return new LiberaGpuSource(handle, kind);
        }

        /// <summary>Simulation or domain space to effect world, before the host publishes.</summary>
        internal void Place(in Matrix4x4 toEffect)
        {
            var rows = stackalloc double[16];
            for (var lane = 0; lane < 16; ++lane) rows[lane] = toEffect[lane / 4, lane % 4];
            NativeDescriptions.Require(LiberaNative.libera_gpu_source_place(Handle, rows), "libera_gpu_source_place");
        }

        internal NativeGpuSourceState State
        {
            get
            {
                var state = new NativeGpuSourceState { structSize = (uint)sizeof(NativeGpuSourceState) };
                if (Handle != IntPtr.Zero) NativeDescriptions.Require(LiberaNative.libera_gpu_source_state(Handle, ref state), "libera_gpu_source_state");
                return state;
            }
        }

        /// <summary>Whether a read-back was lost since the last call: a Flow Map, which stands still, is then made again.</summary>
        internal bool TakeLost() => LiberaNative.libera_gpu_source_take_lost(Handle, out var lost) == NativeResult.Ok && lost != 0;

        public void Dispose()
        {
            LiberaNative.libera_gpu_source_release(Handle);
            Handle = IntPtr.Zero;
            work.Dispose();
        }
    }

    /// <summary>The rows of a GPU Decal or Light Renderer, which become objects of the scene two or three frames later. Core keeps the read-backs
    /// (LbReadbacks.h); stamp comes back with the rows.</summary>
    internal sealed unsafe class LiberaGpuRowsReadback : IDisposable
    {
        IntPtr handle;
        internal readonly double[] stamp = new double[16];
        internal float[] rows = Array.Empty<float>();
        readonly int count;

        internal LiberaGpuRowsReadback(int floats)
        {
            count = floats;
            NativeDescriptions.Require(LiberaNative.libera_readback_create(0, (ulong)floats * 4, out handle), "libera_readback_create");
        }

        /// <summary>Whether rows can be copied in this step. Then Copy or LiberaGpuCopies.Lost takes the tag.</summary>
        internal bool Ask(double* with, out uint tag)
        {
            tag = 0;
            if (!SystemInfo.supportsAsyncGPUReadback) return false;
            NativeDescriptions.Require(LiberaNative.libera_readback_ask(handle, 1, with, out tag), "libera_readback_ask");
            return tag != 0;
        }

        internal void Copy(ComputeBuffer from, uint tag) => LiberaGpuCopies.Ask(from, null, (uint)count * 4, tag);

        /// <summary>The newest rows in `rows`, once.</summary>
        internal bool Consume()
        {
            if (rows.Length != count) rows = new float[count];
            fixed (float* to = rows)
            fixed (double* with = stamp)
            {
                NativeDescriptions.Require(LiberaNative.libera_readback_consume(handle, (IntPtr)to, (ulong)count * 4, with, out _, out var fresh), "libera_readback_consume");
                return fresh != 0;
            }
        }

        public void Dispose()
        {
            LiberaNative.libera_readback_release(handle);
            handle = IntPtr.Zero;
        }
    }
}
