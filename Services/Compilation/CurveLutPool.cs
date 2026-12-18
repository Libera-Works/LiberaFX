using System.Buffers.Binary;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Compilation;

/// <summary>
/// #270: the F-Curve tables of one program, written as its CLUT block (Runtime/BYTECODE.md). Equal tables are stored
/// once. Payload: empty, or u32 table count, u32 pool words, 32-byte records (f32 time min, f32 steps per second,
/// f32 unit, f32 bias, u32 samples, u32 bits, u32 first pool word, u32 flags (1: step markers follow the levels)), then
/// the pool of packed samples.
/// </summary>
public sealed class CurveLutPool
{
    public const int RecordSize = 32;

    private readonly List<GpuCurveTable> _tables = [];
    private readonly List<int> _firstWords = [];
    private readonly List<uint> _pool = [];

    public int Count => _tables.Count;

    /// <summary>The table index of <paramref name="lut"/>, adding it when no equal table is stored yet.</summary>
    public uint Add(GpuCurveTable lut)
    {
        for (var index = 0; index < _tables.Count; index++)
            if (Same(_tables[index], lut)) return (uint)index;
        _tables.Add(lut);
        _firstWords.Add(_pool.Count);
        _pool.AddRange(lut.Words);
        return (uint)(_tables.Count - 1);
    }

    public byte[] ToBytes()
    {
        if (_tables.Count == 0) return [];
        var bytes = new byte[8 + _tables.Count * RecordSize + _pool.Count * 4];
        BinaryPrimitives.WriteUInt32LittleEndian(bytes, (uint)_tables.Count);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(4), (uint)_pool.Count);
        for (var index = 0; index < _tables.Count; index++)
        {
            var lut = _tables[index];
            var record = bytes.AsSpan(8 + index * RecordSize);
            BinaryPrimitives.WriteSingleLittleEndian(record, lut.TimeMin);
            BinaryPrimitives.WriteSingleLittleEndian(record[4..], lut.StepsPerSecond);
            BinaryPrimitives.WriteSingleLittleEndian(record[8..], lut.Unit);
            BinaryPrimitives.WriteSingleLittleEndian(record[12..], lut.Bias);
            BinaryPrimitives.WriteUInt32LittleEndian(record[16..], (uint)lut.Samples);
            BinaryPrimitives.WriteUInt32LittleEndian(record[20..], (uint)lut.Bits);
            BinaryPrimitives.WriteUInt32LittleEndian(record[24..], (uint)_firstWords[index]);
            BinaryPrimitives.WriteUInt32LittleEndian(record[28..], lut.Steps ? 1u : 0u);
        }
        var pool = bytes.AsSpan(8 + _tables.Count * RecordSize);
        for (var word = 0; word < _pool.Count; word++) BinaryPrimitives.WriteUInt32LittleEndian(pool[(word * 4)..], _pool[word]);
        return bytes;
    }

    private static bool Same(GpuCurveTable a, GpuCurveTable b) =>
        BitConverter.SingleToUInt32Bits(a.TimeMin) == BitConverter.SingleToUInt32Bits(b.TimeMin) &&
        BitConverter.SingleToUInt32Bits(a.StepsPerSecond) == BitConverter.SingleToUInt32Bits(b.StepsPerSecond) &&
        BitConverter.SingleToUInt32Bits(a.Unit) == BitConverter.SingleToUInt32Bits(b.Unit) &&
        BitConverter.SingleToUInt32Bits(a.Bias) == BitConverter.SingleToUInt32Bits(b.Bias) &&
        a.Samples == b.Samples && a.Bits == b.Bits && a.Steps == b.Steps && a.Words.AsSpan().SequenceEqual(b.Words);
}
