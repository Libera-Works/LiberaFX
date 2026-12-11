using System.Numerics;
using System.Text.Json.Nodes;
using LiberaGpu.Core;

// Constraint System (#108 stage 1, docs/design/constraints.md) on GPU particles: settings validation, lowering
// (InvMass, hidden solver words), export metadata, and a managed twin of the GpuConstraint kernels
// (Runtime/Shared/Shaders/GpuConstraint/GpuConstraint.lsl) that runs the sample programs step by step on
// slot-addressed buffers laid out by the compiled metadata, in float32 like the GPU.
internal static partial class Program
{
    private static void VerifyConstraintModel()
    {
        // Validation.
        var rope = GpuConstraintSamples.CreateRope();
        Check(GpuCompiler.Validate(rope).Count == 0, "The rope sample validates.");
        Reject(rope with { Constraints = rope.Constraints! with { Strand = 1 } }, "ConstraintSize");
        Reject(rope with { Constraints = rope.Constraints! with { Pattern = GpuConstraintPattern.Grid, Width = 0 } }, "ConstraintSize");
        Reject(rope with { Constraints = rope.Constraints! with { Pattern = (GpuConstraintPattern)7 } }, "ConstraintPattern");
        Reject(rope with { Constraints = rope.Constraints! with { Iterations = 0 } }, "ConstraintIterations");
        Reject(rope with { Constraints = rope.Constraints! with { Iterations = 33 } }, "ConstraintIterations");
        Reject(rope with { Constraints = rope.Constraints! with { Substeps = 9 } }, "ConstraintSubsteps");
        Reject(rope with { Constraints = rope.Constraints! with { Compliance = -1 } }, "ConstraintCompliance");
        Reject(rope with { Constraints = rope.Constraints! with { BendCompliance = double.NaN } }, "ConstraintCompliance");
        Reject(rope with { Constraints = rope.Constraints! with { Damping = 1.5 } }, "ConstraintDamping");
        Reject(rope with { Constraints = rope.Constraints! with { BreakStretch = 1 } }, "ConstraintBreak");
        Reject(rope with { Flow = rope.Flow.Where(f => f.Kind != FlowKind.Update).ToList(),
            Kernels = rope.Kernels.Where(k => k.Stage != KernelStage.Update).ToList() }, "ConstraintFlow");
        Reject(rope with { Attributes = [.. rope.Attributes.Where(a => a.Id != GpuConstraints.InvMassAttribute),
            new(GpuConstraints.InvMassAttribute, GpuType.Float3)], Kernels = [GpuSamples.CreateEmitter().Kernels[0], rope.Kernels[1] with { Writes = [], Nodes = [] }] },
            "ConstraintAttribute");
        var plain = GpuSamples.CreateEmitter();
        Reject(plain with { Attributes = [.. plain.Attributes, new(GpuConstraints.IdAttribute, GpuType.UInt)] }, "ConstraintAttribute");

        // Lowering and metadata.
        var compiled = GpuCompiler.Compile(rope);
        var metadata = compiled.Constraints!;
        Check(compiled.CustomFloatStride == 1 + 1 + 3 + 8, "InvMass, id, start position and eight rest lengths are 13 custom words.");
        Check(metadata.RestOffset + 8 <= compiled.CustomFloatStride && metadata.PrevOffset + 3 <= compiled.CustomFloatStride &&
            new[] { metadata.IdOffset, metadata.InvMassOffset, metadata.PrevOffset, metadata.RestOffset }.Distinct().Count() == 4,
            "Solver words are distinct and inside the custom stride.");
        Check(metadata is { Pattern: 0, Strand: 8, Iterations: 16, Substeps: 1, ScratchFloat4PerParticle: 5 }, "Metadata carries the settings.");
        var json = JsonNode.Parse(compiled.ExportMetadataJson())!;
        Check(json["constraints"]?["restOffset"]?.GetValue<int>() == metadata.RestOffset && json["version"]!.GetValue<int>() == GpuExportMetadata.CurrentVersion,
            "The export metadata has a constraints object (metadata version 1).");
        Check(!GpuCompiler.Serialize(rope).Contains(GpuConstraints.IdAttribute, StringComparison.Ordinal),
            "The authored program JSON keeps no hidden solver attributes.");
        Check(GpuCompiler.Compile(plain).Constraints is null && !GpuCompiler.Compile(plain).ExportMetadataJson().Contains("constraints"),
            "A program without constraints has no constraint metadata.");
        // Spawn writes InvMass = 1 when it does not write it (and keeps an authored write).
        var noInvMass = plain with { Constraints = new GpuConstraintSettings() };
        var lowered = GpuConstraints.Lower(noInvMass);
        var spawn = lowered.Kernels.Single(k => k.Stage == KernelStage.Spawn);
        var write = spawn.Writes.Single(w => w.Attribute == GpuConstraints.InvMassAttribute);
        Check(spawn.Nodes.Single(n => n.Id == write.Value).Value.SequenceEqual([1.0]), "Spawn writes InvMass = 1 by default.");
        Check(GpuConstraints.Lower(rope).Kernels.Single(k => k.Stage == KernelStage.Spawn).Writes.Count(w => w.Attribute == GpuConstraints.InvMassAttribute) == 1,
            "An authored InvMass write is kept.");
        Check(GpuCompiler.Compile(noInvMass).Constraints is not null, "Constraints compile without an authored InvMass.");

        // Partners from spawn order.
        var chain = new GpuConstraintSettings { Strand = 4, Bend = true };
        Check(GpuConstraints.Partner(chain, 4, 0) is null && GpuConstraints.Partner(chain, 3, 1) is null &&
            GpuConstraints.Partner(chain, 5, 0) == 4 && GpuConstraints.Partner(chain, 6, 5) is null && GpuConstraints.Partner(chain, 6, 4) == 4,
            "Chain partners stay within a strand.");
        var grid = new GpuConstraintSettings { Pattern = GpuConstraintPattern.Grid, Width = 3 };
        Check(GpuConstraints.Partner(grid, 2, 1) is null && GpuConstraints.Partner(grid, 3, 0) is null && GpuConstraints.Partner(grid, 4, 2) == 1 &&
            GpuConstraints.Partner(grid, 4, 3) == 7 && GpuConstraints.Partner(grid, 1, 2) is null && GpuConstraints.Partner(grid, 4, 4) is null,
            "Grid partners: neighbours in a row and the rows above and below; no bend links without Bend.");
        Check(GpuConstraints.Cost(GpuConstraintSamples.CreateCloth()) == 64UL * 8 * 16, "Cost = particles x links x iterations x substeps.");
    }

