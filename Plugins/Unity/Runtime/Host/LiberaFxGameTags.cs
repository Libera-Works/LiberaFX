using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #289 (docs/design/instance-tags-and-time.md): game tags. They are the team's game rules, never the effect tags
    /// of World Fields: plain strings; a query tag "Battle" matches "Battle" and "Battle.Enemy". An effect's tags are
    /// its asset's Game Tags plus the component's Game Tags, given when it starts playing. These operations act on
    /// every playing LiberaFxEffect the query matches: Hide (it draws nothing; its simulation goes on),
    /// HideAndFreeze (also no effect time passes), Show (undoes both), Stop (with an optional Signal name: an effect
    /// with an input Signal of that name gets it once and ends itself; any other, or an empty name, is stopped at once
    /// and its resources released) and Find. LIBERA FX makes no game judgment: the game picks the operation per tag.
    /// Main thread.
    /// </summary>
    public static class LiberaFxGameTags
    {
        /// <summary>What a Stop did: matched instances, those stopped at once, those sent the Signal.</summary>
        public struct StopResult
        {
            public int matched, killed, signalled;
        }

        public static int Hide(string[] tags, bool matchAll = false, string[] exclude = null) =>
            Apply(tags, matchAll, exclude, Operation.Hide);

        public static int HideAndFreeze(string[] tags, bool matchAll = false, string[] exclude = null) =>
            Apply(tags, matchAll, exclude, Operation.HideAndFreeze);

        public static int Show(string[] tags, bool matchAll = false, string[] exclude = null) =>
            Apply(tags, matchAll, exclude, Operation.Show);

        public static StopResult Stop(string[] tags, string signal = null, bool matchAll = false, string[] exclude = null)
        {
            var result = new StopResult();
            using (var query = new Query(tags, matchAll, exclude))
            {
                var name = string.IsNullOrEmpty(signal) ? null : Utf8(signal);
                foreach (var component in Matching(query))
                {
                    ++result.matched;
                    var host = component.GameTagHost;
                    if (StopOne(host, name, out var outcome) != NativeResult.Ok) continue;
                    if (outcome == 1) ++result.signalled;
                    if (outcome == 0)
                    {
                        ++result.killed;
                        component.ReleaseStoppedPlayback(host); // its GPU buffers and render scopes too, now
                    }
                }
            }
            return result;
        }

        /// <summary>Every playing component the query matches.</summary>
        public static List<LiberaFxEffect> Find(string[] tags, bool matchAll = false, string[] exclude = null)
        {
            using (var query = new Query(tags, matchAll, exclude))
                return Matching(query);
        }

        // ---- engine side ----

        /// <summary>Stops one effect; name (UTF-8 with its zero, null = at once). outcome: 0 stopped at once, 1 got the Signal,
        /// 2 had it already.</summary>
        internal static unsafe NativeResult StopOne(NativeSpawnableHost host, byte[] name, out uint outcome)
        {
            fixed (byte* text = name)
                return Native.libera_spawnable_host_apply_game_tag_operation(host.RuntimeHandle, (uint)Operation.Stop, text, out outcome);
        }

        /// <summary>The LIBERA_GAME_STATE_* flags of an effect, 0 while they cannot be read.</summary>
        internal static uint GameState(NativeSpawnableHost host) =>
            Native.libera_spawnable_host_game_state(host.RuntimeHandle, out var flags) == NativeResult.Ok ? flags : 0;

        private enum Operation : uint { Hide = 0, HideAndFreeze = 1, Show = 2, Stop = 3 }

        private static readonly HashSet<LiberaFxEffect> playing = new HashSet<LiberaFxEffect>();
        private static readonly HashSet<Transform> hiddenOwners = new HashSet<Transform>();
        private static readonly List<LiberaFxEffect> gone = new List<LiberaFxEffect>();
        private static int hiddenFrame = -1;

        internal static void Register(LiberaFxEffect component)
        {
            playing.Add(component);
            hiddenFrame = -1;
        }

        internal static void Forget(LiberaFxEffect component)
        {
            playing.Remove(component);
            hiddenFrame = -1;
        }

        /// <summary>Whether the game hides the effect owning this transform (it or a parent), read from Core once a frame.</summary>
        internal static bool HiddenByGame(Transform owner)
        {
            if (playing.Count == 0) return false;
            if (hiddenFrame != Time.frameCount) ReadHidden();
            if (hiddenOwners.Count == 0) return false;
            for (var node = owner; node; node = node.parent)
                if (hiddenOwners.Contains(node)) return true;
            return false;
        }

        private static void ReadHidden()
        {
            hiddenFrame = Time.frameCount;
            hiddenOwners.Clear();
            foreach (var component in playing)
            {
                var host = component ? component.GameTagHost : null;
                if (host == null) { gone.Add(component); continue; }
                try
                {
                    if (Native.libera_spawnable_host_game_state(host.RuntimeHandle, out var flags) == NativeResult.Ok && (flags & 1u) != 0)
                        hiddenOwners.Add(component.transform);
                }
                catch (ObjectDisposedException) { gone.Add(component); }
            }
            foreach (var entry in gone) playing.Remove(entry);
            gone.Clear();
        }

        private static int Apply(string[] tags, bool matchAll, string[] exclude, Operation operation)
        {
            var count = 0;
            using (var query = new Query(tags, matchAll, exclude))
                foreach (var component in Matching(query))
                {
                    unsafe
                    {
                        if (Native.libera_spawnable_host_apply_game_tag_operation(component.GameTagHost.RuntimeHandle,
                                (uint)operation, null, out _) == NativeResult.Ok)
                            ++count;
                    }
                }
            hiddenFrame = -1;
            return count;
        }

        private static List<LiberaFxEffect> Matching(Query query)
        {
            var found = new List<LiberaFxEffect>();
            foreach (var component in playing)
            {
                var host = component ? component.GameTagHost : null;
                if (host == null) { gone.Add(component); continue; }
                try
                {
                    if (Native.libera_spawnable_host_matches_game_tags(host.RuntimeHandle, ref query.native, out var matches) == NativeResult.Ok && matches != 0)
                        found.Add(component);
                }
                catch (ObjectDisposedException) { gone.Add(component); }
            }
            foreach (var entry in gone) playing.Remove(entry);
            gone.Clear();
            return found;
        }

        internal static byte[] Utf8(string text)
        {
            var bytes = Encoding.UTF8.GetBytes(text);
            Array.Resize(ref bytes, bytes.Length + 1);
            return bytes;
        }

        // Pinned UTF-8 copies of the query's strings for one call.
        private sealed class Query : IDisposable
        {
            internal TagQuery native;
            private readonly List<GCHandle> pins = new List<GCHandle>();

            internal Query(string[] tags, bool matchAll, string[] exclude)
            {
                native.tags = Container(tags);
                native.matchAll = matchAll ? 1u : 0u;
                native.exclude = Container(exclude);
            }

            private TagContainer Container(string[] values)
            {
                if (values == null || values.Length == 0) return default;
                var pointers = new IntPtr[values.Length];
                for (var i = 0; i < values.Length; ++i)
                {
                    var pin = GCHandle.Alloc(Utf8(values[i] ?? string.Empty), GCHandleType.Pinned);
                    pins.Add(pin);
                    pointers[i] = pin.AddrOfPinnedObject();
                }
                var array = GCHandle.Alloc(pointers, GCHandleType.Pinned);
                pins.Add(array);
                return new TagContainer { tags = array.AddrOfPinnedObject(), count = (uint)values.Length };
            }

            public void Dispose()
            {
                foreach (var pin in pins) pin.Free();
                pins.Clear();
            }
        }

        [StructLayout(LayoutKind.Sequential)]
        internal struct TagContainer
        {
            public IntPtr tags;
            public uint count;
        }

        [StructLayout(LayoutKind.Sequential)]
        internal struct TagQuery
        {
            public TagContainer tags;
            public uint matchAll;
            public TagContainer exclude;
        }

        internal static unsafe class Native
        {
#if UNITY_IOS && !UNITY_EDITOR
            private const string Library = "__Internal";
#else
            private const string Library = "liberafx_native";
#endif
            [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
            internal static extern NativeResult libera_spawnable_host_set_game_tags(ulong host, ref TagContainer tags);
            [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
            internal static extern NativeResult libera_spawnable_host_matches_game_tags(ulong host, ref TagQuery query, out uint matches);
            [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
            internal static extern NativeResult libera_spawnable_host_apply_game_tag_operation(ulong host, uint operation, byte* signal, out uint outcome);
            [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
            // flags: 1 hidden, 2 frozen, 4 display hidden, 8 stopped, 16 ending, 32 finished (LIBERA_GAME_STATE_*).
            internal static extern NativeResult libera_spawnable_host_game_state(ulong host, out uint flags);
        }

        // The component's creation tags (before its first advance).
        internal static NativeResult SetTags(NativeInstance.NativeSpawnableHostBase host, string[] tags)
        {
            using (var query = new Query(tags, false, null))
                return Native.libera_spawnable_host_set_game_tags(host.RuntimeHandle, ref query.native.tags);
        }
    }
}
