namespace LiberaFx.Converter.Gpu;

/// <summary>
/// The longest life a program's particles can have (#290, docs/design/game-api.md §6): what Finish waits for. An
/// interval is kept for every component of every value (a constant is one number, random 0 to 1, an F-Curve its table's
/// range, a value the game or a Field supplies has no bound) and for every attribute over Spawn and any number of
/// Updates. The result is never too short; a value the analysis cannot bound gives <see cref="Unknown"/>.
/// </summary>
public static class GpuLifetimeBound
{
    /// <summary>#562: the seconds a particle lives when no kernel writes its Lifetime, on the CPU and the GPU.</summary>
    public const float DefaultLifetime = 2;

    /// <summary>No upper bound is known: particles may live forever.</summary>
    public const double Unknown = double.PositiveInfinity;

    /// <summary>Rounding between this analysis (double) and the GPU (float).</summary>
    private const double Slack = 1e-5;
    private const int WidenAfter = 4;

    public readonly record struct Range(double Low, double High)
    {
        public static readonly Range Any = new(double.NegativeInfinity, double.PositiveInfinity);
        public static readonly Range Zero = new(0, 0);
        public static readonly Range Unit = new(0, 1);
        public static readonly Range Signed = new(-1, 1);
        public static readonly Range NotNegative = new(0, double.PositiveInfinity);
        public bool Finite => double.IsFinite(Low) && double.IsFinite(High);
        public bool Contains(double value) => Low <= value && value <= High;
        public Range Join(Range other) => new(Math.Min(Low, other.Low), Math.Max(High, other.High));
    }

    /// <summary>Seconds from a particle's birth to its death at the latest, or <see cref="Unknown"/>.</summary>
    /// <param name="finishing">#465: from the moment on when the effect is finishing, which lets go of particles that stay.</param>
    public static double Of(GpuProgram program, bool finishing = false)
    {
        var lowered = GpuCompiler.MaterializeUnconnectedDefaults(GpuCompiler.Lower(program));
        KernelGraph? Kernel(FlowKind kind) => lowered.Flow.FirstOrDefault(step => step.Kind == kind)?.Kernel is { } id
            ? lowered.Kernels.FirstOrDefault(kernel => kernel.Id == id) : null;
        var spawn = Kernel(FlowKind.Spawn);
        var update = Kernel(FlowKind.Update);
        // Without Update nothing ages or removes a particle.
        if (update is null) return Unknown;

        var state = lowered.Attributes.ToDictionary(item => item.Id, item => Born(item), StringComparer.Ordinal);
        if (spawn is not null) Write(state, new Evaluation(spawn, state, lowered.Capacity, finishing), join: false);
        for (var pass = 0; ; pass++)
        {
            var before = state.ToDictionary(item => item.Key, item => item.Value.ToArray(), StringComparer.Ordinal);
            Write(state, new Evaluation(update, state, lowered.Capacity, finishing), join: true);
            var changed = false;
            foreach (var (id, lanes) in state)
                for (var lane = 0; lane < lanes.Length; lane++)
                {
                    var old = before[id][lane];
                    if (lanes[lane] == old) continue;
                    changed = true;
                    // Still growing: it grows with every step.
                    if (pass >= WidenAfter)
                        lanes[lane] = new(lanes[lane].Low < old.Low ? double.NegativeInfinity : old.Low,
                            lanes[lane].High > old.High ? double.PositiveInfinity : old.High);
                }
            if (!changed) break;
        }
        var life = state["Lifetime"][0].High;
        if (!double.IsFinite(life)) return Unknown;
        // Age starts at 0 or more. Without an Age write it grows by the step's time; with one, by at least `rate` times it.
        var rate = update.Writes.FirstOrDefault(write => write.Attribute == "Age") is { } age
            ? new Evaluation(update, state, lowered.Capacity, finishing).AgeRate(age.Value) ?? 0 : 1;
        if (!(rate > 0)) return Unknown;
        var bound = Math.Max(life, 0) / rate;
        return double.IsFinite(bound) ? bound + Math.Max(bound, 1) * Slack : Unknown;
    }

