using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// The buffers that lists make for one renderer. They are kept from list to list and grow: a new ComputeBuffer for each frame would cost
    /// more than the work itself.
    /// </summary>
    internal sealed class LiberaGpuKeptBuffers : IDisposable
    {
        struct Kept
        {
            internal uint module, slot;
            internal ComputeBuffer buffer;
        }

        Kept[] kept = Array.Empty<Kept>();
        /// <summary>After LiberaGpuWork.Run: (key, slot) for each rank, or null when nothing was sorted.</summary>
        internal ComputeBuffer Order { get; set; }

        internal ComputeBuffer Get(in NativeGpuWorkResource wanted)
        {
            var at = 0;
            while (at < kept.Length && (kept[at].module != wanted.module || kept[at].slot != wanted.slot)) ++at;
            var count = Math.Max(1, checked((int)wanted.count));
            if (at == kept.Length)
            {
                Array.Resize(ref kept, at + 1);
                kept[at] = new Kept { module = wanted.module, slot = wanted.slot, buffer = new ComputeBuffer(count, (int)wanted.stride) };
            }
            else if (kept[at].buffer.count < count || kept[at].buffer.stride != wanted.stride)
            {
                kept[at].buffer.Release();
                kept[at].buffer = new ComputeBuffer(Mathf.NextPowerOfTwo(count), (int)wanted.stride);
            }
            return kept[at].buffer;
        }

        public void Dispose()
        {
            foreach (var item in kept) item.buffer.Release();
            kept = Array.Empty<Kept>();
            Order = null;
        }
    }

    /// <summary>
    /// The one executor of Core's GPU work lists (#574, liberafx/GpuWork.h, docs/design/shared-plugin-code.md). The renderers of a camera ask
    /// for their work, then Run gets one list for all of them and dispatches it at once. It knows no feature. The same in the built-in
    /// pipeline and in URP: it runs in the callback before a camera draws. No CommandBuffer: a sort has tens of small dispatches, and each
    /// would be recorded and then played back in the same call. Main thread.
    /// </summary>
    internal static unsafe class LiberaGpuWork
    {
        static NativeGpuWorkSort[] sorts = new NativeGpuWorkSort[16];
        static LiberaGpuKeptBuffers[] owners = new LiberaGpuKeptBuffers[16];
        static ComputeBuffer[] given = new ComputeBuffer[32], buffers = new ComputeBuffer[32];
        static uint[] values;
        static int sortCount;
        static ulong maker;

        /// <summary>Tests: lists run and their dispatches since the start.</summary>
        internal static ulong Lists { get; private set; }
        internal static ulong Dispatches { get; private set; }

        /// <summary>Asks for a sort in the next Run. The caller fills the rest of the record. kept.Order has the result afterwards.</summary>
        internal static ref NativeGpuWorkSort AddSort(LiberaGpuKeptBuffers kept, ComputeBuffer particles, ComputeBuffer outputs)
        {
            if (sortCount == sorts.Length)
            {
                Array.Resize(ref sorts, sortCount * 2);
                Array.Resize(ref owners, sortCount * 2);
                Array.Resize(ref given, sortCount * 4);
            }
            owners[sortCount] = kept;
            given[sortCount * 2] = particles;
            given[sortCount * 2 + 1] = outputs;
            ref var sort = ref sorts[sortCount];
            sort = new NativeGpuWorkSort
            {
                structSize = (uint)sizeof(NativeGpuWorkSort), owner = (uint)sortCount, particles = (uint)sortCount * 2, outputs = (uint)sortCount * 2 + 1
            };
            ++sortCount;
            return ref sort;
        }

        /// <summary>Forgets what was asked for and has not run.</summary>
        internal static void Clear()
        {
            Array.Clear(owners, 0, sortCount);
            Array.Clear(given, 0, sortCount * 2);
            sortCount = 0;
        }

        internal static void Run()
        {
            if (sortCount == 0) return;
            try
            {
                if (maker == 0)
                {
                    NativeGpuWork.ValidateLayout();
                    Require(NativeGpuWork.libera_gpu_work_create(out maker));
                }
                fixed (NativeGpuWorkSort* first = sorts)
                {
                    var inputs = new NativeGpuWorkInputs { structSize = (uint)sizeof(NativeGpuWorkInputs), sortCount = (uint)sortCount, sorts = first };
                    var list = new NativeGpuWorkList { structSize = (uint)sizeof(NativeGpuWorkList) };
                    Require(NativeGpuWork.libera_gpu_work_make(maker, &inputs, &list));
                    Record(list);
                    for (var index = 0; index < sortCount; ++index)
                        owners[index].Order = first[index].order == NativeGpuWork.Unbound ? null : buffers[first[index].order];
                }
            }
            finally
            {
                Array.Clear(buffers, 0, buffers.Length);
                Clear();
            }
        }

        static void Require(NativeResult result)
        {
            if (result != NativeResult.Ok) throw new InvalidOperationException("The GPU work of a frame failed: " + result);
        }

        static void Record(in NativeGpuWorkList list)
        {
            if (list.dispatchCount == 0) return;
            // All of it is checked before any of it runs.
            for (var index = 0; index < list.resourceCount; ++index)
                if (list.resources[index].kind != 0) throw new NotSupportedException("A GPU work list has a resource that this executor does not know.");
            for (var index = 0; index < list.dispatchCount; ++index)
            {
                ref var dispatch = ref list.dispatches[index];
                var module = LiberaGpuModules.All[dispatch.module];
                if (dispatch.constantsSize != module.constantsSize) throw new InvalidOperationException("A GPU work list does not fit this version of the package's shaders.");
                if (dispatch.indirect != NativeGpuWork.Unbound) throw new NotSupportedException("This executor has no indirect dispatch.");
            }
            if (buffers.Length < list.resourceCount) buffers = new ComputeBuffer[Mathf.NextPowerOfTwo((int)list.resourceCount)];
            for (var index = 0; index < list.resourceCount; ++index)
            {
                ref var resource = ref list.resources[index];
                var own = resource.external == NativeGpuWork.Unbound;
                buffers[index] = own ? owners[resource.owner].Get(resource) : given[resource.external];
                if (own && resource.dataSize != 0) Upload(buffers[index], list.data + resource.dataOffset, (int)resource.dataSize / 4);
                else if (own && resource.clear != 0) Upload(buffers[index], null, (int)(resource.stride * resource.count) / 4);
            }
            foreach (var module in LiberaGpuModules.All)
            {
                module.fresh = true;
                Array.Fill(module.bound, -1);
            }
            for (var index = 0; index < list.dispatchCount; ++index)
            {
                ref var dispatch = ref list.dispatches[index];
                var module = LiberaGpuModules.All[dispatch.module];
                if (module.fresh) module.Load();
                var shader = module.shader;
                var kernel = module.kernels[dispatch.kernel];
                if (module.bound[dispatch.kernel] != (int)dispatch.bindings)
                {
                    module.bound[dispatch.kernel] = (int)dispatch.bindings;
                    for (var slot = 0; slot < module.slots.Length; ++slot)
                    {
                        var resource = list.bindings[dispatch.bindings + slot];
                        if (resource != NativeGpuWork.Unbound) shader.SetBuffer(kernel, module.slots[slot], buffers[resource]);
                    }
                }
                SetConstants(shader, module, (uint*)(list.data + dispatch.constants));
                shader.Dispatch(kernel, (int)dispatch.groupsX, (int)dispatch.groupsY, (int)dispatch.groupsZ);
            }
            ++Lists;
            Dispatches += list.dispatchCount;
        }

        // Only what differs from the dispatch before: the steps of a sort change one of six.
        static void SetConstants(ComputeShader shader, LiberaGpuModule module, uint* values)
        {
            foreach (var constant in module.constants)
            {
                var first = constant.offset / 4;
                var same = !module.fresh;
                for (var word = 0; same && word < constant.words; ++word) same = module.last[first + word] == values[first + word];
                if (same) continue;
                for (var word = 0; word < constant.words; ++word) module.last[first + word] = values[first + word];
                var floats = (float*)(values + first);
                if (constant.vectors != null)
                {
                    for (var row = 0; row < constant.vectors.Length; ++row) constant.vectors[row] = ((Vector4*)floats)[row];
                    if (constant.isArray) shader.SetVectorArray(constant.id, constant.vectors);
                    else shader.SetVector(constant.id, constant.vectors[0]);
                }
                else if (constant.ints != null)
                {
                    for (var word = 0; word < constant.words; ++word) constant.ints[word] = (int)values[first + word];
                    shader.SetInts(constant.id, constant.ints);
                }
                else if (constant.isFloat) shader.SetFloat(constant.id, *floats);
                else shader.SetInt(constant.id, (int)values[first]);
            }
            module.fresh = false;
        }

        // No data: zeros.
        static void Upload(ComputeBuffer buffer, byte* data, int words)
        {
            LiberaFxReusedArrays.Grow(ref values, words);
            for (var word = 0; word < words; ++word) values[word] = data == null ? 0 : ((uint*)data)[word];
            buffer.SetData(values, 0, 0, words);
        }
    }
}
