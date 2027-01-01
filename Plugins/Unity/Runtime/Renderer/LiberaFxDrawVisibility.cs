using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #135 visibility skip (docs/design/sort-order.md §4). Libera draws with Graphics.* calls, which have no rendered
    // flag; the per-camera submission hooks test each draw's culling box against the camera's frustum (what Unity's
    // own culling does with the same box) and mark it seen. Once per frame the renderer card asks this tracker (the
    // Core's, through the C ABI) whether to build its render data: skipped after 2 unseen frames, at once again when
    // seen, one refresh build in 8 while skipping. The simulation never asks.
    public sealed class LiberaFxDrawVisibility : IDisposable
    {
        public enum State { Drawn = 0, Unseen = 1, Skipped = 2, Off = 3 }

        // One renderer card as debuggers show it ("skipped (not visible)" when State is Skipped).
        public readonly struct Entry
        {
            public readonly string kind;
            public readonly string nodeId;
            public readonly State state;
            public readonly ulong built;
            public readonly ulong skipped;

            internal Entry(string kind, string nodeId, State state, ulong built, ulong skipped)
            {
                this.kind = kind;
                this.nodeId = nodeId;
                this.state = state;
                this.built = built;
                this.skipped = skipped;
            }

            public string StateText => state == State.Off ? "off (quality/LOD)" : state == State.Skipped ? "skipped (not visible)"
                : state == State.Unseen ? "unseen" : "drawn";
        }

        private static readonly Plane[] planes = new Plane[6];
        private readonly Dictionary<ulong, (string kind, string nodeId)> labels = new Dictionary<ulong, (string, string)>();
        private static readonly List<ulong> gone = new List<ulong>();
        private int sweepLabelsAt = 32;
        private ulong tracker;
        private bool failed;

        // Whether box is inside camera's frustum.
        internal static bool InFrustum(Camera camera, Bounds box)
        {
            GeometryUtility.CalculateFrustumPlanes(camera, planes);
            return GeometryUtility.TestPlanesAABB(planes, box);
        }

        // Before the cards of a frame; the number counts up by one from frame to frame, or from step to step (the Core's beginFrame). enabled:
        // the debug switch, false builds every card.
        internal void BeginFrame(ulong frame, bool enabled)
        {
            if (Ensure()) LiberaNative.libera_draw_visibility_begin_frame(tracker, frame, enabled ? (byte)1 : (byte)0);
        }

        // One call per frame and card: true when its render data must be built. Without the native tracker (an
        // older native library) every call builds.
        internal bool Build(ulong key, bool seenLastFrame, string kind, string nodeId)
        {
            if (!Ensure()) return true;
            Label(key, kind, nodeId);
            return LiberaNative.libera_draw_visibility_update(tracker, key, seenLastFrame ? (byte)1 : (byte)0, out var build) != NativeResult.Ok ||
                build != 0;
        }

        // Once per card. The labels of the cards that the tracker forgot go when their number has doubled.
        private void Label(ulong key, string kind, string nodeId)
        {
            if (labels.ContainsKey(key)) return;
            if (labels.Count >= sweepLabelsAt)
            {
                gone.Clear();
                foreach (var known in labels.Keys)
                    if (LiberaNative.libera_draw_visibility_counters(tracker, known, out var counters) == NativeResult.Ok &&
                        counters.built + counters.skipped == 0) gone.Add(known);
                foreach (var old in gone) labels.Remove(old);
                sweepLabelsAt = Math.Max(32, labels.Count * 2);
            }
            labels[key] = (kind, nodeId);
        }

        // #236 (quality-lod.md §8.1.5): no camera draws the card this frame at its tier and LOD band; nothing is built.
        internal void MarkOff(ulong key, string kind, string nodeId)
        {
            if (!Ensure()) return;
            Label(key, kind, nodeId);
            LiberaNative.libera_draw_visibility_mark_off(tracker, key);
        }

        public IReadOnlyList<Entry> Inspect()
        {
            var entries = new List<Entry>();
            if (tracker == 0) return entries;
            foreach (var pair in labels)
                if (LiberaNative.libera_draw_visibility_counters(tracker, pair.Key, out var counters) == NativeResult.Ok &&
                    counters.built + counters.skipped != 0) // else it is gone
                    entries.Add(new Entry(pair.Value.kind, pair.Value.nodeId, (State)counters.state, counters.built, counters.skipped));
            return entries;
        }

        // Builds and skips summed over every card, and the cards skipped in their last frame.
        public void Totals(out ulong built, out ulong skipped, out uint skipping)
        {
            built = skipped = 0;
            skipping = 0;
            if (tracker == 0 || LiberaNative.libera_draw_visibility_totals(tracker, out var counters) != NativeResult.Ok) return;
            built = counters.built;
            skipped = counters.skipped;
            skipping = counters.state;
        }

        // A stable key per card: its node id, scope and kind (FNV-1a).
        internal static ulong Key(byte[] nodeId, byte[] containerId, ulong instanceId, uint kind)
        {
            var hash = 14695981039346656037ul;
            void Mix(byte value) => hash = (hash ^ value) * 1099511628211ul;
            for (var index = 0; index < 16; ++index) Mix(nodeId != null && index < nodeId.Length ? nodeId[index] : (byte)0);
            for (var index = 0; index < 16; ++index) Mix(containerId != null && index < containerId.Length ? containerId[index] : (byte)0);
            for (var index = 0; index < 8; ++index) Mix((byte)(instanceId >> (index * 8)));
            for (var index = 0; index < 4; ++index) Mix((byte)(kind >> (index * 8)));
            return hash;
        }

        private bool Ensure()
        {
            if (tracker != 0) return true;
            if (failed) return false;
            try
            {
                failed = LiberaNative.libera_draw_visibility_create(out tracker) != NativeResult.Ok;
            }
            catch (EntryPointNotFoundException)
            {
                failed = true;
            }
            return !failed;
        }

        public void Dispose()
        {
            if (tracker != 0) LiberaNative.libera_draw_visibility_release(tracker);
            tracker = 0;
            labels.Clear();
        }
    }
}
