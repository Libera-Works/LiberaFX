using System;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Rendering;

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
        /// <summary>Metaballs and the surfaces of ribbons: 64 bytes a vertex, and four words with the number of vertices first.</summary>
        internal ComputeBuffer Vertices { get; set; }
        internal ComputeBuffer DrawArgs { get; set; }
        /// <summary>What AddBox or AddReach measured, or the grid of AddGather, to read back.</summary>
        internal ComputeBuffer Words { get; set; }
        // While work is asked for: its number, and the numbers of its Render Graph and its sort.
        internal uint owner, graph, sort;

        /// <summary>Who takes a read-back of a list, by its tag: called when the copy is asked for. Null: this renderer asks for none.</summary>
        internal Func<uint, Action<AsyncGPUReadbackRequest>> readBack;

        internal void ForgetResults() => Rows = Order = Channels = DrawnSlots = Parameters = Vertices = DrawArgs = Words = null;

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
        static NativeGpuWorkBlend[] blends = new NativeGpuWorkBlend[4];
        static NativeGpuWorkMetaballs[] metaballs = new NativeGpuWorkMetaballs[4];
        static NativeGpuWorkBox[] boxes = new NativeGpuWorkBox[4];
        static NativeGpuWorkReach[] reaches = new NativeGpuWorkReach[4];
        static NativeGpuWorkPointSet[] pointSets = new NativeGpuWorkPointSet[4];
        static NativeGpuWorkInstall[] installs = new NativeGpuWorkInstall[4];
        static NativeGpuWorkConstraint[] constraints = new NativeGpuWorkConstraint[4];
        static NativeGpuWorkLinks[] links = new NativeGpuWorkLinks[4]; // of all constraints, one after the other
        static NativeGpuWorkFieldReduce[] reduces = new NativeGpuWorkFieldReduce[4];
        static NativeGpuWorkFieldGather[] gathers = new NativeGpuWorkFieldGather[4];
        static NativeGpuWorkTopology[] topologies = new NativeGpuWorkTopology[4];
        static Vector4[] topologyInputs = new Vector4[32]; // of all custom topologies, one after the other
        static uint[] topologyPointValues = new uint[32]; // #225, in the same way
        static NativeGpuWorkTopologyFrame[] topologyFrames = new NativeGpuWorkTopologyFrame[1];
        static NativeGpuWorkTopologyRender[] topologyRenders = new NativeGpuWorkTopologyRender[4];
        static NativeGpuWorkTopologySurface[] topologySurfaces = new NativeGpuWorkTopologySurface[4];
        static NativeGpuWorkEventsClear[] eventsClears = new NativeGpuWorkEventsClear[4];
        static NativeGpuWorkStep[] steps = new NativeGpuWorkStep[4];
        static NativeGpuWorkStepBatch[] stepBatches = new NativeGpuWorkStepBatch[4];
        static NativeGpuWorkFluid3D[] fluid3Ds = new NativeGpuWorkFluid3D[2];
        static NativeGpuWorkFluid2D[] fluid2Ds = new NativeGpuWorkFluid2D[2];
        static NativeGpuWorkLights[] lights = new NativeGpuWorkLights[1];
        static NativeGpuWorkLightCard[] lightCards = new NativeGpuWorkLightCard[4]; // of all cameras, one after the other
        static NativeGpuWorkFluid3DLight[] fluid3DLights = new NativeGpuWorkFluid3DLight[1];
        static NativeGpuWorkProcedural[] procedurals = new NativeGpuWorkProcedural[1];
        // Of all batches, one after the other: their members, and what each of these does.
        static NativeGpuWorkStepMember[] stepMembers = new NativeGpuWorkStepMember[32];
        static NativeGpuWorkStepValues[] stepValues = new NativeGpuWorkStepValues[32];
        static Vector4[] stepMappings = new Vector4[32 * LiberaGpuParticleRuntime.FieldMappingRowCount];
        static ComputeShader simulation; // that runs the steps of this list
        static readonly uint[] zeros = new uint[64];
        static NativeMaterialParameterBlock[] blocks = new NativeMaterialParameterBlock[64]; // of all parameters, one after the other
        static LiberaGpuKeptBuffers[] owners = new LiberaGpuKeptBuffers[16];
        // What a list may be given. Unity has two classes for a buffer; one of the three is set.
        struct AnyBuffer
        {
            internal ComputeBuffer compute;
            internal GraphicsBuffer graphics;
            internal Texture texture;

            internal void Set(ComputeShader shader, int kernel, int name)
            {
                if (graphics != null) shader.SetBuffer(kernel, name, graphics);
                else if (texture is not null) shader.SetTexture(kernel, name, texture);
                else shader.SetBuffer(kernel, name, compute);
            }
        }
        static AnyBuffer[] given = new AnyBuffer[64], buffers = new AnyBuffer[64];
        static uint[] values;
        static int graphCount, sortCount, instancesCount, parametersCount, blockCount, ownerCount, givenCount, blendCount, metaballsCount, boxCount,
            reachCount, pointSetCount, installCount, constraintCount, linkCount, reduceCount, gatherCount,
            topologyCount, topologyInputCount, topologyPointValueCount, topologyRenderCount, topologySurfaceCount, eventsClearCount, stepCount, stepBatchCount, stepMemberCount,
            fluid3DCount, fluid2DCount, lightsCount, lightCardCount, topologyFrameCount, fluid3DLightCount, proceduralCount;
        static ulong maker;

        /// <summary>Tests: lists run and their dispatches since the start.</summary>
        internal static ulong Lists { get; private set; }
        internal static ulong Dispatches { get; private set; }
        /// <summary>Tests: the shaders that a list had to load itself. Who asks for work loads them when it is made: a load can compile, or fail.</summary>
        internal static string LateLoads { get; private set; } = "";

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

        internal static uint Give(ComputeBuffer buffer) => Give(new AnyBuffer { compute = buffer });
        internal static uint Give(GraphicsBuffer buffer) => Give(new AnyBuffer { graphics = buffer });
        internal static uint Give(Texture texture) => Give(new AnyBuffer { texture = texture });

        static uint Give(AnyBuffer buffer)
        {
            if (givenCount == given.Length) Array.Resize(ref given, givenCount * 2);
            given[givenCount] = buffer;
            return (uint)givenCount++;
        }

        /// <summary>
        /// Asks for the Render Graph of a renderer in the next Run, first: its sort, instances and parameters read the rows. The caller fills the
        /// rest of the record. kept.Rows has the result afterwards.
        /// </summary>
        internal static ref NativeGpuWorkGraph AddGraph(LiberaGpuKeptBuffers kept, ComputeBuffer particles, ComputeBuffer program)
        {
            if (graphCount == graphs.Length) Array.Resize(ref graphs, graphCount * 2);
            var owner = Owner(kept);
            if (kept.graph != NativeGpuWork.Unbound) throw new InvalidOperationException("A renderer asks for a second Render Graph in one GPU work list.");
            ref var graph = ref graphs[graphCount];
            graph = new NativeGpuWorkGraph
            {
                structSize = (uint)sizeof(NativeGpuWorkGraph), owner = owner, particles = Give(particles), program = Give(program),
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

        static ref T Next<T>(ref T[] items, ref int count)
        {
            if (count == items.Length) Array.Resize(ref items, count * 2);
            return ref items[count++];
        }

        /// <summary>Asks for the first capacity particles from particleBase on, between previous (alpha 0) and now (alpha 1), in drawn.</summary>
        internal static void AddBlend(LiberaGpuKeptBuffers kept, ComputeBuffer particles, uint particleLayout, int particleBase, ComputeBuffer previous, ComputeBuffer drawn,
            int capacity, float alpha)
        {
            Next(ref blends, ref blendCount) = new NativeGpuWorkBlend
            {
                structSize = (uint)sizeof(NativeGpuWorkBlend), owner = Owner(kept), particles = Give(particles), previous = Give(previous), drawn = Give(drawn),
                capacity = (uint)capacity, particleBase = (uint)particleBase, alpha = alpha, particleLayout = particleLayout
            };
        }

        /// <summary>Asks for the fused surface of particles. The caller fills the rest of the record. kept.Vertices and kept.DrawArgs have the
        /// result afterwards.</summary>
        internal static ref NativeGpuWorkMetaballs AddMetaballs(LiberaGpuKeptBuffers kept, ComputeBuffer particles, ComputeBuffer rows, ComputeBuffer triangleTable)
        {
            ref var item = ref Next(ref metaballs, ref metaballsCount);
            item = new NativeGpuWorkMetaballs
            {
                structSize = (uint)sizeof(NativeGpuWorkMetaballs), owner = Owner(kept), particles = Give(particles), outputs = Give(rows),
                triangleTable = Give(triangleTable)
            };
            return ref item;
        }

        /// <summary>Asks for the box that count instances of a mesh really cover. kept.Words has the result afterwards.</summary>
        internal static void AddBox(LiberaGpuKeptBuffers kept, ComputeBuffer instances, int count, Bounds mesh, in Matrix4x4 toBox)
        {
            ref var item = ref Next(ref boxes, ref boxCount);
            item = new NativeGpuWorkBox
            {
                structSize = (uint)sizeof(NativeGpuWorkBox), owner = Owner(kept), instances = Give(instances), count = (uint)count
            };
            fixed (float* centre = item.meshCentre) NativeGpuWork.Set(centre, mesh.center);
            fixed (float* extent = item.meshExtent) NativeGpuWork.Set(extent, mesh.extents);
            fixed (float* rows = item.toBox) NativeGpuWork.Rows(rows, toBox);
        }

        /// <summary>The same of a ribbon's strips. halfWidth: of a strip of width 1, in the box's space.</summary>
        internal static void AddBox(LiberaGpuKeptBuffers kept, GraphicsBuffer points, GraphicsBuffer segments, GraphicsBuffer counters, int count, float halfWidth,
            in Matrix4x4 toBox)
        {
            ref var item = ref Next(ref boxes, ref boxCount);
            item = new NativeGpuWorkBox
            {
                structSize = (uint)sizeof(NativeGpuWorkBox), owner = Owner(kept), instances = NativeGpuWork.Unbound, points = Give(points),
                segments = Give(segments), counters = Give(counters), count = (uint)count, halfWidth = halfWidth
            };
            fixed (float* rows = item.toBox) NativeGpuWork.Rows(rows, toBox);
        }

        /// <summary>Asks how far instances reach out of a box; with rows also for the longest World Offset. The caller fills the rest of the
        /// record. kept.Words has the result afterwards.</summary>
        internal static ref NativeGpuWorkReach AddReach(LiberaGpuKeptBuffers kept, ComputeBuffer instances, ComputeBuffer rows)
        {
            ref var item = ref Next(ref reaches, ref reachCount);
            item = new NativeGpuWorkReach
            {
                structSize = (uint)sizeof(NativeGpuWorkReach), owner = Owner(kept), instances = Give(instances),
                outputs = rows != null ? Give(rows) : NativeGpuWork.Unbound
            };
            return ref item;
        }

        /// <summary>Asks for a Point Set source: slots particles, or copies of an events buffer, into its region.</summary>
        internal static void AddPointSet(LiberaGpuKeptBuffers kept, LiberaGpuPointSetPublishPayload publish, ComputeBuffer particles, uint particleLayout, GraphicsBuffer region,
            GraphicsBuffer scratch)
        {
            ref var item = ref NextPointSet(kept, publish, region, scratch);
            item.particles = Give(particles);
            item.particleLayout = particleLayout;
        }

        /// <summary>The same from the points and segments that a topology built.</summary>
        internal static void AddPointSet(LiberaGpuKeptBuffers kept, LiberaGpuPointSetPublishPayload publish, GraphicsBuffer points, GraphicsBuffer segments,
            GraphicsBuffer counters, GraphicsBuffer region, GraphicsBuffer scratch)
        {
            ref var item = ref NextPointSet(kept, publish, region, scratch);
            item.points = Give(points);
            item.segments = Give(segments);
            item.counters = Give(counters);
        }

        static ref NativeGpuWorkPointSet NextPointSet(LiberaGpuKeptBuffers kept, LiberaGpuPointSetPublishPayload publish, GraphicsBuffer region,
            GraphicsBuffer scratch)
        {
            ref var item = ref Next(ref pointSets, ref pointSetCount);
            item = new NativeGpuWorkPointSet
            {
                structSize = (uint)sizeof(NativeGpuWorkPointSet), owner = Owner(kept), particles = NativeGpuWork.Unbound, region = Give(region),
                scratch = Give(scratch), slots = publish.slots, pointCapacity = publish.points, primitiveCapacity = publish.primitives, events = publish.events
            };
            return ref item;
        }

        /// <summary>Asks for the copy of a source's region into a reader's World Field data.</summary>
        internal static void AddInstall(LiberaGpuKeptBuffers kept, LiberaGpuPointSetPublishPayload publish, GraphicsBuffer region, ComputeBuffer worldFields)
        {
            Next(ref installs, ref installCount) = new NativeGpuWorkInstall
            {
                structSize = (uint)sizeof(NativeGpuWorkInstall), owner = Owner(kept), region = Give(region), worldFields = Give(worldFields),
                set = publish.set, regionWords = publish.regionWords
            };
        }

        // All steps of a list run the same shader (#327: a project's own may have changed since an effect was started).
        static void Simulate(ComputeShader shader)
        {
            if (simulation is not null && !ReferenceEquals(simulation, shader)) throw new InvalidOperationException("One GPU work list has steps of two particle shaders.");
            simulation = shader;
        }

        /// <summary>Whether a step with this shader fits into the list that is asked for.</summary>
        internal static bool Takes(ComputeShader shader) => simulation is null || ReferenceEquals(simulation, shader);

        /// <summary>Asks for zeros in the events that a system records, after the point sets of the same Run have read them.</summary>
        internal static void AddEventsClear(LiberaGpuKeptBuffers kept, ComputeShader shader, ComputeBuffer events)
        {
            Simulate(shader);
            Next(ref eventsClears, ref eventsClearCount) = new NativeGpuWorkEventsClear
            {
                structSize = (uint)sizeof(NativeGpuWorkEventsClear), owner = Owner(kept), events = Give(events), copies = (uint)LiberaGpuLayout.ParticleCount(events, LiberaGpuLayout.FullLayout)
            };
        }

        /// <summary>Asks for a step of one system. The caller fills the rest of the record, with Give for its buffers.</summary>
        internal static ref NativeGpuWorkStep AddStep(LiberaGpuKeptBuffers kept, ComputeShader shader, NativeGpuWorkStepPart part)
        {
            Simulate(shader);
            ref var item = ref Next(ref steps, ref stepCount);
            item = new NativeGpuWorkStep { structSize = (uint)sizeof(NativeGpuWorkStep), owner = Owner(kept), part = (uint)part };
            item.values.structSize = (uint)sizeof(NativeGpuWorkStepValues);
            item.values.particleStride = LiberaGpuLayout.RowStride;
            return ref item;
        }

        /// <summary>Asks for a step of systems that live in one pool. The caller fills the rest of the record; its systems follow with AddStepMember.</summary>
        internal static ref NativeGpuWorkStepBatch AddStepBatch(LiberaGpuKeptBuffers kept, ComputeShader shader)
        {
            Simulate(shader);
            ref var item = ref Next(ref stepBatches, ref stepBatchCount);
            item = new NativeGpuWorkStepBatch { structSize = (uint)sizeof(NativeGpuWorkStepBatch), owner = Owner(kept), particleStride = LiberaGpuLayout.RowStride };
            item.buffers.fieldMappings = NativeGpuWork.Unbound;
            return ref item;
        }

        /// <summary>One system of the batch asked for last, in ascending order of the slots.</summary>
        internal static void AddStepMember(int slot, in NativeGpuWorkStepValues values, Vector4[] mappings, int firstRow)
        {
            const int rows = LiberaGpuParticleRuntime.FieldMappingRowCount;
            var at = stepMemberCount;
            Next(ref stepMembers, ref stepMemberCount) = new NativeGpuWorkStepMember { slot = (uint)slot };
            if (stepValues.Length < stepMembers.Length) Array.Resize(ref stepValues, stepMembers.Length);
            if (stepMappings.Length < stepMembers.Length * rows) Array.Resize(ref stepMappings, stepMembers.Length * rows);
            stepValues[at] = values;
            stepValues[at].structSize = (uint)sizeof(NativeGpuWorkStepValues);
            Array.Copy(mappings, firstRow, stepMappings, at * rows, rows);
            ++stepBatches[stepBatchCount - 1].memberCount;
        }

        static ComputeBuffer noWorldFields, noEvents, noSpawnState;
        // For steps that have none of their own: zeros that nobody writes.
        internal static ComputeBuffer NoWorldFields { get { Start(); return noWorldFields; } }
        internal static ComputeBuffer NoEvents { get { Start(); return noEvents; } }
        internal static ComputeBuffer NoSpawnState { get { Start(); return noSpawnState; } }

        /// <summary>
        /// Asks for the frame of a Fluid 3D, before everything else in the list. The caller fills the rest of the record, whose pointers it keeps
        /// until Run is done. The answers (valid, recorded, substeps) are in the record then, until the next list is asked for.
        /// </summary>
        internal static ref NativeGpuWorkFluid3D AddFluid3D(LiberaGpuKeptBuffers kept)
        {
            ref var item = ref Next(ref fluid3Ds, ref fluid3DCount);
            item = new NativeGpuWorkFluid3D
            {
                structSize = (uint)sizeof(NativeGpuWorkFluid3D), owner = Owner(kept), worldFields = NativeGpuWork.Unbound, cells = NativeGpuWork.Unbound,
                volumeFields = NativeGpuWork.Unbound, volumeHeat = NativeGpuWork.Unbound
            };
            return ref item;
        }

        /// <summary>The same for a Fluid 2D.</summary>
        internal static ref NativeGpuWorkFluid2D AddFluid2D(LiberaGpuKeptBuffers kept)
        {
            ref var item = ref Next(ref fluid2Ds, ref fluid2DCount);
            item = new NativeGpuWorkFluid2D
            {
                structSize = (uint)sizeof(NativeGpuWorkFluid2D), owner = Owner(kept), worldFields = NativeGpuWork.Unbound, sourceMap = NativeGpuWork.Unbound
            };
            return ref item;
        }

        /// <summary>Asks for one pass of a Constraint. The caller fills the rest of the record, with Give for its buffers; its links follow with
        /// AddLinks.</summary>
        internal static ref NativeGpuWorkConstraint AddConstraint(LiberaGpuKeptBuffers kept, NativeGpuWorkConstraintPass pass)
        {
            ref var item = ref Next(ref constraints, ref constraintCount);
            item = new NativeGpuWorkConstraint { structSize = (uint)sizeof(NativeGpuWorkConstraint), owner = Owner(kept), pass = (uint)pass, shapes = NativeGpuWork.Unbound };
            return ref item;
        }

        /// <summary>The segments of a built topology as links of the Constraint asked for last.</summary>
        internal static void AddLinks(GraphicsBuffer points, GraphicsBuffer segments, GraphicsBuffer counters, uint capacity, bool bend)
        {
            Next(ref links, ref linkCount) = new NativeGpuWorkLinks
            {
                points = Give(points), segments = Give(segments), counters = Give(counters), segmentCapacity = capacity, pointCapacity = capacity,
                bend = bend ? 1u : 0u
            };
            ++constraints[constraintCount - 1].topologyCount;
        }

        /// <summary>Asks for the coarse cells of count particles in a table that is all zero.</summary>
        internal static void AddReduce(LiberaGpuKeptBuffers kept, ComputeBuffer particles, uint particleLayout, GraphicsBuffer cells, int count, int slots, float cell)
        {
            Next(ref reduces, ref reduceCount) = new NativeGpuWorkFieldReduce
            {
                structSize = (uint)sizeof(NativeGpuWorkFieldReduce), owner = Owner(kept), particles = Give(particles), cells = Give(cells), count = (uint)count,
                slots = (uint)slots, cell = cell, particleLayout = particleLayout
            };
        }

        /// <summary>Asks for the grid of a Particle Field. The caller fills the rest of the record. kept.Words has the result
        /// afterwards.</summary>
        internal static ref NativeGpuWorkFieldGather AddGather(LiberaGpuKeptBuffers kept, ComputeBuffer particles)
        {
            ref var item = ref Next(ref gathers, ref gatherCount);
            item = new NativeGpuWorkFieldGather
            {
                structSize = (uint)sizeof(NativeGpuWorkFieldGather), owner = Owner(kept), particles = Give(particles)
            };
            return ref item;
        }

        /// <summary>How large the buffers of a topology are.</summary>
        internal static NativeGpuWorkTopologySizes TopologySizes(NativeGpuWorkTopology topology)
        {
            topology.structSize = (uint)sizeof(NativeGpuWorkTopology);
            var sizes = new NativeGpuWorkTopologySizes { structSize = (uint)sizeof(NativeGpuWorkTopologySizes) };
            Require(LiberaNative.libera_gpu_work_topology_sizes(&topology, ref sizes));
            return sizes;
        }

        /// <summary>Asks for the strips between particles: the settings and values, to which the caller then gives the buffers.</summary>
        internal static ref NativeGpuWorkTopology AddTopology(LiberaGpuKeptBuffers kept, in NativeGpuWorkTopology settings, Vector4[] customInputs,
            uint[] pointValues)
        {
            ref var item = ref Next(ref topologies, ref topologyCount);
            item = settings;
            item.structSize = (uint)sizeof(NativeGpuWorkTopology);
            item.owner = Owner(kept);
            item.drawnPoints = item.drawnSegments = item.drawnCounters = item.starts = item.ranks = item.outputs = item.customProgram = NativeGpuWork.Unbound;
            var inputs = (int)item.customInputCount;
            while (topologyInputCount + inputs > topologyInputs.Length) Array.Resize(ref topologyInputs, topologyInputs.Length * 2);
            if (inputs != 0) Array.Copy(customInputs, 0, topologyInputs, topologyInputCount, inputs);
            topologyInputCount += inputs;
            while (topologyPointValueCount + pointValues.Length > topologyPointValues.Length) Array.Resize(ref topologyPointValues, topologyPointValues.Length * 2);
            Array.Copy(pointValues, 0, topologyPointValues, topologyPointValueCount, pointValues.Length);
            topologyPointValueCount += pointValues.Length;
            item.pointValueCount = (uint)pointValues.Length;
            return ref item;
        }

        /// <summary>Asks for the strips between CPU particles, as Core lists them (#88). frame stays where it is until Run has ended. The caller
        /// gives the buffers.</summary>
        internal static ref NativeGpuWorkTopologyFrame AddTopologyFrame(LiberaGpuKeptBuffers kept, NativeTopologyComputeFrame* frame)
        {
            ref var item = ref Next(ref topologyFrames, ref topologyFrameCount);
            item = new NativeGpuWorkTopologyFrame { structSize = (uint)sizeof(NativeGpuWorkTopologyFrame), owner = Owner(kept), frame = frame };
            return ref item;
        }

        /// <summary>Asks for the Render Graph of a ribbon's points, evaluated in place. The caller fills the rest of the record.</summary>
        internal static ref NativeGpuWorkTopologyRender AddTopologyRender(LiberaGpuKeptBuffers kept, GraphicsBuffer points, GraphicsBuffer counters,
            GraphicsBuffer program)
        {
            ref var item = ref Next(ref topologyRenders, ref topologyRenderCount);
            item = new NativeGpuWorkTopologyRender
            {
                structSize = (uint)sizeof(NativeGpuWorkTopologyRender), owner = Owner(kept), points = Give(points), counters = Give(counters),
                program = Give(program)
            };
            return ref item;
        }

        /// <summary>Asks for a ribbon's strips as triangles. The caller fills the rest of the record. kept.Vertices and kept.DrawArgs have the result
        /// afterwards.</summary>
        internal static ref NativeGpuWorkTopologySurface AddTopologySurface(LiberaGpuKeptBuffers kept, GraphicsBuffer points, GraphicsBuffer segments,
            GraphicsBuffer counters)
        {
            ref var item = ref Next(ref topologySurfaces, ref topologySurfaceCount);
            item = new NativeGpuWorkTopologySurface
            {
                structSize = (uint)sizeof(NativeGpuWorkTopologySurface), owner = Owner(kept), points = Give(points), segments = Give(segments),
                counters = Give(counters)
            };
            return ref item;
        }

        /// <summary>Asks for the fake lights of a camera that come from GPU particles, behind the cpuLights in buffer. counts: afterwards the arguments
        /// of its draws. The caller adds the cards (AddLightCard) before anything else.</summary>
        internal static void AddLights(GraphicsBuffer buffer, GraphicsBuffer counts, int cpuLights, int room)
        {
            Next(ref lights, ref lightsCount) = new NativeGpuWorkLights
            {
                structSize = (uint)sizeof(NativeGpuWorkLights), lights = Give(buffer), counts = Give(counts), cpuLights = (uint)cpuLights, room = (uint)room
            };
        }

        /// <summary>One card of the lights asked for last. The caller fills the rest of the record.</summary>
        internal static ref NativeGpuWorkLightCard AddLightCard(ComputeBuffer rows)
        {
            ++lights[lightsCount - 1].cardCount;
            ref var card = ref Next(ref lightCards, ref lightCardCount);
            card = new NativeGpuWorkLightCard { structSize = (uint)sizeof(NativeGpuWorkLightCard), outputs = Give(rows) };
            return ref card;
        }

        /// <summary>Asks for the light grid of a lit Fluid 3D. plan stays where it is until Run has ended. The caller gives the textures.</summary>
        internal static ref NativeGpuWorkFluid3DLight AddFluid3DLight(NativeFluid3DLightPlan* plan)
        {
            ref var item = ref Next(ref fluid3DLights, ref fluid3DLightCount);
            item = new NativeGpuWorkFluid3DLight { structSize = (uint)sizeof(NativeGpuWorkFluid3DLight), plan = plan, embers = NativeGpuWork.Unbound };
            return ref item;
        }

        /// <summary>Asks for a band of lines of a Procedural Texture. The caller fills the rest of the record, with Give for its buffer and
        /// textures.</summary>
        internal static ref NativeGpuWorkProcedural AddProcedural()
        {
            ref var item = ref Next(ref procedurals, ref proceduralCount);
            item = new NativeGpuWorkProcedural { structSize = (uint)sizeof(NativeGpuWorkProcedural) };
            return ref item;
        }

        /// <summary>Forgets what was asked for and has not run.</summary>
        internal static void Clear()
        {
            Array.Clear(owners, 0, ownerCount);
            Array.Clear(given, 0, givenCount);
            graphCount = sortCount = instancesCount = parametersCount = blockCount = ownerCount = givenCount = 0;
            blendCount = metaballsCount = boxCount = reachCount = 0;
            pointSetCount = installCount = constraintCount = linkCount = reduceCount = gatherCount = 0;
            topologyCount = topologyInputCount = topologyPointValueCount = topologyRenderCount = topologySurfaceCount = 0;
            eventsClearCount = stepCount = stepBatchCount = stepMemberCount = fluid3DCount = fluid2DCount = 0;
            lightsCount = lightCardCount = topologyFrameCount = fluid3DLightCount = proceduralCount = 0;
            simulation = null;
        }

        /// <summary>Nothing is asked for.</summary>
        internal static bool Empty => graphCount + sortCount + instancesCount + parametersCount + blendCount + metaballsCount + boxCount + reachCount +
            pointSetCount + installCount + constraintCount + reduceCount + gatherCount + topologyCount + topologyRenderCount + topologySurfaceCount +
            eventsClearCount + stepCount + stepBatchCount + fluid3DCount + fluid2DCount + lightsCount + topologyFrameCount + fluid3DLightCount + proceduralCount == 0;

        // The maker of the lists and the stand-ins, until the end.
        static void Start()
        {
            if (maker != 0) return;
            Require(LiberaNative.libera_gpu_work_create(out maker));
            noWorldFields = new ComputeBuffer(1, sizeof(uint));
            noEvents = LiberaGpuLayout.NewParticles(1, LiberaGpuLayout.FullLayout);
            noSpawnState = new ComputeBuffer(LiberaGpuParticleRuntime.EventSpawnStateWords, sizeof(uint));
            foreach (var buffer in new[] { noWorldFields, noEvents, noSpawnState }) buffer.SetData(new uint[buffer.count * buffer.stride / sizeof(uint)]);
            Application.quitting += Release;
#if UNITY_EDITOR
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += Release;
            UnityEditor.EditorApplication.quitting += Release;
#endif
        }

        internal static void Run()
        {
            if (Empty) return;
            try
            {
                Start();
                if (simulation is not null) LiberaGpuModules.Particle.Use(simulation);
                fixed (NativeGpuWorkGraph* firstGraph = graphs)
                fixed (NativeGpuWorkSort* firstSort = sorts)
                fixed (NativeGpuWorkInstances* firstInstances = instances)
                fixed (NativeGpuWorkParameters* firstParameters = parameters)
                fixed (NativeMaterialParameterBlock* block = blocks)
                fixed (NativeGpuWorkBlend* firstBlend = blends)
                fixed (NativeGpuWorkMetaballs* firstMetaballs = metaballs)
                fixed (NativeGpuWorkBox* firstBox = boxes)
                fixed (NativeGpuWorkReach* firstReach = reaches)
                fixed (NativeGpuWorkPointSet* firstPointSet = pointSets)
                fixed (NativeGpuWorkInstall* firstInstall = installs)
                fixed (NativeGpuWorkConstraint* firstConstraint = constraints)
                fixed (NativeGpuWorkLinks* link = links)
                fixed (NativeGpuWorkFieldReduce* firstReduce = reduces)
                fixed (NativeGpuWorkFieldGather* firstGather = gathers)
                fixed (NativeGpuWorkTopology* firstTopology = topologies)
                fixed (Vector4* topologyInput = topologyInputs)
                fixed (uint* topologyPointValue = topologyPointValues)
                fixed (NativeGpuWorkTopologyFrame* firstTopologyFrame = topologyFrames)
                fixed (NativeGpuWorkTopologyRender* firstTopologyRender = topologyRenders)
                fixed (NativeGpuWorkTopologySurface* firstTopologySurface = topologySurfaces)
                fixed (NativeGpuWorkEventsClear* firstEventsClear = eventsClears)
                fixed (NativeGpuWorkStep* firstStep = steps)
                fixed (NativeGpuWorkStepBatch* firstStepBatch = stepBatches)
                fixed (NativeGpuWorkStepMember* firstMember = stepMembers)
                fixed (NativeGpuWorkStepValues* firstValues = stepValues)
                fixed (Vector4* firstMapping = stepMappings)
                fixed (NativeGpuWorkFluid3D* firstFluid3D = fluid3Ds)
                fixed (NativeGpuWorkFluid2D* firstFluid2D = fluid2Ds)
                fixed (NativeGpuWorkLights* firstLights = lights)
                fixed (NativeGpuWorkLightCard* firstLightCard = lightCards)
                fixed (NativeGpuWorkFluid3DLight* firstFluid3DLight = fluid3DLights)
                fixed (NativeGpuWorkProcedural* firstProcedural = procedurals)
                {
                    var nextCard = firstLightCard;
                    for (var index = 0; index < lightsCount; ++index)
                    {
                        firstLights[index].cards = nextCard;
                        nextCard += firstLights[index].cardCount;
                    }
                    for (var index = 0; index < stepMemberCount; ++index)
                    {
                        firstValues[index].fieldMappings = (float*)(firstMapping + index * LiberaGpuParticleRuntime.FieldMappingRowCount);
                        firstMember[index].values = firstValues + index;
                    }
                    var nextMember = firstMember;
                    for (var index = 0; index < stepBatchCount; ++index)
                    {
                        firstStepBatch[index].members = nextMember;
                        nextMember += firstStepBatch[index].memberCount;
                    }
                    var nextInput = topologyInput;
                    var nextPointValue = topologyPointValue;
                    for (var index = 0; index < topologyCount; ++index)
                    {
                        firstTopology[index].customInputs = (float*)nextInput;
                        nextInput += firstTopology[index].customInputCount;
                        firstTopology[index].pointValues = nextPointValue;
                        nextPointValue += firstTopology[index].pointValueCount;
                    }
                    var nextLink = link;
                    for (var index = 0; index < constraintCount; ++index)
                    {
                        firstConstraint[index].topologies = nextLink;
                        nextLink += firstConstraint[index].topologyCount;
                    }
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
                        graphCount = (uint)graphCount, graphs = firstGraph, blendCount = (uint)blendCount, blends = firstBlend,
                        metaballsCount = (uint)metaballsCount, metaballs = firstMetaballs, boxCount = (uint)boxCount, boxes = firstBox,
                        reachCount = (uint)reachCount, reaches = firstReach,
                        pointSetCount = (uint)pointSetCount, pointSets = firstPointSet, installCount = (uint)installCount, installs = firstInstall,
                        constraintCount = (uint)constraintCount, constraints = firstConstraint, reduceCount = (uint)reduceCount, reduces = firstReduce,
                        gatherCount = (uint)gatherCount, gathers = firstGather, topologyCount = (uint)topologyCount, topologies = firstTopology,
                        topologyRenderCount = (uint)topologyRenderCount, topologyRenders = firstTopologyRender,
                        topologySurfaceCount = (uint)topologySurfaceCount, topologySurfaces = firstTopologySurface,
                        eventsClearCount = (uint)eventsClearCount, eventsClears = firstEventsClear, stepCount = (uint)stepCount, steps = firstStep,
                        stepBatchCount = (uint)stepBatchCount, stepBatches = firstStepBatch,
                        fluid3DCount = (uint)fluid3DCount, fluid3Ds = firstFluid3D, fluid2DCount = (uint)fluid2DCount, fluid2Ds = firstFluid2D,
                        lightsCount = (uint)lightsCount, lights = firstLights,
                        topologyFrameCount = (uint)topologyFrameCount, topologyFrames = firstTopologyFrame,
                        fluid3DLightCount = (uint)fluid3DLightCount, fluid3DLights = firstFluid3DLight,
                        proceduralCount = (uint)proceduralCount, procedurals = firstProcedural
                    };
                    var list = new NativeGpuWorkList { structSize = (uint)sizeof(NativeGpuWorkList) };
                    Require(LiberaNative.libera_gpu_work_make(maker, &inputs, &list));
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
                    for (var index = 0; index < metaballsCount; ++index)
                    {
                        var owner = owners[firstMetaballs[index].owner];
                        owner.Vertices = Result(firstMetaballs[index].vertices);
                        owner.DrawArgs = Result(firstMetaballs[index].drawArgs);
                    }
                    for (var index = 0; index < topologySurfaceCount; ++index)
                    {
                        var owner = owners[firstTopologySurface[index].owner];
                        owner.Vertices = Result(firstTopologySurface[index].vertices);
                        owner.DrawArgs = Result(firstTopologySurface[index].drawArgs);
                    }
                    for (var index = 0; index < boxCount; ++index) owners[firstBox[index].owner].Words = Result(firstBox[index].words);
                    for (var index = 0; index < reachCount; ++index) owners[firstReach[index].owner].Words = Result(firstReach[index].words);
                    for (var index = 0; index < gatherCount; ++index) owners[firstGather[index].owner].Words = Result(firstGather[index].cells);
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
            if (maker != 0) LiberaNative.libera_gpu_work_release(maker);
            maker = 0;
            noWorldFields?.Release();
            noEvents?.Release();
            noSpawnState?.Release();
        }

        static ComputeBuffer Result(uint resource) => resource == NativeGpuWork.Unbound ? null : buffers[resource].compute;

        static void Require(NativeResult result)
        {
            if (result != NativeResult.Ok) throw new InvalidOperationException("The GPU work of a frame failed: " + result);
        }

        static Exception NotGiven(in NativeGpuWorkList list, int index)
        {
            var resource = list.resources[index];
            return new InvalidOperationException($"Resource {index} of a GPU work list is the external buffer 0x{resource.external:x} of {givenCount} " +
                $"(shader module {resource.module}, slot {resource.slot}, renderer {resource.owner} of {ownerCount}).");
        }

        static void Record(in NativeGpuWorkList list)
        {
            // All of it is checked before any of it runs.
            for (var index = 0; index < list.resourceCount; ++index)
            {
                ref var resource = ref list.resources[index];
                // A clear is an upload here. For its own buffers a list needs a few words only.
                var made = resource.external == NativeGpuWork.Unbound;
                if (resource.kind > 1 || (resource.kind == 1 && (made || resource.clear != 0)) || (made && resource.clear != 0 && (resource.stride != 4 || resource.count > zeros.Length)))
                    throw new NotSupportedException("A GPU work list has a resource, or a clear, that this executor does not know.");
                if (resource.external >= givenCount && resource.external != NativeGpuWork.Unbound) throw NotGiven(list, index);
            }
            for (var index = 0; index < list.readbackCount; ++index)
                if (owners[list.resources[list.readbacks[index].resource].owner].readBack == null)
                    throw new InvalidOperationException("A GPU work list reads back for a renderer that takes nothing.");
            if (list.resourceCount == 0) return;
            for (var index = 0; index < list.dispatchCount; ++index)
            {
                ref var dispatch = ref list.dispatches[index];
                var module = dispatch.module < LiberaGpuModules.All.Length ? LiberaGpuModules.All[dispatch.module] : null;
                if (module == null) throw new NotSupportedException("A GPU work list has a shader module that this executor does not know.");
                if (dispatch.constantsSize != module.constantsSize) throw new InvalidOperationException("A GPU work list does not fit this version of the package's shaders.");
                if (dispatch.indirect != NativeGpuWork.Unbound) throw new NotSupportedException("This executor has no indirect dispatch.");
            }
            if (buffers.Length < list.resourceCount) buffers = new AnyBuffer[Mathf.NextPowerOfTwo((int)list.resourceCount)];
            for (var index = 0; index < list.resourceCount; ++index)
            {
                ref var resource = ref list.resources[index];
                var own = resource.external == NativeGpuWork.Unbound;
                if (!own)
                {
                    buffers[index] = given[resource.external];
                    if (resource.clear != 0) Zero(buffers[index]);
                    continue;
                }
                var buffer = owners[resource.owner].Get(resource);
                buffers[index] = new AnyBuffer { compute = buffer };
                if (resource.clear != 0) buffer.SetData(zeros, 0, 0, (int)resource.count);
                if (resource.dataSize != 0) Upload(buffer, list.data + resource.dataOffset, (int)resource.dataSize / 4);
            }
            foreach (var module in LiberaGpuModules.All)
            {
                if (module == null) continue;
                module.fresh = true;
                Array.Fill(module.bound, -1);
            }
            var repeat = 0u;
            var readback = 0u;
            for (var index = 0u; index < list.dispatchCount;)
            {
                ReadBack(list, ref readback, index);
                var rounds = 1u;
                var count = 1u;
                var stride = 0u;
                if (repeat < list.repeatCount && list.repeats[repeat].first == index)
                {
                    ref var repeated = ref list.repeats[repeat++];
                    (count, rounds, stride) = (repeated.count, repeated.rounds, repeated.constantsStride);
                }
                for (var round = 0u; round < rounds; ++round)
                    for (var at = 0u; at < count; ++at) Dispatch(list, index + at, round * stride);
                Dispatches += (ulong)rounds * count;
                index += count;
            }
            ReadBack(list, ref readback, list.dispatchCount);
            if (list.dispatchCount != 0) ++Lists;
        }

        // The copies that see the first `after` dispatches: they are asked for here, between the dispatches.
        static void ReadBack(in NativeGpuWorkList list, ref uint next, uint after)
        {
            for (; next < list.readbackCount && list.readbacks[next].after <= after; ++next)
            {
                ref var copy = ref list.readbacks[next];
                var from = buffers[copy.resource];
                var taken = owners[list.resources[copy.resource].owner].readBack(copy.tag);
                if (from.graphics != null) AsyncGPUReadback.Request(from.graphics, copy.bytes != 0 ? (int)copy.bytes : from.graphics.count * from.graphics.stride, 0, taken);
                else AsyncGPUReadback.Request(from.compute, copy.bytes != 0 ? (int)copy.bytes : from.compute.count * from.compute.stride, 0, taken);
            }
        }

        static void Zero(in AnyBuffer buffer)
        {
            var words = (buffer.graphics != null ? buffer.graphics.count * buffer.graphics.stride : buffer.compute.count * buffer.compute.stride) / 4;
            using var nothing = new NativeArray<uint>(words, Allocator.Persistent);
            if (buffer.graphics != null) buffer.graphics.SetData(nothing);
            else buffer.compute.SetData(nothing);
        }

        static void Dispatch(in NativeGpuWorkList list, uint index, uint further)
        {
            ref var dispatch = ref list.dispatches[index];
            var module = LiberaGpuModules.All[dispatch.module];
            if (module.fresh && !module.shader)
            {
                LateLoads += " " + module.Name;
                module.Load();
            }
            var shader = module.shader;
            var kernel = module.kernels[dispatch.kernel];
            if (module.bound[dispatch.kernel] != (int)dispatch.bindings)
            {
                module.bound[dispatch.kernel] = (int)dispatch.bindings;
                for (var slot = 0; slot < module.slots.Length; ++slot)
                {
                    var resource = list.bindings[dispatch.bindings + slot];
                    if (resource != NativeGpuWork.Unbound) buffers[resource].Set(shader, kernel, module.slots[slot]);
                }
            }
            SetConstants(shader, module, (uint*)(list.data + dispatch.constants + further));
            shader.Dispatch(kernel, (int)dispatch.groups[0], (int)dispatch.groups[1], (int)dispatch.groups[2]);
            ++module.dispatches[dispatch.kernel];
            module.groups[dispatch.kernel] += dispatch.groups[0];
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
                    else if (constant.words == 16) shader.SetMatrix(constant.id, *(Matrix4x4*)floats); // both column by column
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
