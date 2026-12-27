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
            internal string materialDescription;
            internal ulong id; // Core's number of the draw
            internal Vector3 offset; // out (flush): its origin from the batch's, in effect space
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
            internal int members; // 0: hidden, it waits for its next use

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
        // #574: Core says which members are a batch, in which order, and which batches go on (NativeDrawBatches).
        static readonly NativeDrawBatches choice = new NativeDrawBatches();
        static readonly Dictionary<ulong, Batch> batches = new Dictionary<ulong, Batch>(); // by Core's number
        static readonly List<Member> drawing = new List<Member>(), chosen = new List<Member>();
        // The numbers of the names of Render Views (Core compares numbers).
        static readonly Dictionary<string, ulong> viewNumbers = new Dictionary<string, ulong>(StringComparer.Ordinal);
        static readonly List<ulong> failed = new List<ulong>();
        static ulong lastId;
        static long serial;
        static bool dirty;

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void ResetStaticState()
        {
            foreach (var batch in batches.Values) batch.Dispose();
            batches.Clear();
            members.Clear();
            choice.Clear();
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

        static ulong Mix(ulong hash, ulong value) => (hash ^ value) * 1099511628211UL;

        /// <summary>Diagnostics: what tells each registered member apart.</summary>
        internal static string Describe()
        {
            var text = "";
            foreach (var member in members)
                text += "member material=" + (member.material ? MaterialKey(member).ToString("x") : "none") + " " + member.materialDescription +
                    " drawn=" + member.drawn + " chain=" + member.sprites.ChainKey.ToString("x") +
                    " shader=" + (member.material ? member.material.shader.GetHashCode() : 0) +
                    " layer=" + member.layer + " sort=" + member.sort.order + "/" + member.sort.group + "/" + member.sort.globalOrder + "/" +
                    member.sort.framebuffer + "/" + member.sort.mode + "/" + member.sort.renderView +
                    " e2w=" + member.effectToWorld.ToString("R") + " proj=" + member.projection[0].ToString("R") + "," + member.projection[1].ToString("R") + "\n";
            return text;
        }

        static ulong ViewNumber(string view)
        {
            view ??= "";
            if (!viewNumbers.TryGetValue(view, out var number)) viewNumbers.Add(view, number = (ulong)viewNumbers.Count);
            return number;
        }

        // The values of its material: slow to read. Unity's CRC has 32 bits, so two materials of one shader with other values are mixed
        // up once in 4 * 10^9 pairs of draws that agree in everything else.
        static ulong MaterialKey(Member member) => member.fragment != null
            ? Mix(member.fragment.FragmentKey(), (ulong)(uint)member.material.GetHashCode()) : (ulong)(uint)member.material.ComputeCRC();

        // All but the material's values. The hash codes of a shader and of a camera are the numbers of the objects.
        static unsafe void Describe(Member member, ref NativeDrawBatchMember to)
        {
            to = default;
            to.draw = member.id != 0 ? member.id : member.id = ++lastId;
            to.serial = (ulong)member.serial;
            var chain = Mix(member.sprites.ChainKey, (ulong)(uint)(member.material ? member.material.shader.GetHashCode() : 0));
            to.chain = Mix(chain, (ulong)(uint)member.layer);
            to.view = ViewNumber(member.sort.renderView) << 32 |
                (member.viewGroup >= 0 && member.viewCamera ? (uint)member.viewCamera.GetHashCode() : 0u); // #307
            to.order = member.sort.order;
            to.group = member.sort.group;
            to.priority = (int)member.sort.globalOrder;
            to.variant = (member.sort.framebuffer ? 1u : 0u) | (member.procedural ? 2u : 0u) |
                (member.viewGroup >= 0 && member.viewCamera ? 4u : 0u) | (uint)member.sort.mode << 3;
            to.flags = member.drew ? NativeDrawBatches.MemberDrew : 0;
            var matrix = member.effectToWorld;
            for (var row = 0; row < 3; ++row)
            {
                for (var column = 0; column < 3; ++column) to.basis[row * 3 + column] = matrix[row, column];
                to.origin[row] = matrix[row, 3];
            }
            for (var lane = 0; lane < 4; ++lane) to.projection[lane] = (float)member.projection[lane];
            to.unitsPerMetre = LiberaFxDrawSort.UnitsPerMetre(matrix);
            var anchor = member.owner.position;
            for (var axis = 0; axis < 3; ++axis)
            {
                to.anchor[axis] = anchor[axis];
                to.camera[axis] = member.camera[axis];
            }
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

        static void DropAll()
        {
            foreach (var batch in batches.Values) batch.Dispose();
            batches.Clear();
            choice.Clear();
        }

        static unsafe void Flush()
        {
            dirty = false;
            drawing.Clear();
            foreach (var member in members)
            {
                member.drawn = false;
                if (Draws(member)) drawing.Add(member);
            }
            // One drawing member has nothing to batch with: it draws itself and Core is not asked (a single effect
            // pays only its enrolment). One that skipped its own draw this frame still gets a batch of one, once.
            if (drawing.Count < 2)
            {
                if (drawing.Count == 1) drawing[0].alone = true;
                if (drawing.Count == 0 || drawing[0].drew)
                {
                    DropAll();
                    return;
                }
            }
            var described = choice.Members(drawing.Count);
            for (var index = 0; index < drawing.Count; ++index) Describe(drawing[index], ref described[index]);
            // The material's values (its CRC or fragment key costs a walk over its properties): only of members that they can keep apart.
            var needed = choice.NeedMaterial(drawing.Count);
            for (var index = 0; index < drawing.Count; ++index)
                if (needed[index] != 0) described[index].material = MaterialKey(drawing[index]);
            var result = choice.Group(drawing.Count, NativeDrawBatches.LoneDrawsItself); // a batch of one costs more than the plain draw
            for (var index = 0; index < drawing.Count; ++index) drawing[index].alone = result.lone[index] != 0;
            for (var index = 0u; index < result.releasedCount; ++index)
                if (batches.Remove(result.released[index], out var gone)) gone.Dispose();
            for (var index = 0u; index < result.hiddenCount; ++index)
                if (batches.TryGetValue(result.hidden[index], out var waits))
                {
                    waits.members = 0;
                    if (waits.submission != null) waits.submission.enabled = false;
                }
            for (var place = 0u; place < result.batchCount; ++place)
            {
                ref var next = ref result.batches[place];
                chosen.Clear();
                for (var index = next.first; index < next.first + next.count; ++index)
                {
                    var member = drawing[(int)result.order[index]];
                    member.offset = new Vector3((float)result.offsets[index * 3], (float)result.offsets[index * 3 + 1], (float)result.offsets[index * 3 + 2]);
                    chosen.Add(member);
                }
                if (!batches.TryGetValue(next.id, out var batch)) batches.Add(next.id, batch = new Batch());
                if ((next.flags & NativeDrawBatches.BatchChanged) == 0 && batch.submission != null)
                {
                    foreach (var member in chosen) member.drawn = true;
                    continue;
                }
                try { Build(batch, chosen); }
                catch (Exception exception) when (exception is InvalidOperationException || exception is NotSupportedException)
                {
                    Debug.LogWarning("LiberaFX: a draw batch could not be built; its draws are drawn alone: " + exception.Message);
                    batch.Dispose();
                    batches.Remove(next.id);
                    failed.Add(next.id); // told after the loop: what Group returned is good until the next call
                    foreach (var member in chosen) member.drawn = false;
                }
            }
            foreach (var id in failed) choice.Failed(id);
            failed.Clear();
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
                if (batch.members == 0 || batch.submission == null || !batch.submission.enabled) continue;
                ++batchCount;
                memberCount += batch.members;
            }
        }
    }
}