    private static void VerifyConstraintSolve()
    {
        // A hanging rope: the pinned ends stay put and every link stays near its rest length.
        var rope = new ConstraintTwin(GpuConstraintSamples.CreateRope(strand: 8, strands: 4));
        rope.Run(180, 1f / 60);
        for (var s = 0; s < 4; s++)
        {
            var pin = rope.Position(s * 8);
            Check(Vector3.Distance(pin, new Vector3(0, 0, s * 0.5f)) < 1e-6f, $"Pinned particle {s * 8} stays at its spawn position.");
        }
        var worst = rope.WorstStretch();
        Console.WriteLine($"  rope worst stretch {worst:P3}, end y {rope.Position(7).Y}");
        Check(worst < 0.06f, $"A 16-iteration rope stays within 6% of its rest lengths (worst {worst:P2}).");
        Check(rope.Position(7).Y < -0.3f, "The free end hangs down under gravity.");
        Check(MathF.Abs(rope.Position(7).Z - rope.Position(8).Z) > 0.4f, "Strands do not join (k = 7 and 8 are not linked).");
        Check(rope.AllFinite(), "The rope stays finite.");

        // Without the solver the same rope falls freely: the links really hold it.
        var loose = new ConstraintTwin(GpuConstraintSamples.CreateRope(strand: 8, strands: 1) with { Constraints = null });
        loose.Run(60, 1f / 60);
        Check(loose.Position(7).Y < -4f, "An unconstrained particle falls freely.");

        // Substeps and bend still converge; a cloth pinned along its top row hangs without tearing apart.
        var cloth = new ConstraintTwin(GpuConstraintSamples.CreateCloth(8, 8));
        cloth.Run(120, 1f / 60);
        Console.WriteLine($"  cloth worst stretch {cloth.WorstStretch():P3}");
        Check(cloth.WorstStretch() < 0.1f, $"The cloth stays within 10% of its rest lengths (worst {cloth.WorstStretch():P2}).");
        for (var column = 0; column < 8; column++)
            Check(Vector3.Distance(cloth.Position(column), new Vector3(column * 0.1f, 0, 0)) < 1e-6f, "The top row stays pinned.");
        var substepped = new ConstraintTwin(GpuConstraintSamples.CreateRope(strand: 8, strands: 1) is var r
            ? r with { Constraints = r.Constraints! with { Substeps = 4, Iterations = 4, Compliance = 1e-6 } } : r);
        substepped.Run(120, 1f / 60);
        Check(substepped.WorstStretch() < 0.1f && substepped.AllFinite(), "Substeps with a small compliance converge.");

        // XPBD: with a soft compliance the multipliers converge to C = -alpha~ lambda, so the sag depends on the
        // compliance, not on the iteration count (the old averaged projection got stiffer with more iterations).
        float SoftSag(int iterations)
        {
            var soft = new ConstraintTwin(GpuConstraintSamples.CreateRope(strand: 8, strands: 1) is var o
                ? o with { Constraints = o.Constraints! with { Iterations = iterations, Compliance = 1e-3 } } : o);
            soft.Run(240, 1f / 60);
            return soft.Position(7).Y;
        }
        var sag8 = SoftSag(8);
        var sag32 = SoftSag(32);
        Console.WriteLine($"  soft rope end y: 8 iterations {sag8}, 32 iterations {sag32}");
        Check(MathF.Abs(sag8 - sag32) < 0.02f * MathF.Abs(sag32), $"A soft rope's sag does not depend on the iteration count ({sag8} vs {sag32}).");

        // Break: the rest length is captured in the first step; the push stretches the link past 1.5 x rest in the second.
        var pairs = new ConstraintTwin(GpuConstraintSamples.CreateBreak());
        pairs.Run(1, 1f / 60);
        Check(MathF.Abs(pairs.Rest(1, 0) - 0.1f) < 1e-5f && MathF.Abs(pairs.Rest(0, 1) - 0.1f) < 1e-5f, "Both ends capture the same rest length.");
        pairs.Run(1, 1f / 60);
        Check(pairs.Rest(1, 0) == GpuConstraints.Broken && pairs.Rest(0, 1) == GpuConstraints.Broken, "Both ends break the link in the same pass.");
        pairs.Run(8, 1f / 60);
        Check(MathF.Abs(pairs.Position(1).X - 1.0f) < 1e-4f, $"After breaking the particle moves freely ({pairs.Position(1).X}).");
        Check(Vector3.Distance(pairs.Position(0), Vector3.Zero) < 1e-6f, "The pinned end stays put.");

        // The engine rules fixture: substeps keep the rope together; the lone particle keeps its Update velocity.
        var rules = new ConstraintTwin(GpuConstraintSamples.CreateRules());
        rules.Run(30, 1f / 60);
        Console.WriteLine($"  rules worst stretch {rules.WorstStretch():P3}, lone particle x {rules.Position(4).X} v {rules.Velocity(4)}");
        Check(rules.WorstStretch() < 0.08f && Vector3.Distance(rules.Position(0), Vector3.Zero) < 1e-6f, "The substepped rope holds and its pin stays.");
        Check(rules.Velocity(4) == new Vector3(1, 0, 0) && MathF.Abs(rules.Position(4).X - 0.5f) < 1e-4f,
            "A particle without a live link keeps its Update velocity and position (not solved or damped).");
        Check(rules.Rest(4, 1) == GpuConstraints.NotCaptured, "A link to a partner never born stays uncaptured.");

        // Rest lengths are captured once; ids bind from the ring cursor; a recycled slot unbinds the link.
        var twin = new ConstraintTwin(GpuConstraintSamples.CreateRope(strand: 4, strands: 2));
        twin.Run(1, 1f / 60);
        Check(twin.Rest(1, 1) > 0.09f && twin.Rest(1, 1) < 0.11f && twin.Rest(0, 0) == GpuConstraints.NotCaptured, "Rest lengths are captured; a link without a partner stays uncaptured.");
        Check(Enumerable.Range(0, 8).All(i => twin.BoundId(i) == i), "A burst binds slot i to spawn id i.");
        // Capacity 8, cursor back at slot 0 after the burst. Slot 2 dies; the next spawns skip live slots 0 and 1
        // (ids 8 and 9 are lost) and id 10 takes slot 2, which particle 1 still names as its partner id 2.
        twin.Kill(2);
        twin.Spawn(3);
        twin.Run(1, 1f / 60, spawn: false);
        Check(twin.BoundId(2) == 10, "A recycled slot binds the new spawn id.");
        var moved = twin.Position(1);
        twin.Run(1, 1f / 60, spawn: false);
        Check(twin.AllFinite() && twin.Position(1) != moved, "Particle 1 keeps simulating after its partners died or were recycled.");
    }

