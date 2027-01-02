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
                var name = new LiberaFxName(signal);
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

        /// <summary>Stops one effect; no name: at once. outcome: 0 stopped at once, 1 got the Signal,
        /// 2 had it already.</summary>
        internal static NativeResult StopOne(NativeSpawnableHost host, LiberaFxName name, out uint outcome) =>
            LiberaNative.libera_spawnable_host_stop_with_signal_by_id(host.RuntimeHandle, name.Id, out outcome);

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

        /// <summary>Whether the effect owning this transform (it or a parent) is hidden, by the game or by an Effect Warmup that goes on (#630), read from Core once a frame.</summary>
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
                    if (LiberaNative.libera_spawnable_host_game_state(host.RuntimeHandle, out var flags) == NativeResult.Ok &&
                        (flags & LiberaNative.LIBERA_GAME_STATE_DISPLAY_HIDDEN) != 0)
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
                        if (LiberaNative.libera_spawnable_host_apply_game_tag_operation(component.GameTagHost.RuntimeHandle,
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
                    if (query.Matches(host)) found.Add(component);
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
        private sealed unsafe class Query : IDisposable
        {
            private NativeTagQuery native;
            private readonly List<GCHandle> pins = new List<GCHandle>();

            internal Query(string[] tags, bool matchAll, string[] exclude)
            {
                native.tags = Container(tags);
                native.matchAll = matchAll ? 1u : 0u;
                native.exclude = Container(exclude);
            }

            private NativeTagContainer Container(string[] values)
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
                return new NativeTagContainer { tags = (byte**)array.AddrOfPinnedObject(), count = (uint)values.Length };
            }

            internal bool Matches(NativeInstance.NativeSpawnableHostBase host)
            {
                fixed (NativeTagQuery* query = &native)
                    return LiberaNative.libera_spawnable_host_matches_game_tags(host.RuntimeHandle, query, out var matches) == NativeResult.Ok &&
                        matches != 0;
            }

            internal NativeResult SetTags(NativeInstance.NativeSpawnableHostBase host)
            {
                fixed (NativeTagQuery* query = &native) return LiberaNative.libera_spawnable_host_set_game_tags(host.RuntimeHandle, &query->tags);
            }

            public void Dispose()
            {
                foreach (var pin in pins) pin.Free();
                pins.Clear();
            }
        }

        // The component's creation tags (before its first advance).
        internal static NativeResult SetTags(NativeInstance.NativeSpawnableHostBase host, string[] tags)
        {
            using (var query = new Query(tags, false, null))
                return query.SetTags(host);
        }
    }
}