    private static Range[] Born(AttributeDeclaration attribute)
    {
        var lanes = Enumerable.Repeat(Range.Zero, GpuOperationRegistry.Components(attribute.Type)).ToArray();
        switch (attribute.Id)
        {
            case "Position": Array.Fill(lanes, Range.Any); break;
            case "Color" or "Size" or "Alive": Array.Fill(lanes, new(1, 1)); break;
            case "Lifetime": Array.Fill(lanes, new(DefaultLifetime, DefaultLifetime)); break;
            case "Seed": Array.Fill(lanes, new(0, uint.MaxValue)); break;
        }
        return lanes;
    }

    private static void Write(Dictionary<string, Range[]> state, Evaluation evaluation, bool join)
    {
        var written = evaluation.Kernel.Writes.Select(write => (write.Attribute, Lanes: evaluation.Value(write.Value))).ToArray();
        foreach (var (attribute, lanes) in written)
        {
            if (!state.TryGetValue(attribute, out var current)) continue;
            for (var lane = 0; lane < current.Length; lane++)
            {
                var next = lanes.Length == 1 ? lanes[0] : lane < lanes.Length ? lanes[lane] : Range.Zero;
                current[lane] = join ? current[lane].Join(next) : next;
            }
        }
    }

    private sealed class Evaluation(KernelGraph kernel, IReadOnlyDictionary<string, Range[]> state, uint capacity, bool finishing)
    {
        private readonly Dictionary<string, GpuNode> _nodes = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        private readonly Dictionary<string, Range[]> _values = new(StringComparer.Ordinal);

        public KernelGraph Kernel => kernel;
        private IReadOnlyDictionary<string, Range[]> State => state;

        public Range[] Value(string id)
        {
            if (_values.TryGetValue(id, out var known)) return known;
            var node = _nodes[id];
            var width = GpuOperationRegistry.Components(node.Type);
            var lanes = Evaluate(node, width);
            if (lanes.Length == 1 && width > 1) lanes = Enumerable.Repeat(lanes[0], width).ToArray();
            for (var lane = 0; lane < lanes.Length; lane++)
                if (double.IsNaN(lanes[lane].Low) || double.IsNaN(lanes[lane].High)) lanes[lane] = Range.Any;
            return _values[id] = lanes;
        }

        private static Range Lane(Range[] lanes, int lane) => lanes.Length == 1 ? lanes[0] : lane < lanes.Length ? lanes[lane] : Range.Zero;

        private Range[] Evaluate(GpuNode node, int width) =>
            Rules.TryGetValue(node.Op, out var rule) ? rule(this, node, width) : [Range.Any];

        private Range[] Input(GpuNode node, int index) => Value(node.Inputs[index]);

        private delegate Range[] Rule(Evaluation evaluation, GpuNode node, int width);

        /// <summary>A rule that works lane by lane on the node's inputs.</summary>
        private static Rule Each(Func<Func<int, Range>, Range> operation) => (evaluation, node, width) =>
        {
            var inputs = node.Inputs.Select(evaluation.Value).ToArray();
            return Enumerable.Range(0, width).Select(lane => operation(index => Lane(inputs[index], lane))).ToArray();
        };
        private static Rule Fixed(double low, double high) => (_, _, _) => [new(low, high)];
        private static readonly Rule Unit = Fixed(0, 1), NotNegative = (_, _, _) => [Range.NotNegative], Circular = Fixed(-1.0001, 1.0001),
            Exponential = Each(x => Wider(new(0, Math.Exp(x(0).High)))), Power = Each(x => Pow(x(0), x(1)));

