namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #168 the CPU twin of the gpu-particle-sort kernels (Runtime/Shared/Shaders/GpuParticleSort, docs/design/particle-sort.md):
/// the same binary32 keys, the same sortable bits and the same bitonic network, so tests can check the order the
/// engines' GPU sort produces without a GPU. Dead slots and the padding past the capacity sort last; ties keep
/// ascending slot index. Modes are the package's numbers: 1 view depth, 2 distance, 3 oldest first, 4 youngest first.
/// </summary>
public static class GpuParticleSort
{
    /// <summary>The table size the engines allocate and dispatch: the next power of two at or above capacity.</summary>
    public static uint TableSize(uint capacity) => capacity <= 1 ? 1u : 1u << (32 - System.Numerics.BitOperations.LeadingZeroCount(capacity - 1));

    /// <summary>Float bits that compare as unsigned in the float's order (LiberaGpuSortBits).</summary>
    public static uint SortBits(float value)
    {
        var bits = BitConverter.SingleToUInt32Bits(value);
        return (bits & 0x80000000u) != 0 ? ~bits : bits | 0x80000000u;
    }

    /// <summary>The Keys kernel for one live slot: position (effect space, from the Render Graph), age, camera position and forward.</summary>
    public static uint Key(uint mode, System.Numerics.Vector3 position, float age, System.Numerics.Vector3 camera, System.Numerics.Vector3 forward)
    {
        var key = 0f;
        if (mode is 1 or 2)
        {
            var d = position - camera;
            key = mode == 1 ? -System.Numerics.Vector3.Dot(d, forward) : -System.Numerics.Vector3.Dot(d, d);
        }
        else if (mode == 3) key = -age;
        else if (mode == 4) key = age;
        return float.IsFinite(key) ? SortBits(key) : 0xff800000u;
    }

    /// <summary>
    /// The slots in draw order (live ones first, then dead), as the Keys and Step kernels leave them. keys holds one
    /// key per slot (see <see cref="Key"/>) and alive whether the slot is live.
    /// </summary>
    public static uint[] Order(IReadOnlyList<uint> keys, IReadOnlyList<bool> alive)
    {
        var capacity = (uint)keys.Count;
        var size = TableSize(capacity);
        var table = new (uint Key, uint Slot)[size];
        for (var i = 0u; i < size; ++i)
            table[i] = (i < capacity && alive[(int)i] ? keys[(int)i] : 0xffffffffu, i);
        for (var k = 2u; k <= size; k <<= 1)
            for (var j = k >> 1; j > 0; j >>= 1)
                for (var i = 0u; i < size; ++i)
                {
                    var partner = i ^ j;
                    if (partner <= i) continue;
                    var a = table[i];
                    var b = table[partner];
                    var ascending = (i & k) == 0;
                    var bBeforeA = b.Key < a.Key || (b.Key == a.Key && b.Slot < a.Slot);
                    if (ascending == bBeforeA) (table[i], table[partner]) = (b, a);
                }
        return table.Where(entry => entry.Slot < capacity).Select(entry => entry.Slot).ToArray();
    }

    /// <summary>The number of Step dispatches for a table size: log2(size) * (log2(size) + 1) / 2.</summary>
    public static int StepCount(uint size)
    {
        var log = System.Numerics.BitOperations.Log2(size);
        return log * (log + 1) / 2;
    }
}
