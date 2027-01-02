using System;
using System.Collections.Generic;
using System.Runtime.ExceptionServices;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    // Fluid grid preallocation and pooling (#123, docs/design/fluid-prealloc.md): Core's grid pool
    // (liberafx/engine/Fields/LbFluidGridPool.h through Fields.h) decides reuse, prewarm, the memory cap and the idle limit;
    // Unity allocates and destroys the grid sets it asks for. Grids are named to Core by a 64-bit token.
    internal enum LiberaFluidGridKind { Fluid2D = 0, Fluid3D = 1 }

    /// <summary>#622: the number of the picture for which a fluid steps. Core gives all fluids of a picture one limit of work.</summary>
    internal static class LiberaFluidPictures
    {
        static bool apart;
        internal static ulong Now => apart ? 0 : (ulong)UnityEngine.Time.frameCount + (LiberaFxEditor.Current?.Updates ?? 0) + 1;

        /// <summary>While it lives, one step of a sequence of pictures that is not shown in real time: the limit does not act. At its end the graphics
        /// card has done the step.</summary>
        internal static Step Apart()
        {
            apart = true;
            return default;
        }

        internal readonly struct Step : IDisposable
        {
            public void Dispose()
            {
                apart = false;
                using var last = new UnityEngine.ComputeBuffer(1, 4);
                last.GetData(new uint[1]);
            }
        }
    }

    internal readonly struct LiberaFluidGridKey : IEquatable<LiberaFluidGridKey>
    {
        internal readonly LiberaFluidGridKind kind;
        internal readonly int width, height, depth;

        internal LiberaFluidGridKey(LiberaFluidGridKind kind, int width, int height, int depth = 1)
        {
            this.kind = kind; this.width = width; this.height = height; this.depth = kind == LiberaFluidGridKind.Fluid2D ? 1 : depth;
        }

        internal long Cells => (long)width * height * depth;
        internal NativeFluidGridKey Native => new NativeFluidGridKey
            { kind = (uint)kind, width = (uint)width, height = (uint)height, depth = (uint)depth };
        public bool Equals(LiberaFluidGridKey other) =>
            kind == other.kind && width == other.width && height == other.height && depth == other.depth;
        public override bool Equals(object obj) => obj is LiberaFluidGridKey other && Equals(other);
        public override int GetHashCode() => ((((int)kind * 397) ^ width) * 397 ^ height) * 397 ^ depth;
        public override string ToString() => kind + " " + width + "x" + height + (kind == LiberaFluidGridKind.Fluid3D ? "x" + depth : "");
    }

    internal enum LiberaFluidGridAcquire { Reused, Allocated, Dropped, Failed }

    /// <summary>Pool counters (LbFluidGridPool.h FluidGridPoolStatistics).</summary>
    public struct LiberaFxFluidPoolStatistics
    {
        public long allocations, reuses, drops, evictions;
        public long liveBytes, idleBytes;
        public int live, idle;
        public long capacityBytes, idleLimitBytes;

        public override string ToString() =>
            $"allocations {allocations}, reuses {reuses}, drops {drops}, evictions {evictions}, live {live} ({liveBytes} B), idle {idle} ({idleBytes} B)";
    }

    /// <summary>One Core grid pool whose grid sets are Unity objects (main thread only).</summary>
    internal sealed unsafe class LiberaFluidGridPool
    {
        internal const long DefaultIdleLimit = LiberaNative.LIBERA_FLUID_GRID_IDLE_BYTES;
        private static readonly NativeFluidGridAllocate allocateCallback = AllocateCallback;
        private static readonly NativeFluidGridDestroy destroyCallback = DestroyCallback;

        private readonly Func<LiberaFluidGridKey, LiberaFluidGrid> allocate;
        private readonly Action<LiberaFluidGrid> destroy;
        private readonly Dictionary<ulong, LiberaFluidGrid> grids = new Dictionary<ulong, LiberaFluidGrid>();
        private readonly GCHandle self;
        private readonly IntPtr pool;
        private ulong nextToken = 1;
        private long capacity, idleLimit = DefaultIdleLimit;
        private Exception pending;

        internal LiberaFluidGridPool(Func<LiberaFluidGridKey, LiberaFluidGrid> allocate, Action<LiberaFluidGrid> destroy)
        {
            this.allocate = allocate;
            this.destroy = destroy;
            self = GCHandle.Alloc(this);
            NativeDescriptions.Require(LiberaNative.libera_fluid_grid_pool_create(Marshal.GetFunctionPointerForDelegate(allocateCallback),
                Marshal.GetFunctionPointerForDelegate(destroyCallback), GCHandle.ToIntPtr(self), out pool), "libera_fluid_grid_pool_create");
            ApplyLimits();
        }

        internal long Capacity => capacity;

        internal LiberaFxFluidPoolStatistics Statistics
        {
            get
            {
                var native = new NativeFluidGridPoolStatistics { structSize = (uint)Marshal.SizeOf<NativeFluidGridPoolStatistics>() };
                NativeDescriptions.Require(LiberaNative.libera_fluid_grid_pool_statistics(pool, ref native), "libera_fluid_grid_pool_statistics");
                return new LiberaFxFluidPoolStatistics
                {
                    allocations = (long)native.allocations, reuses = (long)native.reuses, drops = (long)native.drops,
                    evictions = (long)native.evictions, liveBytes = (long)native.liveBytes, idleBytes = (long)native.idleBytes,
                    live = (int)native.live, idle = (int)native.idle, capacityBytes = capacity, idleLimitBytes = idleLimit
                };
            }
        }

        internal void SetCapacity(long bytes) { capacity = Math.Max(0, bytes); ApplyLimits(); }
        internal void SetIdleLimit(long bytes) { idleLimit = Math.Max(0, bytes); ApplyLimits(); }

        internal LiberaFluidGridAcquire Acquire(LiberaFluidGridKey key, out LiberaFluidGrid grid)
        {
            var native = key.Native;
            var result = LiberaNative.libera_fluid_grid_pool_acquire(pool, &native, out var token, out var outcome);
            Rethrow();
            NativeDescriptions.Require(result, "libera_fluid_grid_pool_acquire");
            grid = null;
            if (outcome != LiberaNative.LIBERA_FLUID_GRID_REUSED && outcome != LiberaNative.LIBERA_FLUID_GRID_ALLOCATED)
                return outcome == LiberaNative.LIBERA_FLUID_GRID_DROPPED ? LiberaFluidGridAcquire.Dropped : LiberaFluidGridAcquire.Failed;
            grid = grids[token];
            return outcome == LiberaNative.LIBERA_FLUID_GRID_REUSED ? LiberaFluidGridAcquire.Reused : LiberaFluidGridAcquire.Allocated;
        }

        internal void Release(LiberaFluidGridKey key, LiberaFluidGrid grid)
        {
            var native = key.Native;
            NativeDescriptions.Require(LiberaNative.libera_fluid_grid_pool_release(pool, &native, Token(grid)), "libera_fluid_grid_pool_release");
            Rethrow();
        }

        /// <summary>A live set the engine destroyed itself instead of returning it.</summary>
        internal void Forget(LiberaFluidGridKey key, LiberaFluidGrid grid)
        {
            grids.Remove(Token(grid));
            var native = key.Native;
            NativeDescriptions.Require(LiberaNative.libera_fluid_grid_pool_forget(pool, &native), "libera_fluid_grid_pool_forget");
        }

        internal int Prewarm(LiberaFluidGridKey key, int count)
        {
            var native = key.Native;
            var result = LiberaNative.libera_fluid_grid_pool_prewarm(pool, &native, (uint)Math.Max(0, count), out var idle);
            Rethrow();
            NativeDescriptions.Require(result, "libera_fluid_grid_pool_prewarm");
            return (int)idle;
        }

        internal void Trim()
        {
            NativeDescriptions.Require(LiberaNative.libera_fluid_grid_pool_trim(pool), "libera_fluid_grid_pool_trim");
            Rethrow();
        }

        private void ApplyLimits()
        {
            NativeDescriptions.Require(LiberaNative.libera_fluid_grid_pool_set_limits(pool, (ulong)capacity, (ulong)idleLimit),
                "libera_fluid_grid_pool_set_limits");
            Rethrow();
        }

        private ulong Token(LiberaFluidGrid grid)
        {
            foreach (var pair in grids)
                if (ReferenceEquals(pair.Value, grid)) return pair.Key;
            throw new InvalidOperationException("The fluid grid set does not belong to this pool.");
        }

        private void Rethrow()
        {
            if (pending == null) return;
            var error = pending;
            pending = null;
            ExceptionDispatchInfo.Capture(error).Throw();
        }

        private static LiberaFluidGridPool From(IntPtr context) =>
            context == IntPtr.Zero ? null : GCHandle.FromIntPtr(context).Target as LiberaFluidGridPool;

        [AOT.MonoPInvokeCallback(typeof(NativeFluidGridAllocate))]
        private static uint AllocateCallback(IntPtr context, NativeFluidGridKey* key, out ulong token)
        {
            token = 0;
            var owner = From(context);
            if (owner == null) return 0;
            try
            {
                var grid = owner.allocate(new LiberaFluidGridKey((LiberaFluidGridKind)key->kind, (int)key->width, (int)key->height, (int)key->depth));
                if (grid == null) return 0;
                token = owner.nextToken++;
                owner.grids.Add(token, grid);
                return 1;
            }
            catch (Exception error)
            {
                owner.pending ??= error;
                return 0;
            }
        }

        [AOT.MonoPInvokeCallback(typeof(NativeFluidGridDestroy))]
        private static void DestroyCallback(IntPtr context, ulong token)
        {
            var owner = From(context);
            if (owner == null || !owner.grids.TryGetValue(token, out var grid)) return;
            owner.grids.Remove(token);
            try { owner.destroy(grid); }
            catch (Exception error) { owner.pending ??= error; }
        }
    }
}
