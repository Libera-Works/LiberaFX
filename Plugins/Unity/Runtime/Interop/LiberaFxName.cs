using System;
using System.Collections.Generic;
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

        internal LiberaFxName(string text, ulong id)
        {
            this.text = text;
            Id = id;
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
                return LiberaNative.libera_name_id(bytes, (ulong)Encoding.UTF8.GetByteCount(text));
        }
    }

    /// <summary>#593: the numbers of names that effects and the game share (World Field tags, Point Sets, slots, views) and that a
    /// component has as text. The texts can change at any time, so each frame compares them; only a list that changed is registered
    /// again.</summary>
    internal sealed class LiberaFxSharedNameList
    {
        private readonly List<string> texts = new List<string>();
        private bool read;

        /// <summary>The numbers, Count of them.</summary>
        internal ulong[] Numbers { get; private set; } = Array.Empty<ulong>();
        internal int Count { get; private set; }

        /// <summary>all: a number for every text, 0 for an empty one. Else the empty ones are left out, and there are at most `most`.</summary>
        internal LiberaFxSharedNameList Read(IReadOnlyList<string> source, bool all = false, int most = int.MaxValue)
        {
            var count = source?.Count ?? 0;
            var same = read && texts.Count == count;
            for (var index = 0; same && index < count; ++index) same = texts[index] == source[index];
            if (same) return this;
            read = true;
            texts.Clear();
            Count = 0;
            if (Numbers.Length < count) Numbers = new ulong[count];
            for (var index = 0; index < count; ++index)
            {
                texts.Add(source[index]);
                if (all || !string.IsNullOrEmpty(source[index]) && Count < most) Numbers[Count++] = Number(source[index]);
            }
            return this;
        }

        /// <summary>The tags of a World Field.</summary>
        internal LiberaFxSharedNameList ReadTags(IReadOnlyList<string> tags) => Read(tags, most: 64);

        /// <summary>A registered name with its number, for what keeps it: see Number.</summary>
        internal static LiberaFxName Name(string text) => new LiberaFxName(text, Number(text));

        /// <summary>Registers a name; 0 for no text, and for one that Core refuses. Takes a lock: not for every frame.</summary>
        internal static unsafe ulong Number(string text)
        {
            if (string.IsNullOrEmpty(text)) return 0;
            fixed (byte* bytes = LiberaFxPackageNames.Text(text, stackalloc byte[LiberaFxPackageNames.TextRoom], Encoding.UTF8))
                return LiberaNative.libera_shared_name(bytes, (ulong)Encoding.UTF8.GetByteCount(text));
        }
    }
}
