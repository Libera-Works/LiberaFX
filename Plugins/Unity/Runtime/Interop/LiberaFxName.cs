using System;
using System.Text;

namespace LiberaFx.Unity
{
    /// <summary>#593: the name of a property or a Signal with its number, for calls that come every frame. Make it once, for example
    /// in a static readonly field: the number needs no effect and is the same for every effect. A default one is "no name", like an
    /// empty text.</summary>
    public readonly struct LiberaFxName : IEquatable<LiberaFxName>
    {
        private readonly string text;

        /// <summary>The name for the log. Empty for "no name".</summary>
        public string Text => text ?? string.Empty;

        /// <summary>The number that LIBERA FX compares; 0 for "no name". Do not save it: a later version can have another one.</summary>
        public ulong Id { get; }

        public LiberaFxName(string text)
        {
            this.text = text;
            Id = string.IsNullOrEmpty(text) ? 0 : Number(text);
        }

        public bool Equals(LiberaFxName other) => Id == other.Id;
        public override bool Equals(object other) => other is LiberaFxName name && Equals(name);
        public override int GetHashCode() => Id.GetHashCode();
        public override string ToString() => Text;
        public static bool operator ==(LiberaFxName a, LiberaFxName b) => a.Id == b.Id;
        public static bool operator !=(LiberaFxName a, LiberaFxName b) => a.Id != b.Id;

        // Core has the calculation; the text goes there without an allocation.
        private static unsafe ulong Number(string text)
        {
            fixed (byte* bytes = LiberaFxPackageNames.Text(text, stackalloc byte[LiberaFxPackageNames.TextRoom], Encoding.UTF8))
                return Native.libera_name_id(bytes, (ulong)Encoding.UTF8.GetByteCount(text));
        }
    }
}