    /// <summary>Runs a constraint program like an engine: Spawn, Begin, Update, Solve x passes, Finish.</summary>
    private sealed class ConstraintTwin
    {
        private readonly GpuProgram program;
        private readonly KernelGraph spawnKernel, updateKernel;
        private readonly GpuConstraintMetadata? constraint;
        private readonly int capacity, stride;
        private readonly Dictionary<string, (int Offset, GpuType Type)> customs = new(StringComparer.Ordinal);
        private readonly Vector4[] positionAge, velocityLifetime, scratch;
        private readonly bool[] alive;
        private readonly uint[] custom;
        private uint cursor, total, pendingBurst;
        private float time;

        public ConstraintTwin(GpuProgram source)
        {
            var compiled = GpuCompiler.Compile(source);
            program = GpuConstraints.Lower(GpuGoalLowering.Lower(source));
            spawnKernel = program.Kernels.Single(k => k.Stage == KernelStage.Spawn);
            updateKernel = program.Kernels.Single(k => k.Stage == KernelStage.Update);
            constraint = compiled.Constraints;
            capacity = (int)program.Capacity;
            stride = compiled.CustomFloatStride;
            foreach (var (id, value) in ParticleAbi.ComputeExtendedLayout(program.Attributes).Offsets) customs[id] = (value.FloatOffset, value.Type);
            positionAge = new Vector4[capacity];
            velocityLifetime = new Vector4[capacity];
            scratch = new Vector4[GpuConstraints.ScratchFloat4PerParticle * capacity];
            alive = new bool[capacity];
            custom = new uint[capacity * Math.Max(stride, 1)];
            pendingBurst = source.InitialBurst ?? 0;
        }

