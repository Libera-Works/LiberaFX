using System;
using System.IO;
using System.Linq;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #168/#175 GPU per-particle sort (docs/design/particle-sort.md): every case of gpu-particle-sort.json (View depth,
    /// Distance, Oldest and Youngest first; dead slots, ties and a capacity that is not a power of two) goes through the
    /// production Keys and Step dispatches (LiberaGpuParticleRuntime.RunSortForVerification), and the slots in draw order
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
            foreach (var item in fixture.cases)
            {
                // A fixture particle: Position, Age, Velocity, Lifetime, Color, Size, Rotation, Custom0; alive is a list of its own.
                var particles = new LiberaGpuParticle[item.capacity];
                for (var slot = 0; slot < item.capacity; ++slot)
                {
                    float Value(int lane) => item.particles[slot * 16 + lane];
                    particles[slot] = new LiberaGpuParticle
                    {
                        Position = new Vector3(Value(0), Value(1), Value(2)), Age = Value(3),
                        Velocity = new Vector3(Value(4), Value(5), Value(6)), Lifetime = Value(7),
                        Color = new Vector4(Value(8), Value(9), Value(10), Value(11)),
                        Size = new Vector2(Value(12), Value(13)), Rotation = Value(14), Custom0 = Value(15),
                        Alive = item.alive[slot] != 0,
                    };
                }
                var camera = new[] { item.camera[0], item.camera[1], item.camera[2], item.camera[4], item.camera[5], item.camera[6] };
                var order = LiberaGpuParticleRuntime.RunSortForVerification(particles, item.outputs, camera, item.capacity, item.stride,
                    item.positionSlot, (uint)item.mode, item.plan != null && item.plan.Length == 528
                        ? item.plan.Select(word => (uint)word).ToArray() : null);
                Debug.Log($"[LiberaGpuParticleSortVerification] {item.name} capacity {item.capacity} first " +
                    string.Join(",", order.Take(8)));
                if (!order.Select(slot => (int)slot).SequenceEqual(item.expected))
                    throw new InvalidOperationException($"GPU sort {item.name} differs from the CPU twin: got " +
                        string.Join(",", order.Take(32)) + " expected " + string.Join(",", item.expected.Take(32)));
            }
            Debug.Log("[LiberaGpuParticleSortVerification] PASS: every fixture case matches the CPU twin.");
        }
    }
}
