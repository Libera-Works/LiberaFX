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
    // .DrawBatch). The models of CPU particles do the same (#332): their key also has the mesh and the material of each slot, and
    // the batch draws one Mesh with the copies of all its effects (LiberaFxCpuModelCopies). LiberaFxSharedSimulation collects the members its completions
    // update (Begin / End) and builds every batch once after them. Without compute buffers nothing reaches the GPU chain,
    // so nothing batches. LIBERAFX_BATCH_DRAWS=0 (or Enabled = false) keeps every draw alone.
    internal static class LiberaFxCpuSpriteBatches
    {
        internal static bool Enabled = Environment.GetEnvironmentVariable("LIBERAFX_BATCH_DRAWS") != "0";
        internal static bool Collecting { get; private set; }
        internal static Action Building; // Verification only: before each batch is built; what it throws fails the batch
        internal static bool Diagnostics; // tests: members carry their material's description

        // One CPU sprite or model draw of one effect in a batch: its renderer's arrays and this frame's constants (valid until the
        // renderer updates again). Main thread.
        internal sealed class Member
        {
            internal LiberaFxCpuSpriteGpu sprites;
            internal Material material; // a model: of its first slot
            internal LiberaFxCpuModelRenderer model; // null: a sprite, which has the next two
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
            internal NativeCpuParticleMaterialValues[] materialValues;
            internal bool procedural;
            // The material's per-frame state the key reads (Flush works the key out, only while two or more draw).
            internal LiberaFxProceduralResource fragment;
            internal Matrix4x4 view, drawMatrix, effectToWorld;
            internal readonly double[] projection = new double[4];
            internal float drawScale;
            internal int tier;
            internal LiberaScopeShaderValues scope; // #290, #562
            internal float time; // #368: the seconds its scope has run, 0 unless its graph reads Time
            internal Vector3 camera;
            // #307: a card split per camera (#285) joins with one member per camera: its group and that camera (in the key:
            // a batch holds one camera's copies); -1 and null = every camera.
            internal int viewGroup = -1;
            internal Camera viewCamera;
            // Auto bounds: this frame's position box (Unity world; not valid: unknown) and the reach estimate (negative: unknown).
            internal NativeCpuSpriteGpuBox positions;
            internal double estimate = -1;
            internal string materialDescription;
            internal ulong id; // Core's number of the draw
            internal Vector3 offset; // out (flush): its origin from the batch's, in effect space
            internal long serial;
            internal bool registered;
            // In: it drew itself this frame (enrolled only: a flush counts it but no batch draws it).
            internal bool drew;
            // Out (flush; Begins for a new one): its key has no other member, so it draws itself (a batch of one costs more than the
            // plain draw).
            internal bool alone;
            // Out (flush): its batch could not be built, so it draws itself from now on.
            internal bool refused;

            // What the draw shows in this frame; the arrays are good until its renderer updates again.
            internal void SetFrame(LiberaFxPreparedCpuParticleRenderer definition, Transform owner, LiberaFxRenderStatisticsCounter statistics,
                NativeRenderParticle[] particles, int count, double[] custom, int customSlots, Camera camera, Matrix4x4 view, double[] projection,
                Matrix4x4 drawMatrix, Matrix4x4 effectToWorld, int tier, LiberaScopeShaderValues scope, float time, int viewGroup,
                NativeCpuSpriteGpuBox positions, double estimate)
            {
                (sort, drawScale) = (definition.sort, definition.drawScale);
                (this.owner, layer, this.statistics) = (owner, owner.gameObject.layer, statistics);
                (this.particles, this.count, this.custom, this.customSlots) = (particles, count, custom, customSlots);
                this.camera = camera ? camera.transform.position : Vector3.zero;
                (this.view, this.drawMatrix, this.effectToWorld) = (view, drawMatrix, effectToWorld);
                Array.Copy(projection, this.projection, 4);
                (this.tier, this.scope, this.time) = (tier, scope, time);
                (this.viewGroup, viewCamera) = (viewGroup, viewGroup >= 0 ? camera : null);
                (this.positions, this.estimate) = (positions, estimate);
            }
        }

        sealed class Batch : IDisposable
        {
            internal LiberaFxCpuSpriteGpu sprites;
            internal LiberaFxCpuModelCopies copies; // of models; the next ones are for sprites
            internal LiberaFxRenderSubmission submission;
            internal LiberaFxDrawPropertyState state;
            internal LiberaFxRenderStatisticsCounter statistics;
            internal LiberaFxPreparedSpriteMaterial prepared;
            internal ComputeBuffer materialBuffer, slotsStandIn, rowsStandIn;
            internal Vector4[] materialData = Array.Empty<Vector4>();
            internal int members; // 0: hidden, it waits for its next use

            internal void Hide()
            {
                members = 0;
                copies?.Hide();
                if (submission != null) submission.enabled = false;
            }

            public void Dispose()
            {
                copies?.Dispose();
                copies = null;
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

        // The members leave when Play ends, and no frame follows that would drop their batches.
        static LiberaFxCpuSpriteBatches() => LiberaGpuRetirement.Ending += DropAll;

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void ResetStaticState()
        {
            foreach (var batch in batches.Values) batch.Dispose();
            batches.Clear();
            members.Clear();
            choice.Clear();
            Collecting = false;
        }

        internal static void Begin() => Collecting = Enabled;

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
                    " chain=" + member.sprites.ChainKey.ToString("x") +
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
        static ulong Chain(Member member)
        {
            var chain = Mix(Mix(member.sprites.ChainKey, (ulong)(uint)(member.material ? member.material.shader.GetHashCode() : 0)), (ulong)(uint)member.layer);
            return member.model != null ? Mix(chain, member.model.ChainKey) : chain;
        }

        static ulong MaterialKey(Member member) => member.model != null ? member.model.MaterialKey() : member.fragment != null
            ? Mix(member.fragment.FragmentKey(), (ulong)(uint)member.material.GetHashCode()) : (ulong)(uint)member.material.ComputeCRC();

        // All but the material's values. The hash codes of a shader and of a camera are the numbers of the objects.
        static unsafe void Describe(Member member, ref NativeDrawBatchMember to)
        {
            to = default;
            to.draw = member.id != 0 ? member.id : member.id = ++lastId;
            to.serial = (ulong)member.serial;
            to.chain = Chain(member);
            to.view = ViewNumber(member.sort.renderView) << 32 |
                (member.viewGroup >= 0 && member.viewCamera ? (uint)member.viewCamera.GetHashCode() : 0u); // #307
            to.order = member.sort.order;
            to.group = member.sort.group;
            to.priority = (int)member.sort.globalOrder;
            to.variant = (member.sort.framebuffer ? 1u : 0u) | (member.procedural ? 2u : 0u) |
                (member.viewGroup >= 0 && member.viewCamera ? 4u : 0u) | (uint)member.sort.mode << 3;
            to.flags = member.drew ? LiberaNative.LIBERA_DRAW_BATCH_MEMBER_DREW : 0u;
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

        // The draw with what it shows in this frame (SetFrame). True: its batch draws it. False: it draws itself in this frame, because it was alone
        // in its key at the last build. Core says what a new one does.
        internal static bool Submit(Member member)
        {
            if (member.refused) return false;
            if (!member.registered)
            {
                member.alone = !choice.JoinsAtOnce(Chain(member));
                member.registered = true;
                members.Add(member);
            }
            member.serial = ++serial;
            return !(member.drew = member.alone);
        }

        // The renderer stops drawing through its batch (not batched this frame, hidden or disposed).
        internal static void Leave(Member member)
        {
            if (member == null || !member.registered) return;
            member.registered = false;
            members.Remove(member);
            dirty = true;
        }

        static bool Draws(Member member) => member.count != 0 && member.owner &&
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
            if (members.Count == 0 && batches.Count == 0)
            {
                choice.Clear(); // the next draw of a chain that was there begins alone
                return;
            }
            drawing.Clear();
            foreach (var member in members)
                if (Draws(member)) drawing.Add(member);
            var described = choice.Members(drawing.Count);
            for (var index = 0; index < drawing.Count; ++index) Describe(drawing[index], ref described[index]);
            // The material's values (its CRC or fragment key costs a walk over its properties): only of members that they can keep apart.
            var needed = choice.NeedMaterial(drawing.Count);
            for (var index = 0; index < drawing.Count; ++index)
                if (needed[index] != 0) described[index].material = MaterialKey(drawing[index]);
            var result = choice.Group(drawing.Count, LiberaNative.LIBERA_DRAW_BATCHES_LONE_DRAWS_ITSELF); // a batch of one costs more than the plain draw
            for (var index = 0; index < drawing.Count; ++index) drawing[index].alone = result.lone[index] != 0;
            for (var index = 0u; index < result.releasedCount; ++index)
                if (batches.Remove(result.released[index], out var gone)) gone.Dispose();
            for (var index = 0u; index < result.hiddenCount; ++index)
                if (batches.TryGetValue(result.hidden[index], out var waits)) waits.Hide();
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
                if ((next.flags & LiberaNative.LIBERA_DRAW_BATCH_CHANGED) == 0 && batch.members != 0) continue;
                try
                {
                    Building?.Invoke();
                    Build(batch, chosen);
                }
                catch (Exception exception) when (exception is InvalidOperationException || exception is NotSupportedException)
                {
                    Debug.LogWarning("LiberaFX: a draw batch could not be built; its draws are drawn alone: " + exception.Message);
                    batch.Dispose();
                    batches.Remove(next.id);
                    failed.Add(next.id); // told after the loop: what Group returned is good until the next call
                    foreach (var member in chosen)
                    {
                        member.refused = true;
                        Leave(member);
                    }
                }
            }
            foreach (var id in failed) choice.Failed(id);
            failed.Clear();
        }

        static void Build(Batch batch, List<Member> list)
        {
            var first = list[0];
            batch.sprites ??= first.sprites.Twin();
            batch.sprites.MeshToEffect = first.sprites.MeshToEffect; // the basis is in the key
            var total = 0;
            foreach (var member in list) total += member.count;
            batch.sprites.DrawBatch(list, total, first.effectToWorld);
            // The box around every member's positions, grown by the reach past it that the batch measured.
            var positions = Union(list);
            var bounds = batch.sprites.DrawBounds(positions, MaxEstimate(list), first.effectToWorld);
            batch.sprites.Measure(total, positions, first.effectToWorld);
            // #307: one camera's copies show to that camera. The member that updated last answers (a paused effect's cameras
            // are out of date).
            var latest = first;
            foreach (var member in list)
                if (member.serial > latest.serial) latest = member;
            if (first.model != null)
            {
                batch.copies ??= first.model.NewCopies();
                batch.copies.expansion.Expand(batch.sprites.Instances, total, bounds);
                batch.copies.Show(first.model, first.effectToWorld, batch.sprites.Instances, batch.sprites.Parameters, latest.viewGroup);
                foreach (var submission in batch.copies.Submissions) (submission.viewOwner, submission.viewSort) = (latest.owner, latest.sort);
                first.statistics?.CpuModelGpuDraw(true);
            }
            else ShowSprites(batch, list, total, bounds, latest);
            batch.members = list.Count;
        }

        static unsafe void ShowSprites(Batch batch, List<Member> list, int total, Bounds bounds, Member latest)
        {
            var first = list[0];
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
                batch.submission.useMeshRendererLighting = first.prepared.engineMaterial;
            }
            var parts = batch.sprites.Parts;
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
                            batch.materialData[m] = *(Vector4*)values.custom;
                            batch.materialData[m + 1] = *(Vector4*)(values.custom + 4);
                            batch.materialData[m + 2] = *(Vector4*)(values.custom + 8);
                            batch.materialData[m + 3] = *(Vector4*)(values.custom + 12);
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
            var submission = batch.submission;
            submission.owner = first.owner;
            submission.sort = first.sort;
            submission.viewGroup = latest.viewGroup;
            submission.viewOwner = latest.owner;
            submission.viewSort = latest.sort;
            submission.Configure(first.quad, first.material, 0, first.layer, batch.statistics);
            submission.effectToWorld = first.effectToWorld;
            submission.SetProceduralInstances(total * parts, bounds);
            submission.enabled = true;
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
                if (batch.members == 0) continue;
                ++batchCount;
                memberCount += batch.members;
            }
        }
    }
}
