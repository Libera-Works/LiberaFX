using System.Runtime.InteropServices;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

/// <summary>The fields and the Point Sets of an effect as Core packs them for the graphics card.</summary>
internal static class VelaFields
{
    private const uint Magic = 0x3146574C;

    /// <summary>After half a second of the effect; null when it has none, or when nothing reads them.</summary>
    public static uint[]? Of(byte[] package)
    {
        var path = PreviewNativeLibrary.ResolveLibraryPath();
        using var native = new BakeHost(path);
        var host = native.Create(package);
        try
        {
            native.RunTo(host, 0.5);
            var data = Marshal.GetDelegateForFunctionPointer<GpuData>(NativeLibrary.GetExport(NativeLibrary.Load(path), "libera_spawnable_host_world_field_gpu_data"));
            if (data(host, new byte[16], 0, -1, null, 0, out var size) != 0 || size < 32) return null;
            var words = new uint[size];
            if (data(host, new byte[16], 0, -1, words, size, out _) != 0) throw new InvalidOperationException("The data of the fields did not come.");
            return words[0] == Magic && (Fields(words) > 0 || PointSets(words) > 0) ? words : null;
        }
        finally { native.Release(host); }
    }

    public static uint Fields(uint[] words) => words[1];

    /// <summary>What a read of a row meets, from the data itself: the answer that the converter must have given.</summary>
    public static GpuFieldKinds Kinds(uint[] words, uint row)
    {
        var at = 32 + row * 24;
        if (words[at] == 5)
        {
            var kinds = GpuFieldKinds.Composite | Kinds(words, words[at + 6]);
            for (var step = 0; step < words[at + 4]; ++step)
            {
                var (op, b, weight) = (words[words[at + 5] + step * 4] & 255, words[words[at + 5] + step * 4 + 1], words[words[at + 5] + step * 4 + 2]);
                kinds |= Kinds(words, b);
                if (op == 5) kinds |= GpuFieldKinds.Carry;
                else if (weight != uint.MaxValue) kinds |= Kinds(words, weight);
            }
            return kinds;
        }
        return words[at] switch
        {
            1 => words[at + 1] == 1 ? GpuFieldKinds.Ribbon : GpuFieldKinds.Points,
            2 or 3 => GpuFieldKinds.Published, 4 => GpuFieldKinds.Shapes, 6 => GpuFieldKinds.Procedural, 7 => GpuFieldKinds.Simulation, 8 => GpuFieldKinds.Fluid, 9 => GpuFieldKinds.Sdf,
            var kind => throw new InvalidOperationException($"A kind of World Field that the test does not know: {kind}.")
        };
    }

    public static uint PointSets(uint[] words) => words[26] is > 0 and var block && block < words.Length ? words[block] : 0;

