using System.Numerics;
using LiberaGpu.Core;

internal static partial class Program
{
    // #168: the GPU sort twin gives the same order as Core's CPU sort on the same particles, and the bitonic network
    // agrees with an ordinary stable sort for any capacity (dead slots last, ties by slot).
    private static void VerifyParticleSort()
    {
        Check(GpuParticleSort.TableSize(1) == 1 && GpuParticleSort.TableSize(5) == 8 && GpuParticleSort.TableSize(1024) == 1024 &&
            GpuParticleSort.TableSize(1025) == 2048, "Sort table size");
        Check(GpuParticleSort.StepCount(1024) == 55, "Step dispatch count");
        Check(GpuParticleSort.SortBits(-2f) < GpuParticleSort.SortBits(-1f) && GpuParticleSort.SortBits(-1f) < GpuParticleSort.SortBits(0f) &&
            GpuParticleSort.SortBits(0f) < GpuParticleSort.SortBits(3f) && GpuParticleSort.SortBits(3f) < GpuParticleSort.SortBits(float.PositiveInfinity),
            "Sortable float bits");
        // The particles of Runtime/tests/ParticleSortTests.cpp (ties broken by slot here: slots 2 and 4 share depth 5).
        Vector3[] positions = [new(0, 0, 2), new(0, 0, 8), new(0, 0, 5), new(6, 0, 1), new(0, 0, 5), new(0, 0, -3)];
        float[] ages = [0.5f, 3, 1, 2, 1, 0.25f];
        var alive = Enumerable.Repeat(true, positions.Length).ToArray();
        uint[] Sorted(uint mode, Vector3 camera, Vector3 forward) => GpuParticleSort.Order(
            positions.Select((position, slot) => GpuParticleSort.Key(mode, position, ages[slot], camera, forward)).ToArray(), alive);
        Check(Sorted(1, Vector3.Zero, Vector3.UnitZ).SequenceEqual(new uint[] { 1, 2, 4, 0, 3, 5 }), "GPU view depth order");
        Check(Sorted(2, Vector3.Zero, Vector3.UnitZ).SequenceEqual(new uint[] { 1, 3, 2, 4, 5, 0 }), "GPU distance order");
        Check(Sorted(3, Vector3.Zero, Vector3.UnitZ).SequenceEqual(new uint[] { 1, 3, 2, 4, 0, 5 }), "GPU oldest first order");
        Check(Sorted(4, Vector3.Zero, Vector3.UnitZ).SequenceEqual(new uint[] { 5, 0, 2, 4, 3, 1 }), "GPU youngest first order");
        Check(Sorted(1, new Vector3(0, 0, 20), -Vector3.UnitZ).SequenceEqual(new uint[] { 5, 3, 0, 2, 4, 1 }), "GPU view depth from behind");
        // Dead slots go last; a non-finite key goes after every finite live one.
        alive[1] = false;
        var withDead = Sorted(1, Vector3.Zero, Vector3.UnitZ);
        Check(withDead.SequenceEqual(new uint[] { 2, 4, 0, 3, 5, 1 }), "Dead slots last");
        alive[1] = true;
        positions[0] = new Vector3(0, 0, float.NaN);
        Check(Sorted(1, Vector3.Zero, Vector3.UnitZ)[^1] == 0, "Non-finite key last");
        // Random capacities and keys with many ties: the network equals a stable sort by (key, slot).
        var random = new Random(168);
        foreach (var capacity in new[] { 1, 2, 3, 7, 64, 100, 513 })
        {
            var keys = Enumerable.Range(0, capacity).Select(_ => GpuParticleSort.SortBits(random.Next(-8, 8))).ToArray();
            var live = Enumerable.Range(0, capacity).Select(_ => random.Next(5) != 0).ToArray();
            var expected = Enumerable.Range(0, capacity).Select(slot => (uint)slot)
                .OrderBy(slot => live[slot] ? keys[slot] : 0xffffffffu).ThenBy(slot => slot).ToArray();
            Check(GpuParticleSort.Order(keys, live).SequenceEqual(expected), $"Bitonic order for capacity {capacity}");
        }
    }
}