        /// <summary>
        /// What is known about an operator's result (#319). An operator without a rule can give anything: noise, Fields,
        /// Scene Depth, Point Set values, matrices, and every new operator until it gets one.
        /// </summary>
        private static readonly Dictionary<GpuOp, Rule> Rules = new()
        {
            [GpuOp.Constant] = (_, node, width) => Enumerable.Range(0, width).Select(lane =>
            {
                var value = node.Value.Count == 1 ? node.Value[0] : lane < node.Value.Count ? node.Value[lane] : 0;
                return new Range(value, value);
            }).ToArray(),
            [GpuOp.ReadAttribute] = (self, node, _) => self.State.TryGetValue(node.Attribute!, out var own) ? own.ToArray() : [Range.Any],
            // Another particle, alive or not: an empty slot reads zero.
            [GpuOp.ReadAttributeById] = (self, node, _) =>
                self.State.TryGetValue(node.Attribute!, out var other) ? other.Select(lane => lane.Join(Range.Zero)).ToArray() : [Range.Any],
            [GpuOp.ReadUniform] = (self, node, _) => [self.Uniform(node.Uniform)],
            [GpuOp.Reroute] = (self, node, _) => self.Input(node, 0).ToArray(),
            [GpuOp.Component] = (self, node, _) => [Lane(self.Input(node, 0), node.ComponentIndex ?? 0)],
            [GpuOp.Compose] = (self, node, width) => node.Inputs.SelectMany(self.Value).Take(width).ToArray(),
            [GpuOp.Select] = (self, node, width) =>
            {
                var condition = self.Input(node, 0)[0];
                var (yes, no) = (self.Input(node, 1), self.Input(node, 2));
                return Enumerable.Range(0, width).Select(lane => condition == new Range(1, 1) ? Lane(yes, lane)
                    : condition == Range.Zero ? Lane(no, lane) : Lane(yes, lane).Join(Lane(no, lane))).ToArray();
            },
            [GpuOp.Random] = Unit, [GpuOp.Frac] = Unit, [GpuOp.Saturate] = Unit, [GpuOp.Smoothstep] = Unit, [GpuOp.ReadParticleFound] = Unit,
            [GpuOp.RandomInteger] = (self, node, _) => // both ends are rounded down
            {
                var ends = self.Input(node, 2);
                var both = Lane(ends, 0).Join(Lane(ends, 1));
                return [new(Math.Floor(both.Low), Math.Floor(both.High))];
            },
            [GpuOp.GreaterThan] = (self, node, _) => [Compare(self.Input(node, 1)[0], self.Input(node, 0)[0])],
            [GpuOp.LessThan] = (self, node, _) => [Compare(self.Input(node, 0)[0], self.Input(node, 1)[0])],
            [GpuOp.Sin] = Circular, [GpuOp.Cos] = Circular, [GpuOp.FSin] = Circular, [GpuOp.FCos] = Circular,
            [GpuOp.Sign] = Circular, [GpuOp.Normalize] = Circular,
            // The elastic and back curves leave 0 to 1 by less than 0.5; t is clamped.
            [GpuOp.Ease] = Fixed(-1, 2),
            // Smoothstep, and each speed by at most 4 / 27 (Formulas.lsl).
            [GpuOp.EaseSpeeds] = Each(x => Sum(Sum(Range.Unit, Multiply(x(1), new(0, 4 / 27d))), Multiply(x(2), new(-4 / 27d, 0)))),
            [GpuOp.PointSetCount] = NotNegative,
            [GpuOp.Add] = Each(x => new(x(0).Low + x(1).Low, x(0).High + x(1).High)),
            [GpuOp.Sub] = Each(x => new(x(0).Low - x(1).High, x(0).High - x(1).Low)),
            [GpuOp.Mul] = Each(x => Multiply(x(0), x(1))),
            [GpuOp.Mad] = Each(x => Sum(Multiply(x(0), x(1)), x(2))),
            [GpuOp.Div] = Each(x => Divide(x(0), x(1))),
            [GpuOp.Min] = Each(x => new(Math.Min(x(0).Low, x(1).Low), Math.Min(x(0).High, x(1).High))),
            [GpuOp.Max] = Each(x => new(Math.Max(x(0).Low, x(1).Low), Math.Max(x(0).High, x(1).High))),
            [GpuOp.Clamp] = Each(x => new(Math.Min(Math.Max(x(0).Low, x(1).Low), x(2).Low), Math.Min(Math.Max(x(0).High, x(1).High), x(2).High))),
            [GpuOp.Lerp] = Each(x => x(2).Low >= 0 && x(2).High <= 1 ? x(0).Join(x(1))
                : Sum(x(0), Multiply(new(x(1).Low - x(0).High, x(1).High - x(0).Low), x(2)))),
            [GpuOp.Abs] = Each(x => x(0).Low >= 0 ? x(0) : new(x(0).High <= 0 ? -x(0).High : 0, Math.Max(-x(0).Low, x(0).High))),
            [GpuOp.Floor] = Each(x => new(Math.Floor(x(0).Low), Math.Floor(x(0).High))),
            [GpuOp.Ceil] = Each(x => new(Math.Ceiling(x(0).Low), Math.Ceiling(x(0).High))),
            [GpuOp.Round] = Each(x => new(Math.Floor(x(0).Low), Math.Ceiling(x(0).High))),
            [GpuOp.Mod] = Each(x =>
            {
                var limit = Math.Max(Math.Abs(x(1).Low), Math.Abs(x(1).High));
                return new(x(0).Low >= 0 ? 0 : Math.Max(-limit, x(0).Low), x(0).High <= 0 ? 0 : Math.Min(limit, x(0).High));
            }),
            [GpuOp.Sqrt] = Each(x => new(Math.Sqrt(Math.Max(0, x(0).Low)), Math.Sqrt(Math.Max(0, x(0).High)))),
            // A result that is not finite reads 0.
            [GpuOp.Exp] = Exponential, [GpuOp.FExp] = Exponential,
            [GpuOp.Pow] = Power, [GpuOp.FPow] = Power,
            [GpuOp.Length] = (self, node, _) => [Wider(new(0, Math.Sqrt(self.Input(node, 0)
                .Sum(lane => Math.Pow(Math.Max(Math.Abs(lane.Low), Math.Abs(lane.High)), 2)))))],
            [GpuOp.Distance] = NotNegative,
            [GpuOp.Dot] = (self, node, _) =>
            {
                var (left, right) = (self.Input(node, 0), self.Input(node, 1));
                return [Enumerable.Range(0, Math.Max(left.Length, right.Length))
                    .Select(lane => Multiply(Lane(left, lane), Lane(right, lane))).Aggregate(Range.Zero, Sum)];
            },
            [GpuOp.Remap] = (self, node, _) =>
            {
                var (value, source, target) = (self.Input(node, 0)[0], self.Input(node, 1), self.Input(node, 2));
                var amount = Divide(new(value.Low - source[0].High, value.High - source[0].Low),
                    new(source[1].Low - source[0].High, source[1].High - source[0].Low));
                return [amount.Low >= 0 && amount.High <= 1 ? target[0].Join(target[1])
                    : Sum(target[0], Multiply(amount, new(target[1].Low - target[0].High, target[1].High - target[0].Low)))];
            },
            [GpuOp.FCurve] = (_, node, _) =>
            {
                var table = node.CurveTable ?? (node.Curve ?? GpuCurveData.DefaultLinear()).Table();
                var levels = Enumerable.Range(0, table.Samples).Select(index =>
                    (double)table.Lookup(table.TimeMin + (float)(index * (double)GpuCurveTable.SubSteps / table.StepsPerSecond))).ToArray();
                return [Wider(new(levels.Min(), levels.Max()))];
            }
        };