    /// <summary>What an engine gives while it plays, so that no effect alone has it: captured points with colours, shapes with channels, a hot fluid. Three fields; <paramref name="turn"/> says which comes first.</summary>
    public static uint[] HandMade(int turn)
    {
        var words = new List<uint>(new uint[32 + 3 * 24]);
        void Set(int at, params float[] values) { for (var i = 0; i < values.Length; ++i) words[at + i] = BitConverter.SingleToUInt32Bits(values[i]); }
        void Add(params float[] values) => words.AddRange(values.Select(BitConverter.SingleToUInt32Bits));
        (words[0], words[1]) = (Magic, 3);
        foreach (var rows in new[] { 2, 14 }) Set(rows, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0);
        int At(int field) => 32 + (field + turn) % 3 * 24;
        var random = new Random(5);
        float Near() => (float)(random.NextDouble() * 7.9 - 3.95);

        // Points in a grid of 4 x 4 x 4 cells, 2 wide; every other one is captured.
        var points = Enumerable.Range(0, 64).Select(_ => (X: Near(), Y: Near(), Z: Near())).ToArray();
        static int Cell(float value) => (int)MathF.Floor((value + 4) / 2);
        var cells = points.Select((point, index) => (Cell: Cell(point.Z) * 16 + Cell(point.Y) * 4 + Cell(point.X), Index: index)).OrderBy(item => item.Cell).ToArray();
        var d = At(0);
        (words[d], words[d + 2], words[d + 4], words[d + 5]) = (1, 1, 64, (uint)words.Count);
        Set(d + 3, 3);
        foreach (var point in points) { Add(point.X, point.Y, point.Z); words.Add((uint)random.Next() | 0x01010101); }
        words[d + 6] = (uint)words.Count;
        for (var cell = 0; cell <= 64; ++cell) words.Add((uint)cells.Count(item => item.Cell < cell));
        words[d + 7] = (uint)words.Count;
        words.AddRange(cells.Select(item => (uint)item.Index));
        Set(d + 8, -4, -4, -4, 2);
        (words[d + 12], words[d + 13], words[d + 14], words[d + 16]) = (4, 4, 4, (uint)words.Count);
        Set(d + 17, 7.5f);
        for (var index = 0; index < 64; ++index) { words.Add(index % 2 == 0 ? (uint)index / 2 + 1 : uint.MaxValue); Add(index * 0.1f); }

        // A sphere, a capsule and a box that move, each with four channels.
        d = At(1);
        (words[d], words[d + 4], words[d + 5]) = (4, 3, (uint)words.Count);
        Set(d + 3, 4);
        Set(d + 19, 1.5f);
        for (var shape = 0; shape < 3; ++shape)
            Add(shape - 1, 0.5f * shape, -0.25f, shape, 1, 0, 0, 0.5f, 0, 1, 0, 0.75f, 0, 0, 1, 1, 0.5f + shape, -1, 2, 2, 0.1f + shape, 0.2f, 0.3f, 0.4f);

        // A fluid of 4 x 4 x 4 cells, 2 wide, that has density and temperature in one number.
        d = At(2);
        (words[d], words[d + 4], words[d + 5]) = (8, 1, (uint)words.Count);
        Set(d + 3, 4);
        Set(d + 19, 1);
        var fluid = words.Count;
        Add(0.5f, 0, 0, 2, 0, 0.5f, 0, 2, 0, 0, 0.5f, 2, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0);
        (words[fluid + 12], words[fluid + 13], words[fluid + 14], words[fluid + 15], words[fluid + 19]) = (4, 4, 4, (uint)words.Count, 1);
        for (var cell = 0; cell < 64; ++cell) { Add(Near(), Near(), Near()); words.Add(0x40000000 | (uint)random.Next(0x3000, 0x4200) << 15 | (uint)random.Next(0x3000, 0x4a00)); }
        return [.. words];
    }

    /// <summary>The data with four own columns, and with bones, on every Point Set.</summary>
    public static uint[] WithColumns(uint[] source)
    {
        var words = source.ToList();
        var (block, random) = ((int)source[26], new Random(6));
        uint Here() => (uint)(words.Count - block);
        void Add(double value) => words.Add(BitConverter.SingleToUInt32Bits((float)value));
        for (var set = 0; set < source[block]; ++set)
        {
            var header = block + 1 + set * 26;
            var (points, table) = ((int)source[header], words.Count + 1);
            words[header + 24] = Here();
            words.AddRange([4, 0, 0, 0, 0]);
            for (var column = 0; column < 4; ++column)
            {
                words[table + column] = Here();
                for (var value = 0; value < points * 4; ++value) Add(random.NextDouble() * 4 - 1);
            }
            if ((words[header + 11] & 2) != 0) continue;
            words[header + 11] |= 2;
            words[header + 12] = Here();
            for (var point = 0; point < points; ++point) words.AddRange([0u | 1u << 16, 2u | 1u << 16]);
            words[header + 13] = Here();
            for (var point = 0; point < points; ++point) foreach (var weight in new[] { 0.5, 0.25, 0.25, 0.0 }) Add(weight);
            words[header + 14] = Here();
            for (var bone = 0; bone < 3; ++bone) foreach (var value in new[] { 1, 0.1 * bone, 0, 0.5 * bone, -0.1 * bone, 1, 0, 0.25, 0, 0, 1, -0.5 * bone }) Add(value);
        }
        return [.. words];
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GpuData(ulong host, byte[] container, ulong instanceId, int step, uint[]? output, uint capacity, out uint words);
}
