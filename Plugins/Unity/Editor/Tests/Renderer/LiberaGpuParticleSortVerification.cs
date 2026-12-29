using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #168/#175 GPU per-particle sort (docs/design/particle-sort.md): every case of gpu-particle-sort.json (View depth,
    /// Distance, Oldest and Youngest first; dead slots, ties and a capacity that is not a power of two) goes through
    /// Core's list and the executor (LiberaGpuWork, #574), first alone, then all cases in one list. The slots in draw order
    /// must equal the fixture's, which the CPU twin (LiberaFx.Converter.Gpu.GpuParticleSort) computed. Same cases as Unreal's
    /// Libera.Runtime.GpuParticleSort and Godot's gpu_particle_sort_smoke.gd, so the three engines draw the same order.
    /// Fixture: dotnet run --project Tests -- --gpu-particle-sort-fixture PATH; set LIBERAFX_GPU_PARTICLE_SORT_FIXTURE=PATH.
    /// Edit mode; returns on success (run with -quit), throws on failure.
    /// </summary>
    public static class LiberaGpuParticleSortVerification
    {
        [Serializable]
        sealed class SortCase
        {
            public string name;
            public int mode, capacity, stride, positionSlot;
            public float[] camera, particles, outputs;
            public int[] alive, expected;
            public int method; // #226 0 exact, 1 cells, 2 buckets
            public long[] plan; // #226 Core's plan for a Cells / Buckets case (528 words)
        }

        [Serializable]
        sealed class Fixture
        {
            public SortCase[] cases;
        }

        public static void Run()
        {
            var path = Environment.GetEnvironmentVariable("LIBERAFX_GPU_PARTICLE_SORT_FIXTURE");
            if (!Path.IsPathRooted(path ?? "") || !File.Exists(path))
                throw new InvalidOperationException("Set LIBERAFX_GPU_PARTICLE_SORT_FIXTURE to gpu-particle-sort.json.");
            var fixture = JsonUtility.FromJson<Fixture>(File.ReadAllText(path));
            if (fixture?.cases == null || fixture.cases.Length == 0) throw new InvalidOperationException("The fixture has no cases.");
            var works = new List<Work>();
            try
            {
                foreach (var item in fixture.cases) works.Add(new Work(item));
                foreach (var work in works)
                {
                    work.Ask();
                    Record(work.Dispatches);
                    work.Check("alone");
                }
                // All in one list, as the systems of a camera; the buffers are the ones from before, so what they held must not matter.
                var all = works.Sum(work => work.Dispatches);
                var orders = works.Select(work => work.kept.Order).ToArray();
                void Ask()
                {
                    foreach (var work in works) work.Ask();
                }
                Ask();
                Record(all);
                foreach (var work in works) work.Check("in one list");
                Ask();
                LiberaGpuWork.Run();
                var allocated = LiberaManagedAllocations.Count(() =>
                {
                    Ask();
                    LiberaGpuWork.Run();
                });
                if (allocated != 0) throw new InvalidOperationException("A list like the one before allocated " + allocated + " managed objects.");
                if (!orders.SequenceEqual(works.Select(work => work.kept.Order))) throw new InvalidOperationException("The kept buffers were made again.");
            }
            finally
            {
                LiberaGpuWork.Clear();
                foreach (var work in works) work.Dispose();
            }
            Debug.Log("[LiberaGpuParticleSortVerification] PASS: every fixture case matches the CPU twin.");
        }

        static void Record(int dispatches)
        {
            var (listsBefore, before) = (LiberaGpuWork.Lists, LiberaGpuWork.Dispatches);
            LiberaGpuWork.Run();
            if (LiberaGpuWork.Lists - listsBefore != 1 || LiberaGpuWork.Dispatches - before != (ulong)dispatches)
                throw new InvalidOperationException($"{LiberaGpuWork.Dispatches - before} dispatches in {LiberaGpuWork.Lists - listsBefore} lists, expected {dispatches} in 1.");
        }

        // One case with its buffers.
        sealed class Work : IDisposable
        {
            readonly SortCase item;
            readonly ComputeBuffer particles, outputs;
            readonly GCHandle plan;
            internal readonly LiberaGpuKeptBuffers kept = new LiberaGpuKeptBuffers();

            internal Work(SortCase item)
            {
                this.item = item;
                // A fixture particle: Position, Age, Velocity, Lifetime, Color, Size, Rotation, one free; alive is a list of its own, and a dead particle has a Lifetime of 0.
                var values = new LiberaGpuParticle[item.capacity];
                for (var slot = 0; slot < item.capacity; ++slot)
                {
                    float Value(int lane) => item.particles[slot * 16 + lane];
                    values[slot] = new LiberaGpuParticle
                    {
                        Position = new Vector3(Value(0), Value(1), Value(2)), Age = Value(3),
                        Velocity = new Vector3(Value(4), Value(5), Value(6)), Lifetime = item.alive[slot] != 0 ? 1 : 0,
                        Color = new Vector4(Value(8), Value(9), Value(10), Value(11)),
                        Size = new Vector2(Value(12), Value(13)), Rotation = Value(14),
                    };
                }
                particles = LiberaGpuLayout.NewParticles(item.capacity, LiberaGpuLayout.FullLayout);
                particles.SetData(values);
                outputs = new ComputeBuffer(Math.Max(1, item.outputs.Length), 4);
                outputs.SetData(item.outputs);
                if (item.plan != null && item.plan.Length == 528 && item.plan[0] != 0)
                    plan = GCHandle.Alloc(item.plan.Select(word => (uint)word).ToArray(), GCHandleType.Pinned);
            }

            // As the plugin dispatched it before #574: Keys and every step of the bitonic network, or the five passes of the counting sort.
            internal int Dispatches
            {
                get
                {
                    if (plan.IsAllocated) return 5;
                    var levels = 0;
                    while (1 << levels < item.capacity) ++levels;
                    return 1 + levels * (levels + 1) / 2;
                }
            }

            internal void Ask()
            {
                ref var sort = ref LiberaGpuWork.AddSort(kept, particles, outputs);
                sort.count = (uint)item.capacity;
                sort.particleLayout = LiberaGpuLayout.FullLayout;
                sort.outputStride = (uint)item.stride;
                sort.positionSlot = (uint)item.positionSlot;
                sort.mode = (uint)item.mode;
                var view = Matrix4x4.identity;
                view.SetColumn(2, new Vector4(item.camera[4], item.camera[5], item.camera[6], 0));
                view.SetColumn(3, new Vector4(item.camera[0], item.camera[1], item.camera[2], 1));
                sort.SetView(view);
                if (plan.IsAllocated) unsafe { sort.plan = (uint*)plan.AddrOfPinnedObject(); }
            }

            internal void Check(string how)
            {
                var table = new uint[kept.Order.count * 2];
                kept.Order.GetData(table);
                var order = Enumerable.Range(0, table.Length / 2).Select(rank => (int)table[rank * 2 + 1]).Where(slot => slot >= 0 && slot < item.capacity).ToArray();
                Debug.Log($"[LiberaGpuParticleSortVerification] {item.name} {how}, capacity {item.capacity} first " + string.Join(",", order.Take(8)));
                if (!order.SequenceEqual(item.expected))
                    throw new InvalidOperationException($"GPU sort {item.name}, {how}, differs from the CPU twin: got " +
                        string.Join(",", order.Take(32)) + " expected " + string.Join(",", item.expected.Take(32)));
            }

            public void Dispose()
            {
                particles.Release();
                outputs.Release();
                kept.Dispose();
                if (plan.IsAllocated) plan.Free();
            }
        }
    }
}