        private static Range Pow(Range a, Range b)
        {
            if (!(a.Low > 0) && !(a.Low == 0 && b.Low >= 0) || !a.Finite || !b.Finite) return Range.Any;
            double[] corners = [Math.Pow(a.Low, b.Low), Math.Pow(a.Low, b.High), Math.Pow(a.High, b.Low), Math.Pow(a.High, b.High), 0];
            return Wider(new(corners.Min(), Math.Max(corners.Max(), a.Low == 0 && b.Low == 0 ? 1 : 0)));
        }

        private Range Uniform(string? name) => name switch
        {
            "deltaTime" or "time" => Range.NotNegative,
            "particleId" => new(0, Math.Max(0, capacity - 1.0)),
            GpuBirthNumber.Uniform => Range.NotNegative,
            "spawnIndex" => new(-1, Math.Max(0, capacity - 1.0)),
            "qualityTier" => new(0, 4),
            "isFinishing" when finishing => new(1, 1),
            "isFinishing" or "finishProgress" => Range.Unit,
            "timeSinceFinish" => Range.NotNegative,
            _ => Range.Any
        };

        // below < above: 1 when it always holds, 0 when it never does.
        private static Range Compare(Range below, Range above) =>
            below.High < above.Low ? new(1, 1) : below.Low >= above.High ? Range.Zero : Range.Unit;

