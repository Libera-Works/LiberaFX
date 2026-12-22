using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #265 draw batching (docs/design/draw-batching.md): CPU sprites drawn through the GPU sprite chain (#151 fix 2b) by
    // the effects of the shared simulation share one submission and one GPU sprite chain per batch key: same chain
    // (Render Graph program, sprite timeline, parts, sort), material (shader and values; a Procedural Material by its
    // pixel program, time and textures), effect-to-world matrix, draw order (#130), Render View and layer. Each member
    // keeps its own view and draw rows, Draw scale, quality tier and LOD Fade as segment data (LiberaFxCpuSpriteGpu
    // .DrawBatch) and its own box for the #135 skip. LiberaFxSharedSimulation collects the members its completions
    // update (Begin / End) and builds every batch once after them. Without compute buffers nothing reaches the GPU chain,
    // so nothing batches. LIBERAFX_BATCH_DRAWS=0 (or Enabled = false) keeps every draw alone.
    internal static class LiberaFxCpuSpriteBatches
    {
        internal static bool Enabled = Environment.GetEnvironmentVariable("LIBERAFX_BATCH_DRAWS") != "0";
        internal static bool Collecting { get; private set; }
        internal static bool Diagnostics; // tests: members carry their material's description

        // One CPU sprite draw of one effect in a batch: its renderer's arrays and this frame's constants (valid until the
        // renderer updates again). Main thread.
        internal sealed class Member
        {
            internal LiberaFxCpuSpriteGpu sprites;
            internal Material material;
            internal LiberaFxPreparedSpriteMaterial prepared;
            internal Mesh quad;
            internal Transform owner;
            internal int layer;
            internal LiberaFxDrawSort sort;
            internal LiberaFxRenderStatisticsCounter statistics;
            internal NativeRenderParticle[] particles;
            internal int count;
            internal double[] custom;
            internal int customSlots;
            internal float[] randoms;
            internal NativeCpuParticleMaterialValues[] materialValues;
            internal bool procedural;
            // The material's per-frame state the key reads (Flush works the key out, only while two or more draw).
            internal LiberaFxProceduralResource fragment;
            internal Matrix4x4 view, drawMatrix, effectToWorld;
            internal readonly double[] projection = new double[4];
            internal float drawScale;
            internal int tier;
            internal Vector2 finish; // #290
            internal float time; // #368: the seconds its scope has run, 0 unless its graph reads Time
            internal Vector3 camera;
            // #307: a card split per camera (#285) joins with one member per camera: its group and that camera (in the key:
            // a batch holds one camera's copies); -1 and null = every camera.
            internal int viewGroup = -1;
            internal Camera viewCamera;
            // Auto bounds: this frame's position box (Unity world) and the reach estimate (negative: unknown).
            internal bool measure;
            internal NativeCpuSpriteGpuBox positions;
            internal double estimate = -1;
            internal ulong key, slot, materialKey;
            internal string materialDescription;
            internal long serial;
            internal bool registered, shown = true;
            // In: it drew itself this frame (enrolled only: a flush counts it but no batch draws it).
            internal bool drew;
            // Out (flush): its key had no other member at the last build (or it is new): it draws itself next frame (a
            // batch of one costs more than the plain draw).
            internal bool alone = true;
            // Out (flush): drawn by a batch at the last build, and the world box it was drawn with.
            internal bool drawn;
            internal Bounds drawnBounds;
            internal bool drawnBoundsKnown;
        }

        sealed class Batch : IDisposable
        {
            internal LiberaFxCpuSpriteGpu sprites;
            internal LiberaFxRenderSubmission submission;
            internal LiberaFxDrawPropertyState state;
            internal LiberaFxRenderStatisticsCounter statistics;
            internal LiberaFxPreparedSpriteMaterial prepared;
            internal ComputeBuffer materialBuffer, slotsStandIn, rowsStandIn;
            internal Vector4[] materialData = Array.Empty<Vector4>();
            internal ulong signature, slot;
            internal int members;

            public void Dispose()
            {
                submission?.Dispose();
                submission = null;
                sprites?.Dispose();
                sprites = null;
                materialBuffer?.Release();
                slotsStandIn?.Release();
                rowsStandIn?.Release();
                materialBuffer = slotsStandIn = rowsStandIn = null;
            }
        }

        static readonly List<Member> members = new List<Member>();
        static readonly Dictionary<ulong, Batch> batches = new Dictionary<ulong, Batch>();
        static readonly Dictionary<ulong, List<Member>> groups = new Dictionary<ulong, List<Member>>();
        static readonly Stack<List<Member>> spareLists = new Stack<List<Member>>();
        static readonly List<ulong> stale = new List<ulong>();
        static readonly HashSet<ulong> claimed = new HashSet<ulong>();
        static readonly Dictionary<ulong, int> slotCounts = new Dictionary<ulong, int>();
        static readonly Dictionary<ulong, ulong> assigned = new Dictionary<ulong, ulong>();
        static readonly Dictionary<ulong, List<Vector3>> origins = new Dictionary<ulong, List<Vector3>>();
        static readonly Stack<List<Vector3>> spareOrigins = new Stack<List<Vector3>>();
        // Far to near from sortCamera, as the engine orders separate draws; ties keep submission order. One delegate
        // (no capture), so a flush allocates nothing.
        static Vector3 sortCamera;
        static readonly Comparison<Member> farToNear = (a, b) =>
        {
            var order = (b.owner.position - sortCamera).sqrMagnitude.CompareTo((a.owner.position - sortCamera).sqrMagnitude);
            return order != 0 ? order : a.serial.CompareTo(b.serial);
        };
        static long serial;
        static bool dirty;

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void ResetStaticState()
        {
            foreach (var batch in batches.Values) batch.Dispose();
            batches.Clear();
            members.Clear();
            Collecting = false;
        }

        // batching false (one effect in the simulation: nothing to batch with): nothing joins, so it draws as with
        // batching off and pays nothing for it; End only rebuilds (drops) a batch whose members left.
        internal static void Begin(bool batching)
        {
            Collecting = Enabled && batching;
        }

        internal static void End()
        {
            var collected = Collecting;
            Collecting = false;
            if (!collected && !dirty) return;
            Flush();
        }

        // After LateUpdate without completions: a member that left still changes its batch.
        internal static void FlushIfDirty()
        {
            if (dirty) Flush();
        }

        internal static ulong Mix(ulong hash, ulong value) => (hash ^ value) * 1099511628211UL;

        // The member's keys: slot (without the material's per-frame values) and key (everything).
        /// <summary>Diagnostics: each registered member's keys.</summary>
        internal static string Describe()
        {
            var text = "";
            foreach (var member in members)
                text += "member key=" + member.key.ToString("x") + " slot=" + member.slot.ToString("x") + " material=" +
                    member.materialKey.ToString("x") + " " + member.materialDescription + " drawn=" + member.drawn +
                    " chain=" + member.sprites.ChainKey.ToString("x") + " shader=" + (member.material ? member.material.shader.GetHashCode() : 0) +
                    " layer=" + member.layer + " sort=" + member.sort.order + "/" + member.sort.group + "/" + member.sort.globalOrder + "/" +
                    member.sort.framebuffer + "/" + member.sort.mode + "/" + (member.sort.renderView?.GetHashCode() ?? 0) +
                    " e2w=" + member.effectToWorld.ToString("R") + " proj=" + member.projection[0].ToString("R") + "," + member.projection[1].ToString("R") + "\n";
            return text;
        }

        internal static void Key(Member member, ulong materialKey)
        {
            member.materialKey = materialKey;
            var hash = member.sprites.ChainKey;
            hash = Mix(hash, (ulong)(member.material ? member.material.shader.GetHashCode() : 0));
            hash = Mix(hash, (ulong)member.layer);
            hash = Mix(hash, (ulong)member.sort.order);
            hash = Mix(hash, (ulong)member.sort.group);
            hash = Mix(hash, (ulong)member.sort.globalOrder);
            hash = Mix(hash, member.sort.framebuffer ? 1UL : 0UL);
            hash = Mix(hash, (ulong)member.sort.mode);
            hash = Mix(hash, (ulong)(member.sort.renderView?.GetHashCode() ?? 0));
            hash = Mix(hash, member.procedural ? 1UL : 0UL);
            hash = Mix(hash, member.viewGroup >= 0 && member.viewCamera ? (ulong)(uint)member.viewCamera.GetHashCode() + 1 : 0UL); // #307
            // The effect-to-world basis (3x3), not its origin: members at other places move by their origin's offset in the
            // batch (DrawBatch), as on Godot and Unreal.
            for (var column = 0; column < 3; ++column)
                for (var row = 0; row < 3; ++row)
                    hash = Mix(hash, (ulong)BitConverter.SingleToInt32Bits(member.effectToWorld[row + column * 4]));
            hash = Mix(hash, (ulong)BitConverter.DoubleToInt64Bits(member.projection[0]));
            hash = Mix(hash, (ulong)BitConverter.DoubleToInt64Bits(member.projection[1]));
            member.slot = hash == 0 ? 1 : hash;
            hash = Mix(hash, materialKey);
            member.key = hash == 0 ? 1 : hash;
        }

        internal static void Submit(Member member)
        {
            if (!member.registered)
            {
                member.registered = true;
                members.Add(member);
            }
            member.serial = ++serial;
        }

        // The renderer stops drawing through its batch (not batched this frame, hidden or disposed).
        internal static void Leave(Member member)
        {
            if (member == null || !member.registered) return;
            member.registered = false;
            member.drawn = false;
            members.Remove(member);
            dirty = true;
        }

        internal static void SetShown(Member member, bool shown)
        {
            if (member == null || member.shown == shown) return;
            member.shown = shown;
            member.serial = ++serial;
            dirty = true;
        }

        static bool Draws(Member member) => member.shown && member.count != 0 && member.owner &&
            member.owner.gameObject.activeInHierarchy && !LiberaFxSharedSimulation.HiddenByBudget(member.owner); // #233

        static void Flush()
        {
            dirty = false;
            foreach (var list in groups.Values)
            {
                list.Clear();
                spareLists.Push(list);
            }
            groups.Clear();
            // One drawing member has nothing to batch with: it draws itself and no key is worked out (a single effect
            // pays only its enrolment). One that skipped its own draw this frame still gets a batch of one, once.
            var drawing = 0;
            Member only = null;
            foreach (var member in members)
            {
                member.drawn = false;
                if (!Draws(member)) continue;
                ++drawing;
                only = member;
            }
            if (drawing < 2)
            {
                if (only != null) only.alone = true;
                if (only == null || only.drew)
                {
                    foreach (var batch in batches.Values) batch.Dispose();
                    batches.Clear();
                    return;
                }
            }
            // Keys without the material's values first (its CRC or fragment key costs a walk over its properties); only
            // members that share one with another member read them (two cards of one effect differ and never do).
            slotCounts.Clear();
            foreach (var member in members)
            {
                if (!Draws(member)) continue;
                Key(member, 0);
                slotCounts.TryGetValue(member.slot, out var seen);
                slotCounts[member.slot] = seen + 1;
            }
            foreach (var member in members)
            {
                if (!Draws(member)) continue;
                if (slotCounts[member.slot] > 1)
                    Key(member, member.fragment != null ? Mix(member.fragment.FragmentKey(), (ulong)(uint)member.material.GetHashCode()) : (ulong)(uint)member.material.ComputeCRC());
                // Precision (as #144): a batch holds members within 1 km of its first member's origin; members farther
                // away start another batch of the same key.
                Vector3 origin = member.effectToWorld.GetColumn(3);
                var reach = 1000f * LiberaFxDrawSort.UnitsPerMetre(member.effectToWorld);
                if (!origins.TryGetValue(member.key, out var anchors))
                {
                    anchors = spareOrigins.Count > 0 ? spareOrigins.Pop() : new List<Vector3>();
                    origins.Add(member.key, anchors);
                }
                var part = 0;
                while (part < anchors.Count && (anchors[part] - origin).sqrMagnitude > reach * reach) ++part;
                if (part == anchors.Count) anchors.Add(origin);
                var groupKey = part == 0 ? member.key : Mix(member.key, (ulong)part);
                if (!groups.TryGetValue(groupKey, out var list))
                {
                    list = spareLists.Count > 0 ? spareLists.Pop() : new List<Member>();
                    groups.Add(groupKey, list);
                }
                list.Add(member);
            }
            foreach (var anchors in origins.Values)
            {
                anchors.Clear();
                spareOrigins.Push(anchors);
            }
            origins.Clear();
            // A group of one draws itself from the next frame on; the members that drew themselves this frame are only
            // counted (they join the batch next frame).
            stale.Clear();
            foreach (var pair in groups)
            {
                var list = pair.Value;
                var alone = list.Count == 1;
                foreach (var member in list) member.alone = alone;
                list.RemoveAll(member => member.drew);
                if (list.Count == 0) stale.Add(pair.Key);
            }
            foreach (var key in stale)
            {
                spareLists.Push(groups[key]);
                groups.Remove(key);
            }
            // Batches keep their resources by slot (a group whose key changed with the frame's time keeps its batch).
            claimed.Clear();
            assigned.Clear();
            foreach (var pair in groups)
            {
                var slot = pair.Value[0].slot;
                while (claimed.Contains(slot)) slot = Mix(slot, 7);
                claimed.Add(slot);
                assigned[pair.Key] = slot;
            }
            stale.Clear();
            foreach (var pair in batches)
                if (!claimed.Contains(pair.Key)) stale.Add(pair.Key);
            foreach (var key in stale)
            {
                batches[key].Dispose();
                batches.Remove(key);
            }
            foreach (var pair in groups)
            {
                var list = pair.Value;
                // Far to near from the first member's camera, as the engine orders separate draws; ties keep submission order.
                sortCamera = list[0].camera;
                list.Sort(farToNear);
                var signature = (ulong)list.Count;
                foreach (var member in list) signature = Mix(Mix(signature, (ulong)member.GetHashCode()), (ulong)member.serial);
                var slot = assigned[pair.Key];
                if (!batches.TryGetValue(slot, out var batch))
                {
                    batch = new Batch { slot = slot };
                    batches.Add(slot, batch);
                }
                if (batch.signature == signature && batch.submission != null)
                {
                    foreach (var member in list) member.drawn = true;
                    continue;
                }
                try
                {
                    Build(batch, list);
                    batch.signature = signature;
                }
                catch (Exception exception) when (exception is InvalidOperationException || exception is NotSupportedException)
                {
                    Debug.LogWarning("LiberaFX: a draw batch could not be built; its draws are drawn alone: " + exception.Message);
                    batch.Dispose();
                    batches.Remove(slot);
                    foreach (var member in list) member.drawn = false;
                }
            }
        }

        static void Build(Batch batch, List<Member> list)
        {
            var first = list[0];
            batch.sprites ??= first.sprites.Twin();
            // The submission counts under the first member's statistics (each batch once, statistics stay truthful).
            if (batch.submission == null || !ReferenceEquals(batch.statistics, first.statistics))
            {
                batch.submission?.Dispose();
                batch.statistics = first.statistics;
                batch.state = new LiberaFxDrawPropertyState(1 + first.prepared.texturePropertyIds.Length + first.prepared.parameterPropertyIds.Length);
                batch.submission = new LiberaFxRenderSubmission(batch.state, first.statistics);
                batch.prepared = null;
            }
            if (!ReferenceEquals(batch.prepared, first.prepared))
            {
                batch.state.block.Clear();
                LiberaFxSpriteMaterialInstance.Apply(first.prepared, batch.state.block);
                batch.prepared = first.prepared;
            }
            var total = 0;
            foreach (var member in list) total += member.count;
            var parts = batch.sprites.Parts;
            batch.sprites.DrawBatch(list, total, first.effectToWorld);
            var block = batch.state.block;
            block.SetBuffer(LiberaFxSpriteMaterialInstance.InstancesId, batch.sprites.Instances);
            block.SetBuffer(LiberaFxSpriteMaterialInstance.CustomId, batch.sprites.Channels);
            batch.sprites.Parameters?.Bind(block); // #300
            batch.slotsStandIn ??= new ComputeBuffer(1, 4);
            var sorted = batch.sprites.Sorted;
            block.SetBuffer(Shader.PropertyToID("_LiberaSpriteSlots"), sorted && first.procedural ? batch.sprites.DrawnSlots : batch.slotsStandIn);
            block.SetInt(Shader.PropertyToID("_LiberaSpriteSorted"), sorted && first.procedural ? 1 : 0);
            // The Procedural Material's values: per instance (part-major) unsorted, else per particle; each value's index
            // is its particle's index in its own effect, as when drawn alone.
            var rows = first.procedural ? (sorted ? total : total * parts) : 1;
            if (batch.materialBuffer == null || batch.materialBuffer.count < rows * 5)
            {
                batch.materialBuffer?.Release();
                var capacity = Mathf.NextPowerOfTwo(Math.Max(64, rows));
                batch.materialBuffer = new ComputeBuffer(capacity * 5, 16);
                batch.materialData = new Vector4[capacity * 5];
            }
            if (first.procedural)
            {
                var row = 0;
                for (var part = 0; part < (sorted ? 1 : parts); ++part)
                    foreach (var member in list)
                    {
                        var programTime = member.fragment.FragmentTime; // one per effect: read outside the loop
                        for (var index = 0; index < member.count; ++index, ++row)
                        {
                            var values = member.materialValues[index];
                            var m = row * 5;
                            batch.materialData[m] = new Vector4(values.custom0.x, values.custom0.y, values.custom0.z, values.custom0.w);
                            batch.materialData[m + 1] = new Vector4(values.custom1.x, values.custom1.y, values.custom1.z, values.custom1.w);
                            batch.materialData[m + 2] = new Vector4(values.custom2.x, values.custom2.y, values.custom2.z, values.custom2.w);
                            batch.materialData[m + 3] = new Vector4(values.custom3.x, values.custom3.y, values.custom3.z, values.custom3.w);
                            batch.materialData[m + 4] = new Vector4(index, programTime, 0, 0);
                        }
                    }
                batch.materialBuffer.SetData(batch.materialData, 0, 0, rows * 5);
            }
            block.SetBuffer(LiberaFxCpuParticleRenderInstance.MaterialValuesId, batch.materialBuffer);
            // The same program for every member; the local time is per instance (#300).
            if (first.procedural) first.fragment.BindFragment(block);
            else
            {
                batch.rowsStandIn ??= new ComputeBuffer(1, 16);
                block.SetBuffer(Shader.PropertyToID("_Rows"), batch.rowsStandIn);
            }
            // Bounds: every member's box (its position box grown by the reach the batch measured); the scene-wide box
            // while one is unknown.
            var measured = batch.sprites.ReachMargin(MaxEstimate(list), out var margin);
            var bounds = new Bounds();
            var known = true;
            var any = false;
            foreach (var member in list)
            {
                member.drawn = true;
                member.drawnBoundsKnown = member.measure && member.positions.valid != 0 && measured;
                if (!member.drawnBoundsKnown)
                {
                    known = false;
                    continue;
                }
                var own = new Bounds();
                unsafe
                {
                    fixed (double* min = member.positions.min)
                    fixed (double* max = member.positions.max)
                        own.SetMinMax(new Vector3((float)(min[0] - margin), (float)(min[1] - margin), (float)(min[2] - margin)),
                            new Vector3((float)(max[0] + margin), (float)(max[1] + margin), (float)(max[2] + margin)));
                }
                member.drawnBounds = own;
                if (any) bounds.Encapsulate(own);
                else bounds = own;
                any = true;
            }
            if (!known || !any)
            {
                var extent = 1.0e5f * LiberaFxDrawSort.UnitsPerMetre(first.effectToWorld);
                bounds = new Bounds(Vector3.zero, 2 * new Vector3(extent, extent, extent));
            }
            if (first.measure) batch.sprites.Measure(total, Union(list), first.effectToWorld); // the reach past every member's box
            var submission = batch.submission;
            submission.owner = first.owner;
            submission.sort = first.sort;
            // #307: one camera's copies show to that camera. The member that updated last answers (a paused effect's cameras
            // are out of date).
            var latest = first;
            foreach (var member in list)
                if (member.serial > latest.serial) latest = member;
            submission.viewGroup = latest.viewGroup;
            submission.viewOwner = latest.owner;
            submission.viewSort = latest.sort;
            submission.Configure(first.quad, first.material, 0, first.layer, batch.statistics);
            submission.effectToWorld = first.effectToWorld;
            submission.SetProceduralInstances(total * parts, bounds);
            submission.enabled = true;
            batch.members = list.Count;
            batch.statistics?.GeometryUpload(total);
        }

        static double MaxEstimate(List<Member> list)
        {
            var estimate = -1.0;
            foreach (var member in list) estimate = Math.Max(estimate, member.estimate);
            return estimate;
        }

        static unsafe NativeCpuSpriteGpuBox Union(List<Member> list)
        {
            var box = default(NativeCpuSpriteGpuBox);
            box.valid = 1;
            for (var axis = 0; axis < 3; ++axis)
            {
                box.min[axis] = double.MaxValue;
                box.max[axis] = double.MinValue;
            }
            foreach (var member in list)
            {
                if (member.positions.valid == 0) return default;
                var positions = member.positions;
                for (var axis = 0; axis < 3; ++axis)
                {
                    box.min[axis] = Math.Min(box.min[axis], positions.min[axis]);
                    box.max[axis] = Math.Max(box.max[axis], positions.max[axis]);
                }
            }
            return box;
        }

        /// <summary>Statistics and tests: the batches drawn at the last build and the members they hold.</summary>
        internal static void Counts(out int batchCount, out int memberCount)
        {
            batchCount = memberCount = 0;
            foreach (var batch in batches.Values)
            {
                if (batch.submission == null || !batch.submission.enabled) continue;
                ++batchCount;
                memberCount += batch.members;
            }
        }
    }
}
