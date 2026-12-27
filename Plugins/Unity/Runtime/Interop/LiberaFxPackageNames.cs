using System;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using System.Text;

namespace LiberaFx.Unity
{
    /// <summary>#593: the texts that Core gives as UTF-8 and the game gets as strings, made once for a package, with their numbers. Every host that
    /// plays the same bytes shares them.</summary>
    internal sealed class LiberaFxPackageNames
    {
        private static readonly ConditionalWeakTable<byte[], LiberaFxPackageNames> Packages =
            new ConditionalWeakTable<byte[], LiberaFxPackageNames>();
        private static readonly ConditionalWeakTable<byte[], LiberaFxPackageNames>.CreateValueCallback Make =
            package => new LiberaFxPackageNames();

        private readonly Dictionary<uint, LiberaFxName> ports = new Dictionary<uint, LiberaFxName>();
        private readonly Dictionary<(ulong, ulong, uint), LiberaFxName> instancePorts = new Dictionary<(ulong, ulong, uint), LiberaFxName>();

        internal static LiberaFxPackageNames Of(byte[] package) => Packages.GetValue(package, Make);

        // Hosts can be used from more than one thread.
        internal bool Port(uint index, out LiberaFxName name)
        {
            lock (ports) return ports.TryGetValue(index, out name);
        }

        internal void AddPort(uint index, LiberaFxName name)
        {
            lock (ports) ports[index] = name;
        }

        internal bool InstancePort(byte[] template, uint index, out LiberaFxName name)
        {
            lock (instancePorts) return instancePorts.TryGetValue(Key(template, index), out name);
        }

        internal void AddInstancePort(byte[] template, uint index, LiberaFxName name)
        {
            lock (instancePorts) instancePorts[Key(template, index)] = name;
        }

        private static (ulong, ulong, uint) Key(byte[] template, uint index) =>
            (BitConverter.ToUInt64(template, 0), BitConverter.ToUInt64(template, 8), index);

        /// <summary>The room for a name on the stack: every name of 128 bytes fits, and most identities of assets.</summary>
        internal const int TextRoom = 400;

        /// <summary>A text as Core reads it, UTF-8 with a zero at its end: in the room when it fits, so that a call by name
        /// allocates nothing.</summary>
        internal static Span<byte> Text(string text, Span<byte> room, Encoding encoding)
        {
            var count = encoding.GetByteCount(text);
            if (count >= room.Length) room = new byte[count + 1];
            encoding.GetBytes(text, room);
            room[count] = 0;
            return room;
        }
    }
}
