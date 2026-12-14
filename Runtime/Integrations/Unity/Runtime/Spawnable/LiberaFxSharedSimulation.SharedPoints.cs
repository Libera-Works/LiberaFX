using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #201 Shared Point Sets (docs/design/shared-point-sets.md §8): publishers (Libera Point Source) put points under a
    // shared name in the shared effect world; the next frame hands them to every effect that reads the name. #203 stage
    // C: a name effects read that nothing publishes for a second is warned about once (a dangling read).
    internal sealed unsafe partial class LiberaFxSharedSimulation
    {
        private const int DanglingPatience = 60, DanglingEvery = 30;
        private long advances;
        private readonly Dictionary<string, long> danglingSince = new Dictionary<string, long>();
        private readonly HashSet<string> danglingWarned = new HashSet<string>();
        private readonly HashSet<string> danglingNow = new HashSet<string>();

        // Unity world positions (the world's basis); values: count x attribute count x 4 floats. count 0 leaves the name.
        internal static bool SetSharedPoints(ulong publisher, string name, IReadOnlyList<Vector3> points, IReadOnlyList<string> attributes, float[] values)
        {
            if (string.IsNullOrEmpty(name) || points == null) return false;
            var attributeCount = attributes?.Count ?? 0;
            if ((values?.Length ?? 0) != points.Count * attributeCount * 4) return false;
            var owner = Ensure();
            if (owner.world == 0) return false;
            var positions = new double[points.Count * 3];
            var ids = new ulong[points.Count];
            for (var index = 0; index < points.Count; ++index)
            {
                positions[index * 3] = points[index].x;
                positions[index * 3 + 1] = points[index].y;
                positions[index * 3 + 2] = points[index].z;
                ids[index] = (ulong)index;
            }
            var text = Utf8(name);
            return WithTags(attributes ?? Array.Empty<string>(), (pointers, used) =>
            {
                if (used != attributeCount) return NativeResult.InvalidArgument; // an empty attribute name
                fixed (byte* nameBytes = text)
                fixed (double* p = positions)
                fixed (ulong* i = ids)
                fixed (IntPtr* a = pointers)
                fixed (float* v = values)
                    return SharedPointsNative.libera_effect_world_set_shared_points(owner.world, publisher, nameBytes, p, i,
                        (uint)points.Count, a, (uint)used, v, ref owner.basis);
            }) == NativeResult.Ok;
        }

        internal static void RemoveSharedPointPublisher(ulong publisher)
        {
            if (instance && instance.world != 0) SharedPointsNative.libera_effect_world_remove_shared_point_publisher(instance.world, publisher);
        }

        internal static bool SharedPointStats(string name, out LiberaSharedPointStats stats)
        {
            stats = default;
            if (!instance || instance.world == 0 || string.IsNullOrEmpty(name)) return false;
            var native = new NativeSharedPointStats { structSize = (uint)Marshal.SizeOf<NativeSharedPointStats>() };
            var text = Utf8(name);
            fixed (byte* nameBytes = text)
                if (SharedPointsNative.libera_effect_world_shared_point_stats(instance.world, nameBytes, ref native) != NativeResult.Ok) return false;
            stats = new LiberaSharedPointStats
            {
                publishers = (long)native.publishers, points = (long)native.points, rejectedPublishers = (long)native.rejectedPublishers,
                droppedPoints = (long)native.droppedPoints, missingAttributes = (long)native.missingAttributes, readers = (long)native.readers
            };
            return true;
        }

        // The shared names effects read at the last Libera frame that nothing publishes.
        internal static List<string> DanglingSharedReads()
        {
            var names = new List<string>();
            if (!instance || instance.world == 0) return names;
            if (SharedPointsNative.libera_effect_world_dangling_shared_reads(instance.world, out var count) != NativeResult.Ok) return names;
            var buffer = new byte[520];
            for (uint index = 0; index < count; ++index)
                fixed (byte* data = buffer)
                    if (SharedPointsNative.libera_effect_world_dangling_shared_read(instance.world, index, data, (uint)buffer.Length, out var length) == NativeResult.Ok)
                        names.Add(Encoding.UTF8.GetString(buffer, 0, (int)Math.Min(length, (uint)buffer.Length - 1)));
            return names;
        }

        // After each advance: twice a second, warn once about names dangling for DanglingPatience advances.
        private void ReportDanglingReads()
        {
            if (++advances % DanglingEvery != 0) return;
            danglingNow.Clear();
            foreach (var name in DanglingSharedReads())
            {
                danglingNow.Add(name);
                if (!danglingSince.TryGetValue(name, out var since)) danglingSince[name] = since = advances;
                if (advances - since >= DanglingPatience && danglingWarned.Add(name))
                    Debug.LogWarning($"LIBERA FX: effects read the shared Point Set name '{name}', but nothing publishes it. " +
                                     "Put a Libera Point Source with that shared name on the object that owns the points.");
            }
            var gone = new List<string>();
            foreach (var name in danglingSince.Keys) if (!danglingNow.Contains(name)) gone.Add(name);
            foreach (var name in gone)
            {
                danglingSince.Remove(name);
                danglingWarned.Remove(name);
            }
        }

        private static byte[] Utf8(string text)
        {
            var bytes = Encoding.UTF8.GetBytes(text);
            Array.Resize(ref bytes, bytes.Length + 1);
            return bytes;
        }
    }
}
