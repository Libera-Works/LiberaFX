using System.Numerics;

namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #226 the CPU twin of the Cells / Buckets kernels of gpu-particle-sort (Clear, Digits, Offsets, Bases, Scatter;
/// docs/design/particle-sort-methods.md §5). The plan is the 528 words Core's particleSortPlan writes
/// (libera_gpu_particle_sort_plan): method, digits, cells per axis, mode, box min, 1 / cell size, key min, key scale
/// and the cell ranks from word 16. The order is a stable counting sort by digit over slot index; dead slots and
/// non-finite positions take the last digit.
/// </summary>
public static class GpuParticleBucketSort
{
    public const int PlanWords = 528, BlockSlots = 256;

    /// <summary>The Digits kernel for one slot (alive or not).</summary>
    public static uint Digit(IReadOnlyList<uint> plan, uint mode, bool alive, Vector3 position, Vector3 camera, Vector3 forward)
    {
        var digits = plan[1];
        if (!alive) return digits;
        if (plan[0] == 1)
        {
            var n = plan[2];
            var boxMin = new Vector3(F(plan[4]), F(plan[5]), F(plan[6]));
            var inverse = new Vector3(F(plan[7]), F(plan[8]), F(plan[9]));
            var scaled = (position - boxMin) * inverse;
            if (!float.IsFinite(scaled.X) || !float.IsFinite(scaled.Y) || !float.IsFinite(scaled.Z)) return digits;
            var last = (float)(n - 1);
            uint Lane(float value) => (uint)Math.Clamp(MathF.Floor(value), 0f, last);
            return plan[16 + (int)(Lane(scaled.X) + n * (Lane(scaled.Y) + n * Lane(scaled.Z)))];
        }
        var d = position - camera;
        var key = mode == 1 ? -Vector3.Dot(d, forward) : -Vector3.Dot(d, d);
        var bucket = MathF.Floor((key - F(plan[10])) * F(plan[11]));
        return float.IsFinite(bucket) ? (uint)Math.Clamp(bucket, 0f, digits - 1f) : digits;
    }

    /// <summary>The slots in draw order (Clear, Offsets, Bases, Scatter): ascending digit, slot order inside a digit.</summary>
    public static uint[] Order(IReadOnlyList<uint> digit, uint digits)
    {
        var counts = new uint[digits + 2];
        foreach (var d in digit) ++counts[d + 1];
        for (var i = 1; i < counts.Length; ++i) counts[i] += counts[i - 1];
        var order = new uint[digit.Count];
        for (var slot = 0u; slot < digit.Count; ++slot) order[counts[digit[(int)slot]]++] = slot;
        return order;
    }

    /// <summary>The Counts buffer the kernels need: (digits + 1) x (blocks + 2) words.</summary>
    public static uint CountWords(uint capacity, uint digits) => (digits + 1) * (Blocks(capacity) + 2);

    /// <summary>Blocks of 256 slots (Pass.x of the Cells / Buckets kernels).</summary>
    public static uint Blocks(uint capacity) => (capacity + BlockSlots - 1) / BlockSlots;

    private static float F(uint bits) => BitConverter.UInt32BitsToSingle(bits);
}
