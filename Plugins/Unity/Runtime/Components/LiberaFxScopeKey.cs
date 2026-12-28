using System;
using System.Buffers.Binary;

namespace LiberaFx.Unity
{
    /// <summary>#593: the 16 bytes of a template's id (big-endian, as Core gives them) as a value.</summary>
    internal readonly struct LiberaFxTemplateKey : IEquatable<LiberaFxTemplateKey>
    {
        private readonly ulong high, low;

        internal LiberaFxTemplateKey(byte[] id)
        {
            if (id == null || id.Length != 16)
                throw new InvalidOperationException("Native container GUID must contain exactly 16 bytes.");
            high = BinaryPrimitives.ReadUInt64BigEndian(id);
            low = BinaryPrimitives.ReadUInt64BigEndian(id.AsSpan(8));
        }

        internal LiberaFxTemplateKey(Guid id)
        {
            Span<byte> bytes = stackalloc byte[16];
            id.TryWriteBytes(bytes); // the first three groups are little-endian
            high = (ulong)BinaryPrimitives.ReadUInt32LittleEndian(bytes) << 32 |
                (ulong)BinaryPrimitives.ReadUInt16LittleEndian(bytes.Slice(4)) << 16 |
                BinaryPrimitives.ReadUInt16LittleEndian(bytes.Slice(6));
            low = BinaryPrimitives.ReadUInt64BigEndian(bytes.Slice(8));
        }

        public bool Equals(LiberaFxTemplateKey other) => high == other.high && low == other.low;
        public override bool Equals(object other) => other is LiberaFxTemplateKey key && Equals(key);
        public override int GetHashCode() => HashCode.Combine(high, low);

        /// <summary>For messages: small letters with dashes.</summary>
        public override string ToString()
        {
            var digits = high.ToString("x16") + low.ToString("x16");
            return digits.Substring(0, 8) + "-" + digits.Substring(8, 4) + "-" + digits.Substring(12, 4) + "-" +
                digits.Substring(16, 4) + "-" + digits.Substring(20);
        }
    }
}
