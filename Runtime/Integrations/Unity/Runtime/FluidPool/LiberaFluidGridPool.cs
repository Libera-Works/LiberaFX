using System;
using System.Collections.Generic;

namespace LiberaFx.Unity
{
    // Fluid grid preallocation and pooling (#123, docs/design/fluid-prealloc.md): a mirror of
    // Runtime/include/liberafx/gpu/LbFluidGridPool.h. Same key, 144 bytes per cell, rules and counters:
    //  - Acquire: an idle set of the same key is reused; else a new set is allocated when live + idle + new
    //    fits the capacity (idle sets of other keys are destroyed oldest first to make room); else Dropped.
    //  - Release: the set becomes idle; idle memory is kept within the idle limit and the capacity.
    //  - Prewarm: allocates until `count` idle sets of the key exist; never evicts, stops at the limits.
    //  - Capacity 0 = unlimited. The idle limit defaults to 256 MiB.
    internal enum LiberaFluidGridKind { Fluid2D = 0, Fluid3D = 1 }

    internal readonly struct LiberaFluidGridKey : IEquatable<LiberaFluidGridKey>
    {
        internal const long BytesPerCell = 144;
        internal readonly LiberaFluidGridKind kind;
        internal readonly int width, height, depth;

        internal LiberaFluidGridKey(LiberaFluidGridKind kind, int width, int height, int depth = 1)
        {
            this.kind = kind; this.width = width; this.height = height; this.depth = kind == LiberaFluidGridKind.Fluid2D ? 1 : depth;
        }

        internal long Cells => (long)width * height * depth;
        internal long Bytes => Cells * BytesPerCell;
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

    internal sealed class LiberaFluidGridPool<TGrid> where TGrid : class
    {
        private struct Entry { internal LiberaFluidGridKey key; internal TGrid grid; }

        internal const long DefaultIdleLimit = 256L * 1024 * 1024;
        private readonly LinkedList<Entry> idle = new LinkedList<Entry>(); // oldest first
        private LiberaFxFluidPoolStatistics statistics;
        private long capacity, idleLimit = DefaultIdleLimit;

        internal long Capacity => capacity;
        internal long IdleLimit => idleLimit;
        internal LiberaFxFluidPoolStatistics Statistics
        {
            get { var value = statistics; value.capacityBytes = capacity; value.idleLimitBytes = idleLimit; return value; }
        }

        internal void SetCapacity(long bytes, Action<TGrid> destroy) { capacity = Math.Max(0, bytes); EnforceIdle(destroy); }
        internal void SetIdleLimit(long bytes, Action<TGrid> destroy) { idleLimit = Math.Max(0, bytes); EnforceIdle(destroy); }

        internal LiberaFluidGridAcquire Acquire(LiberaFluidGridKey key, out TGrid grid, Func<LiberaFluidGridKey, TGrid> allocate, Action<TGrid> destroy)
        {
            var bytes = key.Bytes;
            for (var node = idle.Last; node != null; node = node.Previous)
            {
                if (!node.Value.key.Equals(key)) continue;
                grid = node.Value.grid;
                idle.Remove(node);
                statistics.idleBytes -= bytes;
                statistics.idle--;
                AddLive(bytes);
                statistics.reuses++;
                return LiberaFluidGridAcquire.Reused;
            }
            while (capacity != 0 && idle.Count != 0 && !Fits(bytes)) EvictOldest(destroy);
            if (capacity != 0 && !Fits(bytes))
            {
                grid = null;
                statistics.drops++;
                return LiberaFluidGridAcquire.Dropped;
            }
            grid = allocate(key);
            if (grid == null) return LiberaFluidGridAcquire.Failed;
            AddLive(bytes);
            statistics.allocations++;
            return LiberaFluidGridAcquire.Allocated;
        }

        internal void Release(LiberaFluidGridKey key, TGrid grid, Action<TGrid> destroy)
        {
            RemoveLive(key.Bytes);
            idle.AddLast(new Entry { key = key, grid = grid });
            statistics.idleBytes += key.Bytes;
            statistics.idle++;
            EnforceIdle(destroy);
        }

        /// <summary>A live set destroyed instead of returned.</summary>
        internal void Forget(LiberaFluidGridKey key) => RemoveLive(key.Bytes);

        internal int Prewarm(LiberaFluidGridKey key, int count, Func<LiberaFluidGridKey, TGrid> allocate)
        {
            var bytes = key.Bytes;
            var have = IdleCount(key);
            while (have < count)
            {
                if (capacity != 0 && !Fits(bytes)) break;
                if (idleLimit != 0 && statistics.idleBytes + bytes > idleLimit) break;
                var grid = allocate(key);
                if (grid == null) break;
                idle.AddLast(new Entry { key = key, grid = grid });
                statistics.idleBytes += bytes;
                statistics.idle++;
                statistics.allocations++;
                have++;
            }
            return have;
        }

        internal void Trim(Action<TGrid> destroy)
        {
            while (idle.Count != 0) EvictOldest(destroy);
        }

        internal int IdleCount(LiberaFluidGridKey key)
        {
            var count = 0;
            foreach (var entry in idle) if (entry.key.Equals(key)) count++;
            return count;
        }

        private bool Fits(long bytes) => statistics.liveBytes + statistics.idleBytes + bytes <= capacity;
        private void AddLive(long bytes) { statistics.liveBytes += bytes; statistics.live++; }
        private void RemoveLive(long bytes)
        {
            statistics.liveBytes -= Math.Min(bytes, statistics.liveBytes);
            if (statistics.live != 0) statistics.live--;
        }

        private void EvictOldest(Action<TGrid> destroy)
        {
            var entry = idle.First.Value;
            idle.RemoveFirst();
            statistics.idleBytes -= entry.key.Bytes;
            statistics.idle--;
            statistics.evictions++;
            destroy(entry.grid);
        }

        private void EnforceIdle(Action<TGrid> destroy)
        {
            while (idle.Count != 0 &&
                ((idleLimit != 0 && statistics.idleBytes > idleLimit) ||
                    (capacity != 0 && statistics.liveBytes + statistics.idleBytes > capacity)))
                EvictOldest(destroy);
        }
    }
}