        public Vector3 Position(int slot) => new(positionAge[slot].X, positionAge[slot].Y, positionAge[slot].Z);
        public Vector3 Velocity(int slot) => new(velocityLifetime[slot].X, velocityLifetime[slot].Y, velocityLifetime[slot].Z);
        public float Rest(int slot, int link) => BitConverter.UInt32BitsToSingle(custom[slot * stride + constraint!.RestOffset + link]);
        public long BoundId(int slot) => (long)custom[slot * stride + constraint!.IdOffset] - 1;
        public void Kill(int slot) => alive[slot] = false;
        public bool AllFinite() => Enumerable.Range(0, capacity).All(i => !alive[i] || float.IsFinite(positionAge[i].X + positionAge[i].Y + positionAge[i].Z));

        /// <summary>Largest |(|d| - r) / r| over live captured links.</summary>
        public float WorstStretch()
        {
            var worst = 0f;
            for (var i = 0; i < capacity; i++)
            {
                if (!alive[i] || custom[i * stride + constraint!.IdOffset] == 0) continue;
                var k = custom[i * stride + constraint.IdOffset] - 1;
                for (var link = 0; link < 8; link++)
                {
                    var j = Partner(k, link);
                    var rest = Rest(i, link);
                    if (j < 0 || rest <= 0) continue;
                    worst = Math.Max(worst, MathF.Abs(Vector3.Distance(Position(i), Position(j)) - rest) / rest);
                }
            }
            return worst;
        }

        /// <summary>Spawns <paramref name="count"/> particles at the ring cursor (alive slots are skipped, as the GPU does).</summary>
        public void Spawn(uint count)
        {
            for (var n = 0u; n < count; n++)
            {
                var slot = (int)((cursor + n) % capacity);
                if (alive[slot]) continue;
                alive[slot] = true;
                positionAge[slot] = new(0, 0, 0, 0);
                velocityLifetime[slot] = new(0, 0, 0, 1);
                for (var c = 0; c < stride; c++) custom[slot * stride + c] = 0;
                Evaluate(spawnKernel, slot, 0);
            }
            cursor = (cursor + count) % (uint)capacity;
            total += count;
        }

