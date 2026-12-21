using System.Numerics;
using LiberaFx.Converter.Gpu;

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
        // The particles of Core/tests/Particles/ParticleSortTests.cpp (ties broken by slot here: slots 2 and 4 share depth 5).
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

    // #226: the Cells / Buckets twin. A hand-made plan (Buckets 4 over keys -12..-8; Cells 2 over the box z 8..12)
    // gives the expected digits; the counting sort is stable by slot and dead slots go last; the digits of random
    // particles stay within their bucket's key range.
    private static void VerifyParticleBucketSort()
    {
        uint Bits(float value) => BitConverter.SingleToUInt32Bits(value);
        var buckets = new uint[GpuParticleBucketSort.PlanWords];
        buckets[0] = 2; buckets[1] = 4; buckets[3] = 1; buckets[10] = Bits(-12f); buckets[11] = Bits(1f);
        Vector3 At(float z) => new(0, 0, z);
        Check(GpuParticleBucketSort.Digit(buckets, 1, true, At(12), Vector3.Zero, Vector3.UnitZ) == 0 &&
            GpuParticleBucketSort.Digit(buckets, 1, true, At(9.5f), Vector3.Zero, Vector3.UnitZ) == 2 &&
            GpuParticleBucketSort.Digit(buckets, 1, true, At(30), Vector3.Zero, Vector3.UnitZ) == 0 &&
            GpuParticleBucketSort.Digit(buckets, 1, true, At(1), Vector3.Zero, Vector3.UnitZ) == 3 &&
            GpuParticleBucketSort.Digit(buckets, 1, false, At(10), Vector3.Zero, Vector3.UnitZ) == 4 &&
            GpuParticleBucketSort.Digit(buckets, 1, true, At(float.NaN), Vector3.Zero, Vector3.UnitZ) == 4, "Bucket digits");
        var cells = new uint[GpuParticleBucketSort.PlanWords];
        cells[0] = 1; cells[1] = 8; cells[2] = 2; cells[3] = 1;
        cells[4] = Bits(-2); cells[5] = Bits(-2); cells[6] = Bits(8);
        cells[7] = cells[8] = cells[9] = Bits(0.5f);
        for (var cell = 0; cell < 8; ++cell) cells[16 + cell] = (uint)(cell < 4 ? cell + 4 : cell - 4);
        Check(GpuParticleBucketSort.Digit(cells, 1, true, new Vector3(1, -1, 11), Vector3.Zero, Vector3.UnitZ) == 1 &&
            GpuParticleBucketSort.Digit(cells, 1, true, new Vector3(-5, -5, 0), Vector3.Zero, Vector3.UnitZ) == 4 &&
            GpuParticleBucketSort.Digit(cells, 1, true, new Vector3(9, 9, 99), Vector3.Zero, Vector3.UnitZ) == 3, "Cell digits");
        Check(GpuParticleBucketSort.Order([2, 0, 3, 0, 2, 1], 3).SequenceEqual(new uint[] { 1, 3, 5, 0, 4, 2 }), "Stable counting order");
        Check(GpuParticleBucketSort.Blocks(256) == 1 && GpuParticleBucketSort.Blocks(257) == 2 &&
            GpuParticleBucketSort.CountWords(300, 8) == 9 * 4, "Count buffer size");
        var random = new Random(226);
        var plan = new uint[GpuParticleBucketSort.PlanWords];
        plan[0] = 2; plan[1] = 64; plan[3] = 2; plan[10] = Bits(-300f); plan[11] = Bits(64f / 300f);
        var digits = new uint[5000];
        var keys = new float[5000];
        for (var slot = 0; slot < digits.Length; ++slot)
        {
            var position = new Vector3(random.Next(-10, 11), random.Next(-10, 11), random.Next(-10, 11));
            keys[slot] = -Vector3.Dot(position, position);
            digits[slot] = GpuParticleBucketSort.Digit(plan, 2, true, position, Vector3.Zero, Vector3.UnitZ);
        }
        var order = GpuParticleBucketSort.Order(digits, 64);
        var maxKey = float.NegativeInfinity;
        foreach (var slot in order)
        {
            Check(keys[slot] >= maxKey - 300f / 64f - 1e-3f, "Bucket order within one bucket width");
            maxKey = Math.Max(maxKey, keys[slot]);
        }
    }
}
