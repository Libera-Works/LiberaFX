using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    // #139 liberafx/Fields.h: Fluid 2D / 3D through Core. Core validates the settings, plans the passes of a
    // substep, splits a frame into substeps and writes the shader constants; Unity runs the grids on its compute API.
    // Each settings struct is structSize followed by Core's settings in declaration order (forces as raw words:
    // LiberaFluid2DForceNode 11 words, LiberaFluid3DForceNode 12).
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeFluid2DSettings
    {
        public uint structSize, version, width, height;
        public float domainWidth, domainHeight;
        public uint pressureIterations;
        public float maximumStep;
        public uint maximumSubsteps;
        public float velocityDissipation, densityDissipation;
        public byte sourceEnabled, reserved0, reserved1, reserved2;
        public float sourceX, sourceY, sourceRadius, sourceDensity, sourceVelocityX, sourceVelocityY, buoyancy, vorticity;
        public uint model;
        public float gravity, initialWaterDepth, maximumWaterSpeed, fuelBurnRate, ignitionTemperature, heatYield, coolingRate,
            sourceTemperature;
        public uint forceCount;
        public fixed uint forces[8 * 11];
        public int pushedBy;
        public uint stepOrder, inLoop;
        public float colorR, colorG, colorB, colorA, exposureCompensation, fieldDepth;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeFluid3DLight
    {
        public uint source, coarse;
        public float directionX, directionY, directionZ, colorR, colorG, colorB, strength, ambientR, ambientG, ambientB;
        public float shadowStrength, shadowR, shadowG, shadowB, through, smokeR, smokeG, smokeB, fireStrength, fireReach;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeFluid3DSceneLight
    {
        public uint known;
        public fixed float towards[3], sun[3], ambient[3];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeFluid3DLightPlan
    {
        public uint structSize, version;
        public fixed uint cells[3];
        public uint embers;
        public fixed float grid[7 * 4], draw[5 * 4];
    }

    // The draw for one camera (LiberaFluid3DDrawView, LiberaFluid3DDraw).
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeFluid3DDrawView
    {
        public uint structSize, orthographic;
        public fixed double domainToHost[16], eye[3], forward[3];
        public fixed uint cells[3];
        public uint reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeFluid3DDraw
    {
        public uint structSize, visible;
        public UnityEngine.Vector4 camera, grid, domain, color, look, light, forward;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeFluid3DSettings
    {
        public uint structSize, version, model, width, height, depth;
        public float domainWidth, domainHeight, domainDepth;
        public uint pressureIterations;
        public float maximumStep;
        public uint maximumSubsteps;
        public float velocityDissipation, densityDissipation, buoyancy, vorticity;
        public byte sourceEnabled, reserved0, reserved1, reserved2;
        public float sourceX, sourceY, sourceZ, sourceRadius, sourceAmount;
        public float sourceVelocityX, sourceVelocityY, sourceVelocityZ;
        public float fuelBurnRate, ignitionTemperature, heatYield, coolingRate, sourceTemperature;
        public float gravity, initialWaterLevel, maximumWaterSpeed;
        public float colorR, colorG, colorB, colorA;
        public float absorption;
        public uint marchSteps;
        public float emission, foam, publishThreshold, exposureCompensation;
        public uint forceCount;
        public fixed uint forces[8 * 12];
        public int pushedBy;
        public uint stepOrder, inLoop;
        public NativeFluid3DLight light;
        public float sourceSeconds;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeFluidDispatch
    {
        public uint pass;
        public int read0, read1, write0, write1; // LIBERA_FLUID_FIELD_*, -1 = unused
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeFluidFrame
    {
        public uint structSize, substeps;
        public float stepDelta;
        public uint reserved;
        public double discardedDelta;
    }

    // The Fluid 2D constant buffer: grid, domain, source, force, color, model, reaction, forceNodes[25], placement[5]
    // (float4 each), then the World Field word count.
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeFluid2DUniforms
    {
        public fixed float vectors[(7 + 25 + 5) * 4];
        public uint worldFieldWordCount;
        public fixed uint padding[3];
    }

    // The Fluid 3D module constants: nine float4 (grid, domain, motion, source, sourceVelocity, model, reaction, color,
    // time), then domainToEffect and effectToDomain (column-major float4x4).
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeFluid3DConstants
    {
        public fixed float vectors[9 * 4];
        public fixed float matrices[32];
    }

    // #399: the constants of the SDK module Fluid3DSurfaceEvents (LiberaFluid3DEventConstants).
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeFluid3DEventConstants
    {
        public fixed float domainToEffect[16];
        public fixed uint cells[4];
        public fixed float domain[4], color[4], rule[4];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeFluid3DNodes
    {
        public fixed float vectors[32 * 4];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeFluidGridKey
    {
        public uint kind, width, height, depth; // LIBERA_FLUID_GRID_*; depth 1 for Fluid 2D
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeFluidGridPoolStatistics
    {
        public uint structSize, live, idle, reserved;
        public ulong allocations, reuses, drops, evictions, liveBytes, idleBytes;
    }

    internal static unsafe class NativeFluid
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        // LIBERA_FLUID_FIELD_*.
        internal const int FieldVelocity = 0, FieldVelocityScratch = 1, FieldState = 2, FieldStateScratch = 3, FieldDivergence = 4,
            FieldPressure = 5, FieldPressureScratch = 6, FieldPublished = 7;
        // LIBERA_FLUID2D_PASS_* (the Fluid 2D compute kernels, in this order).
        internal const uint Pass2DClear = 0, Pass2DPublish = 7, Pass2DRenderDye = 8, Pass2DInitializeWater = 9,
            Pass2DRenderFields = 11, Pass2DRenderColor = 12, Pass2DFieldGrid = 13, Pass2DFieldGridGpu = 14, Pass2DFlowMap = 15;
        // LIBERA_FLUID3D_PASS_* (the Fluid3D module kernels; 10 is Collect).
        internal const uint Pass3DInitializeWater = 1, Pass3DOutput = 9, Pass3DCollect = 10, Pass3DFieldGrid = 11, Pass3DFieldGridGpu = 12;
        // LIBERA_FLUID_GRID_* and the pool outcomes.
        internal const uint Grid2D = 0, Grid3D = 1;
        internal const uint GridReused = 0, GridAllocated = 1, GridDropped = 2, GridFailed = 3;

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate uint GridAllocate(IntPtr context, ref NativeFluidGridKey key, out ulong grid);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate void GridDestroy(IntPtr context, ulong grid);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid2d_validate(ref NativeFluid2DSettings settings);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid2d_plan(ref NativeFluid2DSettings settings, NativeFluidDispatch* passes,
            uint capacity, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid2d_frame(ref NativeFluid2DSettings settings, double delta, ref NativeFluidFrame frame);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid2d_uniforms(ref NativeFluid2DSettings settings, float stepDelta, double time,
            out NativeFluid2DUniforms uniforms);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid2d_set_domain_to_effect(ref NativeFluid2DUniforms uniforms, double* domainToEffect);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid3d_validate(ref NativeFluid3DSettings settings);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid3d_plan(ref NativeFluid3DSettings settings, NativeFluidDispatch* passes,
            uint capacity, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid3d_frame(ref NativeFluid3DSettings settings, double delta, ref NativeFluidFrame frame);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid3d_constants(ref NativeFluid3DSettings settings, float stepDelta, double time,
            out NativeFluid3DConstants constants);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid3d_events(ref NativeFluid3DSettings settings, uint set, float amount, float fromSpeed,
            float* domainToEffect, double seconds, uint instanceSeed, uint step, out NativeFluid3DEventConstants constants, uint* blocks);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid3d_nodes(ref NativeFluid3DSettings settings, out NativeFluid3DNodes nodes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid3d_light(ref NativeFluid3DSettings settings, ref NativeFluid3DSceneLight scene,
            double* boxToWorld, ref NativeFluid3DLightPlan plan);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid3d_draw(ref NativeFluid3DSettings settings, ref NativeFluid3DDrawView view,
            ref NativeFluid3DDraw draw);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid_readback_create(uint cells, out IntPtr readback);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void libera_fluid_readback_destroy(IntPtr readback);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid_readback_begin(IntPtr readback, uint readers, double* domainToEffect, out int slot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid_readback_arrived(IntPtr readback, int slot, float* values, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid_readback_forget(IntPtr readback);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid_readback_consume(IntPtr readback, float* cells, uint count, double* domainToEffect,
            out uint fresh);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid_readback_take_lost(IntPtr readback, out uint lost);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid_readback_counts(IntPtr readback, out uint deliveries, out float fastest);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_effect_memory_refusal(byte* effect, uint effectLength, ulong held, ulong wanted, byte* text,
            uint capacity, out uint bytes);

        /// <summary>Null: an effect that holds this much may take that much more. Otherwise the message for the log.</summary>
        internal static string EffectMemoryRefusal(UnityEngine.Object effect, long held, long wanted)
        {
            Require(libera_effect_memory_refusal(null, 0, (ulong)held, (ulong)wanted, null, 0, out var bytes), "libera_effect_memory_refusal");
            if (bytes == 0) return null;
            var name = System.Text.Encoding.UTF8.GetBytes(effect ? effect.name + "\0" : "\0");
            var text = new byte[bytes + name.Length + 1];
            fixed (byte* from = name)
            fixed (byte* to = text)
                Require(libera_effect_memory_refusal(from, (uint)name.Length - 1, (ulong)held, (ulong)wanted, to, (uint)text.Length, out bytes),
                    "libera_effect_memory_refusal");
            return System.Text.Encoding.UTF8.GetString(text, 0, (int)bytes);
        }

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid_grid_bytes(ref NativeFluidGridKey key, out ulong bytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid_grid_pool_create(IntPtr allocate, IntPtr destroy, IntPtr context, out IntPtr pool);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void libera_fluid_grid_pool_destroy(IntPtr pool);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid_grid_pool_set_limits(IntPtr pool, ulong capacity, ulong idleLimit);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid_grid_pool_acquire(IntPtr pool, ref NativeFluidGridKey key, out ulong grid,
            out uint outcome);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid_grid_pool_release(IntPtr pool, ref NativeFluidGridKey key, ulong grid);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid_grid_pool_forget(IntPtr pool, ref NativeFluidGridKey key);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid_grid_pool_prewarm(IntPtr pool, ref NativeFluidGridKey key, uint count,
            out uint idle);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid_grid_pool_trim(IntPtr pool);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fluid_grid_pool_statistics(IntPtr pool, ref NativeFluidGridPoolStatistics statistics);

        internal static void Require(NativeResult result, string call)
        {
            if (result != NativeResult.Ok) throw new InvalidOperationException(call + " failed: " + result);
        }

        internal static NativeFluidDispatch[] Plan(NativeFluid2DSettings settings)
        {
            var passes = new NativeFluidDispatch[144];
            uint count;
            fixed (NativeFluidDispatch* pointer = passes)
                Require(libera_fluid2d_plan(ref settings, pointer, (uint)passes.Length, out count), "libera_fluid2d_plan");
            Array.Resize(ref passes, (int)count);
            return passes;
        }

        internal static NativeFluidDispatch[] Plan(NativeFluid3DSettings settings)
        {
            var passes = new NativeFluidDispatch[144];
            uint count;
            fixed (NativeFluidDispatch* pointer = passes)
                Require(libera_fluid3d_plan(ref settings, pointer, (uint)passes.Length, out count), "libera_fluid3d_plan");
            Array.Resize(ref passes, (int)count);
            return passes;
        }

        static NativeFluid()
        {
            Check<NativeFluid2DSettings>(508); Check<NativeFluid3DSettings>(664); Check<NativeFluidDispatch>(20);
            Check<NativeFluidFrame>(24); Check<NativeFluid2DUniforms>(608); Check<NativeFluid3DConstants>(272); Check<NativeFluid3DEventConstants>(128);
            Check<NativeFluid3DLight>(88); Check<NativeFluid3DSceneLight>(40); Check<NativeFluid3DLightPlan>(216);
            Check<NativeFluid3DDrawView>(200); Check<NativeFluid3DDraw>(120);
            Check<NativeFluid3DNodes>(512); Check<NativeFluidGridKey>(16); Check<NativeFluidGridPoolStatistics>(64);
        }

        private static void Check<T>(int size) where T : unmanaged
        {
            if (sizeof(T) != size) throw new InvalidOperationException(typeof(T).Name + " is not the C layout (" + sizeof(T) + " bytes).");
        }
    }
}