        public void Run(int steps, float dt, bool spawn = true)
        {
            for (var step = 0; step < steps; step++)
            {
                if (spawn && pendingBurst > 0) { Spawn(pendingBurst); pendingBurst = 0; }
                time += dt;
                if (constraint is not null) for (var i = 0; i < capacity; i++) Begin(i);
                for (var i = 0; i < capacity; i++)
                {
                    if (!alive[i]) continue;
                    positionAge[i].W += dt;
                    Evaluate(updateKernel, i, dt);
                }
                if (constraint is null) continue;
                var passes = constraint.Iterations * constraint.Substeps;
                for (var pass = 0; pass < passes; pass++)
                {
                    // Jacobi: every slot reads the previous pass and writes its own entry of the other half.
                    for (var i = 0; i < capacity; i++) Solve(i, (uint)pass, dt);
                }
                for (var i = 0; i < capacity; i++) Finish(i, (uint)passes, dt);
            }
        }

        private uint Word(int slot, int offset) => custom[slot * stride + offset];
        private void Store(int slot, int offset, uint value) => custom[slot * stride + offset] = value;
        private float InvMass(int slot)
        {
            var w = BitConverter.UInt32BitsToSingle(Word(slot, constraint!.InvMassOffset));
            return float.IsFinite(w) && w > 0 ? w : 0;
        }

        // GpuConstraint.lsl LiberaConstraintPartner: the partner's slot when it is spawned, alive and bound to it;
        // -1 without a partner or when it is not born yet, -2 when it died (or its slot holds another particle).
        private int Partner(uint k, int link)
        {
            var settings = program.Constraints!;
            if (GpuConstraints.Partner(settings, k, link) is not { } partner || partner >= total) return -1;
            var j = (int)(partner % capacity);
            return alive[j] && Word(j, constraint!.IdOffset) == partner + 1 ? j : -2;
        }

        private void Begin(int i)
        {
            if (!alive[i]) return;
            if (Word(i, constraint!.IdOffset) == 0)
            {
                if (total == 0 || i > total - 1) return;
                var k = total - 1 - (total - 1 - (uint)i) % (uint)capacity;
                Store(i, constraint.IdOffset, k + 1);
                for (var link = 0; link < 8; link++) Store(i, constraint.RestOffset + link, BitConverter.SingleToUInt32Bits(GpuConstraints.NotCaptured));
            }
            Store(i, constraint.PrevOffset, BitConverter.SingleToUInt32Bits(positionAge[i].X));
            Store(i, constraint.PrevOffset + 1, BitConverter.SingleToUInt32Bits(positionAge[i].Y));
            Store(i, constraint.PrevOffset + 2, BitConverter.SingleToUInt32Bits(positionAge[i].Z));
        }

        private static Vector3 Xyz(Vector4 v) => new(v.X, v.Y, v.Z);
        private static bool Finite(Vector3 v) => float.IsFinite(v.X) && float.IsFinite(v.Y) && float.IsFinite(v.Z);
        private int Row(int row, int slot) => row * capacity + slot;
        private Vector3 StepStart(int slot) => new(BitConverter.UInt32BitsToSingle(Word(slot, constraint!.PrevOffset)),
            BitConverter.UInt32BitsToSingle(Word(slot, constraint.PrevOffset + 1)), BitConverter.UInt32BitsToSingle(Word(slot, constraint.PrevOffset + 2)));

        // GpuConstraint.lsl LiberaConstraintSource: pass 0 predicts substep 0, later passes read the previous half.
        private Vector3 Source(int slot, uint pass)
        {
            if (pass != 0) return Xyz(scratch[Row((int)((pass - 1) & 1), slot)]);
            var updated = Position(slot);
            if (Word(slot, constraint!.IdOffset) == 0) return updated;
            var start = StepStart(slot);
            return Finite(start) ? start + (updated - start) / Math.Max(constraint.Substeps, 1) : updated;
        }

