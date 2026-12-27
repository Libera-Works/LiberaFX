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
        readonly bool varies;

        /// <param name="varies">The number of particles changes from frame to frame (CPU particles): there is some room from the start.</param>
        internal LiberaGpuKeptBuffers(bool varies = false) => this.varies = varies;

        // The results of the last LiberaGpuWork.Run that this renderer asked for something in; null: not asked for, or the run failed.
        /// <summary>(key, slot) for each rank, or null when nothing was sorted.</summary>
        internal ComputeBuffer Order { get; set; }
        /// <summary>The rows that the Render Graph wrote, or null: a graph was not asked for.</summary>
        internal ComputeBuffer Rows { get; set; }
        /// <summary>Sprites: four float4 (channels 4 to 19), and the drawn slot, of each instance.</summary>
        internal ComputeBuffer Channels { get; set; }
        internal ComputeBuffer DrawnSlots { get; set; }
        /// <summary>The material parameters: the draw's blocks, a float4 each, of every instance.</summary>
        internal ComputeBuffer Parameters { get; set; }
        // While work is asked for: its number, and the numbers of its Render Graph and its sort.
        internal uint owner, graph, sort;

        internal void ForgetResults() => Rows = Order = Channels = DrawnSlots = Parameters = null;

        internal ComputeBuffer Get(in NativeGpuWorkResource wanted)
        {
            var at = 0;
            while (at < kept.Length && (kept[at].module != wanted.module || kept[at].slot != wanted.slot)) ++at;
            var count = Math.Max(1, checked((int)wanted.count));
            if (at == kept.Length)
            {
                if (varies) count = Mathf.NextPowerOfTwo(Math.Max(64, count));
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
            ForgetResults();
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
        static NativeGpuWorkGraph[] graphs = new NativeGpuWorkGraph[16];
        static NativeGpuWorkSort[] sorts = new NativeGpuWorkSort[16];
        static NativeGpuWorkInstances[] instances = new NativeGpuWorkInstances[16];
        static NativeGpuWorkParameters[] parameters = new NativeGpuWorkParameters[16];
        static NativeMaterialParameterBlock[] blocks = new NativeMaterialParameterBlock[64]; // of all parameters, one after the other
        static LiberaGpuKeptBuffers[] owners = new LiberaGpuKeptBuffers[16];
        static ComputeBuffer[] given = new ComputeBuffer[64], buffers = new ComputeBuffer[64];
        static uint[] values;
        static int graphCount, sortCount, instancesCount, parametersCount, blockCount, ownerCount, givenCount;
        static ulong maker;

        /// <summary>Tests: lists run and their dispatches since the start.</summary>
        internal static ulong Lists { get; private set; }
        internal static ulong Dispatches { get; private set; }

        // The number of a renderer in the next Run.
        static uint Owner(LiberaGpuKeptBuffers kept)
        {
            if (kept.owner < ownerCount && owners[kept.owner] == kept) return kept.owner;
            if (ownerCount == owners.Length) Array.Resize(ref owners, ownerCount * 2);
            owners[ownerCount] = kept;
            kept.ForgetResults();
            kept.graph = kept.sort = NativeGpuWork.Unbound;
            return kept.owner = (uint)ownerCount++;
        }

        internal static uint Give(ComputeBuffer buffer)
        {
            if (givenCount == given.Length) Array.Resize(ref given, givenCount * 2);
            given[givenCount] = buffer;
            return (uint)givenCount++;
        }

        /// <summary>
        /// Asks for the Render Graph of a renderer in the next Run, first: its sort, instances and parameters read the rows. The caller fills the
        /// rest of the record. kept.Rows has the result afterwards.
        /// </summary>
        internal static ref NativeGpuWorkGraph AddGraph(LiberaGpuKeptBuffers kept, ComputeBuffer particles, ComputeBuffer program, ComputeBuffer customData)
        {
            if (graphCount == graphs.Length) Array.Resize(ref graphs, graphCount * 2);
            var owner = Owner(kept);
            if (kept.graph != NativeGpuWork.Unbound) throw new InvalidOperationException("A renderer asks for a second Render Graph in one GPU work list.");
            ref var graph = ref graphs[graphCount];
            graph = new NativeGpuWorkGraph
            {
                structSize = (uint)sizeof(NativeGpuWorkGraph), owner = owner, particles = Give(particles), program = Give(program), customData = Give(customData),
                segments = NativeGpuWork.Unbound, segmentOf = NativeGpuWork.Unbound
            };
            kept.graph = (uint)graphCount++;
            return ref graph;
        }

        // The rows of the graph that a renderer asked for before.
        static uint RowsOf(LiberaGpuKeptBuffers kept)
        {
            if (kept.owner >= ownerCount || owners[kept.owner] != kept || kept.graph == NativeGpuWork.Unbound)
                throw new InvalidOperationException("A renderer asks for GPU work without its Render Graph.");
            return NativeGpuWork.RowsOf | kept.graph;
        }

        /// <summary>
        /// Asks for a sort in the next Run, one for each renderer: its instances and parameters follow it. The caller fills the rest of the
        /// record. kept.Order has the result afterwards. rows: a test's own, in place of those of the Render Graph.
        /// </summary>
        internal static ref NativeGpuWorkSort AddSort(LiberaGpuKeptBuffers kept, ComputeBuffer particles, ComputeBuffer rows = null)
        {
            if (sortCount == sorts.Length) Array.Resize(ref sorts, sortCount * 2);
            var owner = Owner(kept);
            if (kept.sort != NativeGpuWork.Unbound) throw new InvalidOperationException("A renderer asks for a second sort in one GPU work list.");
            ref var sort = ref sorts[sortCount];
            sort = new NativeGpuWorkSort { structSize = (uint)sizeof(NativeGpuWorkSort), owner = owner, particles = Give(particles), outputs = rows != null ? Give(rows) : RowsOf(kept) };
            kept.sort = (uint)sortCount++;
            return ref sort;
        }

        /// <summary>
        /// Asks for the instances of a sprite or model in the order of the sort that kept asked for before, written into rows. The caller
        /// fills the rest of the record. kept.Channels and kept.DrawnSlots have a sprite's results afterwards.
        /// </summary>
        internal static ref NativeGpuWorkInstances AddInstances(LiberaGpuKeptBuffers kept, ComputeBuffer particles, ComputeBuffer rows)
        {
            if (instancesCount == instances.Length) Array.Resize(ref instances, instancesCount * 2);
            ref var item = ref instances[instancesCount];
            item = new NativeGpuWorkInstances
            {
                structSize = (uint)sizeof(NativeGpuWorkInstances), owner = Owner(kept), sort = kept.sort, particles = Give(particles),
                outputs = RowsOf(kept), instances = Give(rows), timeline = NativeGpuWork.Unbound, groups = NativeGpuWork.Unbound, parts = 1
            };
            ++instancesCount;
            return ref item;
        }

        /// <summary>Asks for the material parameters of the instances of the same draw. kept.Parameters has the result afterwards.</summary>
        internal static ref NativeMaterialParameterPass AddParameters(LiberaGpuKeptBuffers kept, NativeMaterialParameterBlock[] from)
        {
            if (parametersCount == parameters.Length) Array.Resize(ref parameters, parametersCount * 2);
            while (blockCount + from.Length > blocks.Length) Array.Resize(ref blocks, blocks.Length * 2);
            Array.Copy(from, 0, blocks, blockCount, from.Length);
            blockCount += from.Length;
            ref var item = ref parameters[parametersCount];
            item = new NativeGpuWorkParameters
            {
                structSize = (uint)sizeof(NativeGpuWorkParameters), owner = Owner(kept), sort = kept.sort, outputs = RowsOf(kept),
                groups = NativeGpuWork.Unbound, blockCount = (uint)from.Length
            };
            item.pass.structSize = (uint)sizeof(NativeMaterialParameterPass);
            ++parametersCount;
            return ref item.pass;
        }

        /// <summary>Forgets what was asked for and has not run.</summary>
        internal static void Clear()
        {
            Array.Clear(owners, 0, ownerCount);
            Array.Clear(given, 0, givenCount);
            graphCount = sortCount = instancesCount = parametersCount = blockCount = ownerCount = givenCount = 0;
        }

        internal static void Run()
        {
            if (graphCount + sortCount + instancesCount + parametersCount == 0) return;
            try
            {
                if (maker == 0)
                {
                    NativeGpuWork.ValidateLayout();
                    Require(NativeGpuWork.libera_gpu_work_create(out maker));
                    Application.quitting += Release;
#if UNITY_EDITOR
                    UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += Release;
                    UnityEditor.EditorApplication.quitting += Release;
#endif
                }
                fixed (NativeGpuWorkGraph* firstGraph = graphs)
                fixed (NativeGpuWorkSort* firstSort = sorts)
                fixed (NativeGpuWorkInstances* firstInstances = instances)
                fixed (NativeGpuWorkParameters* firstParameters = parameters)
                fixed (NativeMaterialParameterBlock* block = blocks)
                {
                    var next = block;
                    for (var index = 0; index < parametersCount; ++index)
                    {
                        firstParameters[index].blocks = next;
                        next += firstParameters[index].blockCount;
                    }
                    var inputs = new NativeGpuWorkInputs
                    {
                        structSize = (uint)sizeof(NativeGpuWorkInputs), sortCount = (uint)sortCount, sorts = firstSort,
                        instancesCount = (uint)instancesCount, instances = firstInstances, parametersCount = (uint)parametersCount, parameters = firstParameters,
                        graphCount = (uint)graphCount, graphs = firstGraph
                    };
                    var list = new NativeGpuWorkList { structSize = (uint)sizeof(NativeGpuWorkList) };
                    Require(NativeGpuWork.libera_gpu_work_make(maker, &inputs, &list));
                    Record(list);
                    for (var index = 0; index < graphCount; ++index) owners[firstGraph[index].owner].Rows = Result(firstGraph[index].rows);
                    for (var index = 0; index < sortCount; ++index) owners[firstSort[index].owner].Order = Result(firstSort[index].order);
                    for (var index = 0; index < instancesCount; ++index)
                    {
                        if (firstInstances[index].model != 0) continue;
                        var owner = owners[firstInstances[index].owner];
                        owner.Channels = Result(firstInstances[index].channels);
                        owner.DrawnSlots = Result(firstInstances[index].drawnSlots);
                    }
                    for (var index = 0; index < parametersCount; ++index)
                        owners[firstParameters[index].owner].Parameters = Result(firstParameters[index].channels);
                }
            }
            finally
            {
                Array.Clear(buffers, 0, buffers.Length);
                Clear();
            }
        }

        // The native library outlives the scripts of the editor: without this each reload would leave a maker in it.
        static void Release()
        {
            Application.quitting -= Release;
#if UNITY_EDITOR
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload -= Release;
            UnityEditor.EditorApplication.quitting -= Release;
#endif
            if (maker != 0) NativeGpuWork.libera_gpu_work_release(maker);
            maker = 0;
        }

        static ComputeBuffer Result(uint resource) => resource == NativeGpuWork.Unbound ? null : buffers[resource];

        static void Require(NativeResult result)
        {
            if (result != NativeResult.Ok) throw new InvalidOperationException("The GPU work of a frame failed: " + result);
        }

        static void Record(in NativeGpuWorkList list)
        {
            // All of it is checked before any of it runs.
            if (list.repeatCount != 0 || list.readbackCount != 0) throw new NotSupportedException("This executor has no repeats and no read-backs.");
            for (var index = 0; index < list.resourceCount; ++index)
                if (list.resources[index].kind != 0 || list.resources[index].clear != 0) // a clear by upload would cost a frame too much
                    throw new NotSupportedException("A GPU work list has a resource, or a clear, that this executor does not know.");
            if (list.dispatchCount == 0) return;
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

        static void Upload(ComputeBuffer buffer, byte* data, int words)
        {
            LiberaFxReusedArrays.Grow(ref values, words);
            for (var word = 0; word < words; ++word) values[word] = ((uint*)data)[word];
            buffer.SetData(values, 0, 0, words);
        }
    }
}