        private static Range Sum(Range a, Range b) => new(a.Low + b.Low, a.High + b.High);
        private static Range Wider(Range range) =>
            new(range.Low - Math.Abs(range.Low) * Slack, range.High + Math.Abs(range.High) * Slack);

        // Every value is finite, so 0 times an unbounded side is 0.
        private static double Product(double a, double b) => a == 0 || b == 0 ? 0 : a * b;
        private static Range Multiply(Range a, Range b)
        {
            double[] corners = [Product(a.Low, b.Low), Product(a.Low, b.High), Product(a.High, b.Low), Product(a.High, b.High)];
            return new(corners.Min(), corners.Max());
        }

        // Division by exactly 0 gives 0; a divisor that can come close to 0 has no bound.
        private static Range Divide(Range a, Range b)
        {
            if (b == Range.Zero || a == Range.Zero) return Range.Zero;
            if (b.Contains(0)) return Range.Any;
            return Multiply(a, new(1 / b.High, 1 / b.Low));
        }

        /// <summary>r when value &gt;= Age + r × the step's time in every step, else null.</summary>
        public double? AgeRate(string id)
        {
            var node = _nodes[id];
            switch (node.Op)
            {
                case GpuOp.ReadAttribute when node.Attribute == "Age": return 0;
                case GpuOp.Reroute: return AgeRate(node.Inputs[0]);
                case GpuOp.Add:
                    if (AgeRate(node.Inputs[0]) is { } first && StepRate(node.Inputs[1]) is { } second) return first + second;
                    return AgeRate(node.Inputs[1]) is { } third && StepRate(node.Inputs[0]) is { } fourth ? third + fourth : null;
                case GpuOp.Max:
                    return (AgeRate(node.Inputs[0]), AgeRate(node.Inputs[1])) switch
                    {
                        ({ } a, { } b) => Math.Max(a, b),
                        var (a, b) => a ?? b
                    };
                case GpuOp.Select when Value(node.Inputs[0])[0] == new Range(1, 1): return AgeRate(node.Inputs[1]);
                case GpuOp.Select:
                    return AgeRate(node.Inputs[1]) is { } yes && AgeRate(node.Inputs[2]) is { } no ? Math.Min(yes, no) : null;
                default: return null;
            }
        }

        /// <summary>r when value &gt;= r × the step's time in every step (0: at least not negative), else null.</summary>
        private double? StepRate(string id)
        {
            var node = _nodes[id];
            var atLeastZero = Value(id)[0].Low >= 0 ? 0d : (double?)null;
            double? Scaled(string step, string factor) =>
                StepRate(step) is { } rate && Value(factor)[0] is { Low: >= 0 } range ? rate * range.Low : null;
            return node.Op switch
            {
                GpuOp.ReadUniform when node.Uniform == "deltaTime" => 1,
                GpuOp.Reroute => StepRate(node.Inputs[0]),
                GpuOp.Add => StepRate(node.Inputs[0]) is { } a && StepRate(node.Inputs[1]) is { } b ? a + b : atLeastZero,
                GpuOp.Mul => Scaled(node.Inputs[0], node.Inputs[1]) is { } left and > 0 ? left
                    : Scaled(node.Inputs[1], node.Inputs[0]) ?? atLeastZero,
                GpuOp.Div => StepRate(node.Inputs[0]) is { } rate && Value(node.Inputs[1])[0] is { Low: > 0 } by && double.IsFinite(by.High)
                    ? rate / by.High : atLeastZero,
                GpuOp.Select => StepRate(node.Inputs[1]) is { } yes && StepRate(node.Inputs[2]) is { } no ? Math.Min(yes, no) : atLeastZero,
                _ => atLeastZero
            };
        }
    }
}