        // GpuConstraint.lsl SolveMain: one Jacobi XPBD iteration with per-link multipliers (rows 2-3) and the
        // substep start (row 4; w = 1 when the particle has a live link this step).
        private void Solve(int i, uint pass, float dt)
        {
            var c = constraint!;
            var xi = Source(i, pass);
            var target = Row((int)(pass & 1), i);
            var bound = Word(i, c.IdOffset);
            if (!alive[i] || bound == 0) { scratch[target] = new(xi, 1); return; }
            var iterations = (uint)Math.Max(c.Iterations, 1);
            var firstIteration = pass % iterations == 0;
            var lastIteration = pass % iterations == iterations - 1;
            var lastPass = pass + 1 >= iterations * (uint)Math.Max(c.Substeps, 1);
            var h = dt / c.Substeps;
            var solving = float.IsFinite(dt) && dt > 0 && float.IsFinite(h) && h > 0;
            var startRow = pass == 0 ? Vector4.Zero : scratch[Row(4, i)];
            var multipliers = new float[8];
            if (!firstIteration)
                for (var link = 0; link < 8; link++) multipliers[link] = scratch[Row(2 + link / 4, i)][link % 4];
            var updated = Position(i);
            var wi = InvMass(i);
            var inverseH2 = h > 0 ? 1 / (h * h) : 0;
            var degree = (c.Pattern == 1 ? 4f : 2f) * (c.Bend ? 2f : 1f);
            var omega = (float)GpuConstraints.Relaxation / degree;
            var sum = Vector3.Zero;
            var linked = false;
            for (var link = 0; link < 8; link++)
            {
                var rest = Rest(i, link);
                if (rest < -1.5f) continue;
                var j = Partner(bound - 1, link);
                if (j == -1) continue;
                if (j < 0) { Store(i, c.RestOffset + link, BitConverter.SingleToUInt32Bits(GpuConstraints.Broken)); continue; }
                if (rest < -0.5f)
                {
                    var captured = Vector3.Distance(updated, Position(j));
                    if (!float.IsFinite(captured)) continue;
                    rest = captured;
                    Store(i, c.RestOffset + link, BitConverter.SingleToUInt32Bits(rest));
                }
                linked = true;
                if (!solving) continue;
                var d = xi - Source(j, pass);
                var len = d.Length();
                if (c.BreakStretch > 0 && len > rest * (float)c.BreakStretch)
                {
                    Store(i, c.RestOffset + link, BitConverter.SingleToUInt32Bits(GpuConstraints.Broken));
                    continue;
                }
                if (!(len > 0)) continue;
                var alpha = (float)(GpuConstraints.IsBendSlot(link) ? c.BendCompliance : c.Compliance) * inverseH2;
                var denominator = wi + InvMass(j) + alpha;
                if (!(denominator > 0)) continue;
                var dlambda = omega * (-(len - rest) - alpha * multipliers[link]) / denominator;
                if (!float.IsFinite(dlambda)) continue;
                multipliers[link] += dlambda;
                sum += d * (wi * dlambda / len);
            }
            scratch[Row(2, i)] = new(multipliers[0], multipliers[1], multipliers[2], multipliers[3]);
            scratch[Row(3, i)] = new(multipliers[4], multipliers[5], multipliers[6], multipliers[7]);
            if (pass == 0)
            {
                var x0 = StepStart(i);
                startRow = new(Finite(x0) ? x0 : xi, linked ? 1 : 0);
            }
            var result = xi + sum;
            if (!Finite(result)) result = xi;
            var advance = lastIteration && !lastPass;
            if (advance)
            {
                var predicted = result + (result - Xyz(startRow));
                startRow = new(result, startRow.W);
                if (Finite(predicted)) result = predicted;
            }
            if (pass == 0 || advance) scratch[Row(4, i)] = startRow;
            scratch[target] = new(result, 1);
        }

        // GpuConstraint.lsl FinishMain: for a particle with a live link this step, the solved position and the last
        // substep's velocity; other particles keep their Update position and velocity.
        private void Finish(int i, uint passes, float dt)
        {
            var c = constraint!;
            var h = dt / c.Substeps;
            if (passes == 0 || !(float.IsFinite(dt) && dt > 0 && float.IsFinite(h) && h > 0)) return;
            if (!alive[i] || Word(i, c.IdOffset) == 0) return;
            var startRow = scratch[Row(4, i)];
            if (!(startRow.W > 0.5f)) return;
            var x = Xyz(scratch[Row((int)((passes - 1) & 1), i)]);
            var start = Xyz(startRow);
            var time = h;
            if (!Finite(x))
            {
                x = Position(i);
                start = StepStart(i);
                time = dt;
            }
            if (time > 0 && Finite(start))
            {
                var velocity = (x - start) * ((1 - Math.Clamp((float)c.Damping, 0, 1)) / time);
                if (Finite(velocity)) velocityLifetime[i] = new(velocity, velocityLifetime[i].W);
            }
            positionAge[i] = new(x, positionAge[i].W);
        }

