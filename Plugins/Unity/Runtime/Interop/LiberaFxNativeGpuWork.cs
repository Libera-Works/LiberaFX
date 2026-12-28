using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #574 liberafx/GpuWork.h: Core's GPU work of a frame as one list (docs/design/shared-plugin-code.md).
    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuWorkResource
    {
        public uint external, stride, count, module, slot, dataOffset, dataSize, clear, owner, kind;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuWorkDispatch
    {
        public uint module, kernel, stage, step, bindings, constants, constantsSize, groupsX, groupsY, groupsZ, indirect, indirectOffset;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuWorkRepeat
    {
        public uint first, count, rounds, constantsStride;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuWorkReadback
    {
        public uint after, resource, bytes, tag;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuWorkList
    {
        public uint structSize, resourceCount, bindingCount, dispatchCount;
        public ulong dataSize;
        public NativeGpuWorkResource* resources;
        public uint* bindings;
        public NativeGpuWorkDispatch* dispatches;
        public byte* data;
        public uint repeatCount, readbackCount;
        public NativeGpuWorkRepeat* repeats;
        public NativeGpuWorkReadback* readbacks;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuWorkGraph
    {
        public uint structSize, owner, particles, program, customData, segments, segmentOf, count, particleBase, particleLayout, outputStride,
            positionSlot, registers, qualityTier;
        public float time, sizeScale, finishTime, finishProgress;
        public fixed float view[16];
        public fixed float draw[16];
        public fixed float projection[4];
        public uint rows;

        /// <summary>viewRows: camera to effect space, columns Right, Up, Forward, Position. drawRows: simulation to effect space.</summary>
        internal void SetRows(in Matrix4x4 viewRows, in Matrix4x4 drawRows)
        {
            for (var row = 0; row < 4; ++row)
                for (var column = 0; column < 4; ++column)
                {
                    view[row * 4 + column] = viewRows[row, column];
                    draw[row * 4 + column] = drawRows[row, column];
                }
        }

        internal void SetProjection(double[] value)
        {
            for (var lane = 0; lane < 4; ++lane) projection[lane] = (float)value[lane];
        }
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuWorkSort
    {
        public uint structSize, owner, particles, outputs, count, particleBase, particleLayout, outputStride, positionSlot, mode, method, resolution,
            hasBox;
        public fixed float view[16];
        public uint order;
        public fixed double boxCentre[3];
        public fixed double boxExtent[3];
        public IntPtr plan; // tests only

        /// <summary>Camera to effect space: columns Right, Up, Forward, Position.</summary>
        internal void SetView(in Matrix4x4 value)
        {
            for (var row = 0; row < 4; ++row)
                for (var column = 0; column < 4; ++column) view[row * 4 + column] = value[row, column];
        }

        /// <summary>The renderer's Fixed bounds, which Cells and Buckets need.</summary>
        internal void SetBox(double[] centre, double[] extent)
        {
            hasBox = 1;
            for (var axis = 0; axis < 3; ++axis)
            {
                boxCentre[axis] = centre[axis];
                boxExtent[axis] = extent[axis];
            }
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuWorkInstances
    {
        public uint structSize, owner, model, sort, particles, outputs, instances, timeline, count, particleBase, particleLayout, outputStride;
        public int position, right, up, color, size, zAxis, scale;
        public uint parts, cpuSprite, frameBlend, animation, groups, groupsOffset;
        public fixed float rows[24];
        public uint channels, drawnSlots;

        /// <summary>first 0: effect to Unity's world. first 3: for a model the inverse of the basis, for a sprite the quad's axes.</summary>
        internal void SetRows(int first, in Matrix4x4 value)
        {
            for (var row = 0; row < 3; ++row)
                for (var column = 0; column < 4; ++column) rows[(first + row) * 4 + column] = value[row, column];
        }
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuWorkParameters
    {
        public uint structSize, owner, sort, outputs, groups, groupsOffset, blockCount, channels;
        public NativeMaterialParameterBlock* blocks;
        public NativeMaterialParameterPass pass;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuWorkBlend
    {
        public uint structSize, owner, particles, previous, drawn, capacity, particleBase;
        public float alpha;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuWorkMetaballs
    {
        public uint structSize, owner, particles, outputs, triangleTable, count, particleBase, outputStride, position, right, up, color,
            maxGridResolution, maxVertices;
        public float isoLevel, voxelSize;
        public fixed float rows[12]; // effect to Unity's world
        public uint vertices, drawArgs;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuWorkBox
    {
        public uint structSize, owner, instances, points, segments, counters, count;
        public float halfWidth;
        public Vector3 meshCentre, meshExtent;
        public fixed float toBox[12];
        public uint words;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuWorkReach
    {
        public uint structSize, owner, instances, outputs, count, particles, outputStride, offsetSlot;
        public float unitsPerMetre;
        public Vector3 boxMin, boxMax, meshCentre, meshExtent;
        public uint words;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuWorkPointSet
    {
        public uint structSize, owner, particles, points, segments, counters, region, scratch, slots, pointCapacity, primitiveCapacity, events;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuWorkInstall
    {
        public uint structSize, owner, region, worldFields, set, regionWords;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuWorkLinks
    {
        public uint points, segments, counters, segmentCapacity, pointCapacity, bend;
    }

    internal enum NativeGpuWorkConstraintPass : uint { Begin = 0, Links = 1, Solve = 2 }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuWorkConstraint
    {
        public uint structSize, owner;
        public NativeGpuWorkConstraintPass pass;
        public uint constraint, particles, customData, positions, links, noPoints, noWords, events, shapes, capacity, customStride, spawnTotal, spawnCount,
            breakEvents;
        public float deltaTime;
        public uint iterations, substeps, idOffset, prevOffset, restOffset, invMassOffset, linkOffset, restScaleOffset, tensionOffset, shapeCount;
        public float compliance, bendCompliance, damping, breakStretch, collideRadius, collideFriction;
        public uint topologyCount, spare;
        public NativeGpuWorkLinks* topologies;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuWorkFieldReduce
    {
        public uint structSize, owner, particles, cells, count, slots;
        public float cell;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuWorkFieldGather
    {
        public uint structSize, owner, particles, customData, count, channel, customStride, customOffset, customWidth;
        public fixed uint dims[3];
        public float cell;
        public fixed float gridRows[12]; // simulation to grid
        public uint cells;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuWorkTopology
    {
        public uint structSize, owner;
        public LiberaGpuTopologyStage stage;
        public uint capacity, builtCapacity, reset, rule, metric, falloff, aggregate, passes, includeSelf, links, trailPoints, maxNeighbors, subdivisions, curve,
            crossRibbon, loop, valueRows, uvMode;
        public uint particles, drawn, pointRows, history, meta, points, segments, counters, drawnPoints, drawnSegments, drawnCounters, starts, ranks, outputs;
        public uint customProgram, customRegisters, customStride, customLinkTo, customWidth, customColor, customWrap, customInputCount;
        public float time, maxAge, minDistance, maxSegment, maxLength, tailWidth, tailAlpha, width, radius, maxDistance, blendWeight, filterLength;
        public Vector4 uv, tint;
        public Vector3 center;
        public fixed float toEffect[12];
        public Vector4* customInputs;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuWorkTopologySizes
    {
        public uint structSize, history, meta, points, segments, counters, drawnPoints, drawnSegments, drawnCounters, starts, ranks, outputs;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuWorkTopologyRender
    {
        public uint structSize, owner, points, counters, program, registers, pointCapacity, outputStride, qualityTier, curvePieces;
        public float time, finishTime, finishProgress;
        public fixed float view[16];
        public Vector4 projection;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuWorkTopologySurface
    {
        public uint structSize, owner, points, segments, counters, segmentCapacity, facing, crossRibbon, curvePieces, maxVertices;
        public float widthToHost;
        public fixed float simToHost[16];
        public Vector4 camera;
        public Vector3 up;
        public uint vertices, drawArgs;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuWorkEventsClear
    {
        public uint structSize, owner, events, copies;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuWorkStepBuffers
    {
        public uint particles, customData, registers, worldFields, spawnProgram, updateProgram;
        public fixed uint textures[4];
        public uint events, spawnState, fieldMappings;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuWorkStepValues
    {
        public uint structSize, capacity, particleBase, particleStride, worldFieldWords, qualityTier, spawnStart, spawnCount, spawnTotal, emitterSeed, eventSpawn,
            takeEvents, clearEvents, spawnPerSlot;
        public float deltaTime, time;
        public Vector3 emitterPosition;
        public fixed float emitterRows[16];
        public float* fieldMappings;
    }

    internal enum NativeGpuWorkStepPart : uint { All = 0, Spawn = 1, Update = 2 }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativeGpuWorkStep
    {
        public uint structSize, owner;
        public NativeGpuWorkStepPart part;
        public NativeGpuWorkStepBuffers buffers;
        public NativeGpuWorkStepValues values;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuWorkStepMember
    {
        public uint slot;
        public NativeGpuWorkStepValues* values;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuWorkStepBatch
    {
        public uint structSize, owner;
        public NativeGpuWorkStepBuffers buffers;
        public uint capacity, registerWords, particleStride, spawnPerSlot, memberCount;
        public NativeGpuWorkStepMember* members;
    }

    /// <summary>The memory of a Fluid 2D between frames: Core's. default: it has not started.</summary>
    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuWorkFluid2DState
    {
        public uint started, served;
        public double time, discarded;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuWorkFluid2D
    {
        public uint structSize, owner;
        public NativeFluid2DSettings* settings;
        public NativeGpuWorkFluid2DState* state;
        public double delta;
        public fixed float domainToEffect[16];
        public fixed uint fields[7];
        public uint dye, raw, color, worldFields, worldFieldWords, sourceMap, sourceMapWhole, sourceMapFromBottom, cpuGrid, cpuGridTag, gpuGrid, valid,
            recorded, substeps;
        public uint reserved;
    }

    /// <summary>The memory of a Fluid 3D between frames: Core's. default: it has not started.</summary>
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativeGpuWorkFluid3DState
    {
        public uint started, steppedFrames, sprayed, reserved;
        public double time, discarded;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuWorkFluid3DSpray
    {
        public uint set;
        public float amount, fromSpeed;
        public uint records;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuWorkFluid3D
    {
        public uint structSize, owner, stop, sprayCount;
        public NativeFluid3DSettings* settings;
        public NativeGpuWorkFluid3DState* state;
        public NativeGpuWorkFluid3DSpray* sprays;
        public double delta;
        public fixed float domainToEffect[16];
        public fixed uint fields[8];
        public uint nodes, worldFields, worldFieldWords, seed, cells, cellSlots;
        public float cellSize;
        public uint cellsTag, cpuGrid, cpuGridTag, gpuGrid, volumeFields, volumeHeat, valid, recorded, substeps;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    internal unsafe struct NativeGpuWorkLightCard
    {
        public uint structSize, outputs, count, outputStride, position, color, brightness, radius;
        public fixed float toCamera[12];
        public float unitsPerMetre;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuWorkLights
    {
        public uint structSize, lights, counts, cpuLights, room, cardCount;
        public NativeGpuWorkLightCard* cards;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuWorkInputs
    {
        public uint structSize, sortCount;
        public NativeGpuWorkSort* sorts;
        public uint instancesCount, parametersCount;
        public NativeGpuWorkInstances* instances;
        public NativeGpuWorkParameters* parameters;
        public uint graphCount, blendCount;
        public NativeGpuWorkGraph* graphs;
        public NativeGpuWorkBlend* blends;
        public uint metaballsCount, boxCount;
        public NativeGpuWorkMetaballs* metaballs;
        public NativeGpuWorkBox* boxes;
        public uint reachCount, pointSetCount;
        public NativeGpuWorkReach* reaches;
        public NativeGpuWorkPointSet* pointSets;
        public uint installCount, constraintCount;
        public NativeGpuWorkInstall* installs;
        public NativeGpuWorkConstraint* constraints;
        public uint reduceCount, gatherCount;
        public NativeGpuWorkFieldReduce* reduces;
        public NativeGpuWorkFieldGather* gathers;
        public uint topologyCount, topologyRenderCount;
        public NativeGpuWorkTopology* topologies;
        public NativeGpuWorkTopologyRender* topologyRenders;
        public uint topologySurfaceCount;
        public NativeGpuWorkTopologySurface* topologySurfaces;
        public uint eventsClearCount, stepCount;
        public NativeGpuWorkEventsClear* eventsClears;
        public NativeGpuWorkStep* steps;
        public uint stepBatchCount;
        public NativeGpuWorkStepBatch* stepBatches;
        public uint fluid3DCount, fluid2DCount;
        public NativeGpuWorkFluid3D* fluid3Ds;
        public NativeGpuWorkFluid2D* fluid2Ds;
        public uint lightsCount, reserved;
        public NativeGpuWorkLights* lights;
    }

    // liberafx/GpuPool.h: where the particles of GPU systems live (docs/design/gpu-children.md §8.3).
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuPoolPacket
    {
        public void* data;
        public ulong size;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuPoolProgram
    {
        public uint structSize, capacity, customWords, registerWords;
        public NativeGpuPoolPacket* packets;
        public uint packetCount;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuPoolSlot
    {
        public uint pool, chunk, slot, slots, newChunk;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativeGpuPoolTotals
    {
        public uint structSize, waiting;
        public ulong pools, chunks, slots, usedSlots, bytes, usedBytes, allocations;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuStepEntry
    {
        public ulong system;
        public fixed ulong textures[4];
        public uint step, fallback, pool, chunk, slot, reserved;
    }

    /// <summary>The births of one system (Core's SpawnClock). Default: a system that has not stepped.</summary>
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativeGpuSpawnClock
    {
        ulong state0, state1, state2, state3;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuSpawnStep
    {
        public uint start, count, bornBefore, frame, constraintTotal;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuStepRun
    {
        public uint first, count, batch;
    }

    internal static unsafe class NativeGpuWork
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        internal const uint Unbound = 0xffffffff;
        internal const uint RowsOf = 0x80000000;

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_work_create(out ulong work);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_work_release(ulong work);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_work_make(ulong work, NativeGpuWorkInputs* inputs, NativeGpuWorkList* list);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_work_topology_sizes(NativeGpuWorkTopology* topology, NativeGpuWorkTopologySizes* sizes);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_work_fluid2d_needs_step(NativeFluid2DSettings* settings, NativeGpuWorkFluid2DState* state,
            uint readers, uint lost, uint* needed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_pools_create(out ulong pools);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_pools_release(ulong pools);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_pools_take(ulong pools, NativeGpuPoolProgram* program, out NativeGpuPoolSlot slot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_pools_drop(ulong pools, in NativeGpuPoolSlot slot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_pools_give_back(ulong pools, in NativeGpuPoolSlot slot, double now);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_pools_trim(ulong pools, double now, double hold, out uint* chunks, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_pools_plan_steps(ulong pools, NativeGpuStepEntry* entries, uint count, out NativeGpuStepRun* runs,
            out uint runCount, out uint* order);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_pools_totals(ulong pools, ref NativeGpuPoolTotals totals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern uint libera_gpu_spawn_clock_runs(in NativeGpuSpawnClock clock, double moved);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_spawn_clock_add_burst(ref NativeGpuSpawnClock clock, uint count, uint capacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_spawn_clock_clear_burst(ref NativeGpuSpawnClock clock);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_spawn_clock_step(ref NativeGpuSpawnClock clock, uint capacity, double rate, double seconds,
            out NativeGpuSpawnStep step);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_spawn_clock_place(ref NativeGpuSpawnClock clock, uint capacity, uint start, uint count,
            out NativeGpuSpawnStep step);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_spawn_clock_stop(ref NativeGpuSpawnClock clock);

        /// <summary>All four rows of value.</summary>
        internal static void Matrix(float* rows, in Matrix4x4 value)
        {
            for (var row = 0; row < 4; ++row)
                for (var column = 0; column < 4; ++column) rows[row * 4 + column] = value[row, column];
        }

        /// <summary>The first three rows of value, as the lists have them.</summary>
        internal static void Rows(float* rows, in Matrix4x4 value)
        {
            for (var row = 0; row < 3; ++row)
                for (var column = 0; column < 4; ++column) rows[row * 4 + column] = value[row, column];
        }

        internal static void ValidateLayout()
        {
            if (sizeof(NativeGpuWorkResource) != 40 || sizeof(NativeGpuWorkDispatch) != 48 || sizeof(NativeGpuWorkList) != 80 ||
                sizeof(NativeGpuWorkSort) != 176 || sizeof(NativeGpuWorkInputs) != 280 || sizeof(NativeGpuWorkGraph) != 220 ||
                sizeof(NativeGpuWorkInstances) != 204 || sizeof(NativeGpuWorkParameters) != 104 || sizeof(NativeGpuWorkRepeat) != 16 ||
                sizeof(NativeGpuWorkReadback) != 16 || sizeof(NativeGpuWorkBlend) != 32 || sizeof(NativeGpuWorkMetaballs) != 120 ||
                sizeof(NativeGpuWorkBox) != 108 || sizeof(NativeGpuWorkReach) != 88 ||
                sizeof(NativeGpuWorkPointSet) != 48 || sizeof(NativeGpuWorkInstall) != 24 || sizeof(NativeGpuWorkLinks) != 24 ||
                sizeof(NativeGpuWorkConstraint) != 152 || sizeof(NativeGpuWorkFieldReduce) != 28 || sizeof(NativeGpuWorkFieldGather) != 104 ||
                sizeof(NativeGpuWorkTopology) != 320 || sizeof(NativeGpuWorkTopologySizes) != 48 || sizeof(NativeGpuWorkTopologyRender) != 132 ||
                sizeof(NativeGpuWorkTopologySurface) != 144 || sizeof(NativeGpuWorkEventsClear) != 16 || sizeof(NativeGpuWorkStepBuffers) != 52 ||
                sizeof(NativeGpuWorkStepValues) != 152 || sizeof(NativeGpuWorkStep) != 216 || sizeof(NativeGpuWorkStepMember) != 16 ||
                sizeof(NativeGpuWorkStepBatch) != 88 || sizeof(NativeGpuWorkFluid3D) != 208 || sizeof(NativeGpuWorkFluid3DState) != 32 ||
                sizeof(NativeGpuWorkFluid3DSpray) != 16 || sizeof(NativeGpuWorkFluid2D) != 184 || sizeof(NativeGpuWorkFluid2DState) != 24 ||
                sizeof(NativeGpuPoolPacket) != 16 || sizeof(NativeGpuPoolProgram) != 32 || sizeof(NativeGpuPoolSlot) != 20 ||
                sizeof(NativeGpuPoolTotals) != 64 || sizeof(NativeGpuStepEntry) != 64 || sizeof(NativeGpuStepRun) != 12 ||
                sizeof(NativeGpuSpawnClock) != 32 || sizeof(NativeGpuSpawnStep) != 20 ||
                sizeof(NativeGpuWorkLightCard) != 84 || sizeof(NativeGpuWorkLights) != 32)
                throw new InvalidOperationException("The layout of the GPU work lists differs from liberafx/GpuWork.h or GpuPool.h.");
        }
    }
}