        // The sample kernels' ops on one particle, with the reference math; stores happen last.
        private void Evaluate(KernelGraph kernel, int slot, float dt)
        {
            var values = new Dictionary<string, float[]>(StringComparer.Ordinal);
            var nodes = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
            float[] Read(string attribute) => attribute switch
            {
                "Position" => [positionAge[slot].X, positionAge[slot].Y, positionAge[slot].Z],
                "Velocity" => [velocityLifetime[slot].X, velocityLifetime[slot].Y, velocityLifetime[slot].Z],
                "Age" => [positionAge[slot].W],
                "Lifetime" => [velocityLifetime[slot].W],
                _ when customs.TryGetValue(attribute, out var c) => Enumerable.Range(0, ParticleAbi.FloatComponentCount(c.Type))
                    .Select(lane => BitConverter.UInt32BitsToSingle(custom[slot * stride + c.Offset + lane])).ToArray(),
                _ => [0, 0, 0, 0]
            };
            float[] Value(string id)
            {
                if (values.TryGetValue(id, out var cached)) return cached;
                var node = nodes[id];
                var inputs = node.Inputs.Select(Value).ToArray();
                var width = ParticleAbi.FloatComponentCount(node.Type);
                float Lane(int input, int lane) => inputs[input].Length == 1 ? inputs[input][0] : inputs[input][lane];
                float[] Map(Func<int, float> lane) => Enumerable.Range(0, width).Select(lane).ToArray();
                var result = node.Op switch
                {
                    GpuOp.Constant => node.Value.Select(value => (float)value).ToArray(),
                    GpuOp.ReadAttribute => Read(node.Attribute!),
                    GpuOp.ReadUniform => node.Uniform switch
                    {
                        "deltaTime" => [dt], "time" => [time], "particleId" => [slot], "emitterPosition" => [0, 0, 0],
                        _ => throw new InvalidOperationException($"The constraint twin has no uniform {node.Uniform}.")
                    },
                    GpuOp.Add => Map(lane => Lane(0, lane) + Lane(1, lane)),
                    GpuOp.Sub => Map(lane => Lane(0, lane) - Lane(1, lane)),
                    GpuOp.Mul => Map(lane => Lane(0, lane) * Lane(1, lane)),
                    GpuOp.Div => Map(lane => Lane(1, lane) == 0 ? 0 : Lane(0, lane) / Lane(1, lane)),
                    GpuOp.Min => Map(lane => Math.Min(Lane(0, lane), Lane(1, lane))),
                    GpuOp.Max => Map(lane => Math.Max(Lane(0, lane), Lane(1, lane))),
                    GpuOp.Mod => Map(lane => GpuMath.Mod(Lane(0, lane), Lane(1, lane))),
                    GpuOp.Floor => Map(lane => GpuMath.Floor(Lane(0, lane))),
                    GpuOp.Compose => inputs.SelectMany(input => input).ToArray(),
                    GpuOp.Component => [inputs[0][node.ComponentIndex!.Value]],
                    _ => throw new InvalidOperationException($"The constraint twin does not run {node.Op}.")
                };
                values[id] = result;
                return result;
            }
            var stores = kernel.Writes.Select(write => (write.Attribute, Value: Value(write.Value))).ToArray();
            foreach (var (attribute, value) in stores)
            {
                if (attribute == "Position") positionAge[slot] = new(value[0], value[1], value[2], positionAge[slot].W);
                else if (attribute == "Velocity") velocityLifetime[slot] = new(value[0], value[1], value[2], velocityLifetime[slot].W);
                else if (attribute == "Lifetime") velocityLifetime[slot].W = value[0];
                else if (customs.TryGetValue(attribute, out var c))
                    for (var lane = 0; lane < value.Length; lane++) custom[slot * stride + c.Offset + lane] = BitConverter.SingleToUInt32Bits(value[lane]);
            }
        }
    }
}
