using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Gpu;

public static partial class GpuRenderGraph
{
    /// <summary>
    /// #562: rotations and matrices, made of operators; Core/Source/Math/LbTypedRotation.cpp and LbTypedMath.cpp are the CPU's. A zero
    /// quaternion is no rotation. Sines and cosines are the GPU's, so a quarter turn is not exact to the last bit.
    /// </summary>
    private sealed partial class GpuRenderKernelBuilder
    {
        private const double GimbalTolerance = 1.0 / 4096, SlerpLinearDot = 1 - 1.0 / 4096, InverseTolerance = 1.0 / 1048576;

        private static void AddRotationNodes(Action<Action<Translation>, ReadOnlySpan<string>> add)
        {
            void Add(string name, Func<Rotations, Translation, string> value) => add(t => t.Output(value(new(t.Builder), t)), [name]);
            Add("QuaternionIdentity", (r, _) => r.Identity);
            Add("QuaternionCompose", (r, t) => r.Four(t.Input("x", GpuType.Float), t.Input("y", GpuType.Float), t.Input("z", GpuType.Float), t.Input("w", GpuType.Float)));
            Add("QuaternionNormalize", (r, t) => r.Unit(t.Input("q")));
            Add("QuaternionConjugate", (r, t) => r.Conjugate(t.Input("q")));
            Add("QuaternionInverse", (r, t) => r.Inverse(t.Input("q")));
            Add("QuaternionMultiply", (r, t) => r.Multiply(t.Input("a"), t.Input("b")));
            Add("QuaternionFromEuler", (r, t) => r.FromEuler(t.Input("euler", GpuType.Float3)));
            Add("QuaternionToEuler", (r, t) => r.ToEuler(t.Input("q", GpuType.Float4)));
            Add("QuaternionAxisAngle", (r, t) => r.AxisAngle(t.Input("axis", GpuType.Float3), t.Input("angle", GpuType.Float)));
            Add("QuaternionSlerp", (r, t) => r.Slerp(t.Input("a"), t.Input("b"), t.Input("t", GpuType.Float)));
            Add("QuaternionRotateVector", (r, t) => r.Rotate(t.Input("q", GpuType.Float4), t.Input("vector", GpuType.Float3)));
            for (var index = 0; index < 4; index++)
            {
                var row = index;
                Add($"MatrixRuntimeTransformRow{row}", (r, t) => r.TransformRow(t, 0, row));
                Add($"MatrixRuntimeOrderedTransformRow{row}", (r, t) => r.TransformRow(t, (int)(t.Builder.Known(t.Input("order", GpuType.Float)) ??
                    throw new InvalidDataException($"The order of '{t.Node.Name}' is not a number."))[0], row));
                Add($"MatrixRuntimeInverseRow{row}", (r, t) => r.InverseMatrix(t).Rows[row]);
            }
            Add("MatrixRuntimeInverseValid", (r, t) => r.InverseMatrix(t).Valid);
        }

        /// <summary>The value of a constant.</summary>
        private IReadOnlyList<double>? Known(string id) => _nodes.FirstOrDefault(node => node.Id == id) is { Op: GpuOp.Constant } node ? node.Value : null;

        private readonly struct Rotations(GpuRenderKernelBuilder builder)
        {
            private string One(GpuOp op, params string[] inputs) => builder.Emit(op, GpuType.Float, inputs);
            private string On(GpuType type, GpuOp op, params string[] inputs) => builder.Emit(op, type, inputs);
            private string Number(double value) => builder.Scalar(value);
            private string Lane(string value, int lane) => builder.Component(value, lane);
            private string Add(string a, string b) => One(GpuOp.Add, a, b);
            private string Sub(string a, string b) => One(GpuOp.Sub, a, b);
            private string Mul(string a, string b) => One(GpuOp.Mul, a, b);
            private string Minus(string a) => Sub(Number(0), a);
            private string Three(params string[] lanes) => On(GpuType.Float3, GpuOp.Compose, lanes);
            public string Four(params string[] lanes) => On(GpuType.Float4, GpuOp.Compose, lanes);
            private string Scaled(string vector, GpuType type, string by) => On(type, GpuOp.Mul, vector, builder.Coerce(by, type));
            private string Over(string a, string b) => On(GpuType.Bool, GpuOp.GreaterThan, a, b);

            public string Identity => builder.Constant(GpuType.Float4, 0, 0, 0, 1);

            /// <summary>Normalize gives 0 for 0 and for a value that is not a number.</summary>
            private (string Value, string Valid) Direction(string value, GpuType type)
            {
                var unit = On(type, GpuOp.Normalize, value);
                return (unit, Over(One(GpuOp.Dot, unit, unit), Number(0.5)));
            }

            public string Unit(string q)
            {
                var (unit, valid) = Direction(q, GpuType.Float4);
                return On(GpuType.Float4, GpuOp.Select, valid, unit, Identity);
            }

            public string Conjugate(string q) => On(GpuType.Float4, GpuOp.Mul, q, builder.Constant(GpuType.Float4, -1, -1, -1, 1));

            public string Inverse(string q)
            {
                var (unit, valid) = Direction(q, GpuType.Float4);
                var turned = On(GpuType.Float4, GpuOp.Div, Conjugate(unit), builder.Coerce(One(GpuOp.Length, q), GpuType.Float4));
                return On(GpuType.Float4, GpuOp.Select, valid, turned, Identity);
            }

            public string Multiply(string a, string b)
            {
                var (ax, ay, az, aw) = (Lane(a, 0), Lane(a, 1), Lane(a, 2), Lane(a, 3));
                var (bx, by, bz, bw) = (Lane(b, 0), Lane(b, 1), Lane(b, 2), Lane(b, 3));
                return Four(Sub(Add(Add(Mul(aw, bx), Mul(ax, bw)), Mul(ay, bz)), Mul(az, by)), Add(Add(Sub(Mul(aw, by), Mul(ax, bz)), Mul(ay, bw)), Mul(az, bx)),
                    Add(Sub(Add(Mul(aw, bz), Mul(ax, by)), Mul(ay, bx)), Mul(az, bw)), Sub(Sub(Sub(Mul(aw, bw), Mul(ax, bx)), Mul(ay, by)), Mul(az, bz)));
            }

            /// <summary>Whole turns go first, so that a large angle keeps its precision.</summary>
            private (string Sine, string Cosine) Turn(string degrees)
            {
                var radians = Mul(One(GpuOp.Mod, degrees, Number(360)), Number(Math.PI / 180));
                return (One(GpuOp.Sin, radians), One(GpuOp.Cos, radians));
            }

            public string FromEuler(string degrees)
            {
                var (sx, cx) = Turn(Mul(Lane(degrees, 0), Number(-0.5)));
                var (sy, cy) = Turn(Mul(Lane(degrees, 1), Number(-0.5)));
                var (sz, cz) = Turn(Mul(Lane(degrees, 2), Number(0.5)));
                var (x, y, z, w) = (Mul(cy, sx), Mul(sy, cx), Minus(Mul(sy, sx)), Mul(cy, cx));
                return Four(Sub(Mul(cz, x), Mul(sz, y)), Add(Mul(cz, y), Mul(sz, x)), Add(Mul(cz, z), Mul(sz, w)), Sub(Mul(cz, w), Mul(sz, z)));
            }

            public string AxisAngle(string axis, string degrees)
            {
                var (unit, valid) = Direction(axis, GpuType.Float3);
                var (sine, cosine) = Turn(Mul(degrees, Number(0.5)));
                var part = Scaled(unit, GpuType.Float3, sine);
                return On(GpuType.Float4, GpuOp.Select, valid, Four(Lane(part, 0), Lane(part, 1), Lane(part, 2), cosine), Identity);
            }

            /// <summary>v + 2w (u x v) + 2u x (u x v).</summary>
            public string Rotate(string q, string vector)
            {
                var unit = Unit(q);
                var axis = Three(Lane(unit, 0), Lane(unit, 1), Lane(unit, 2));
                var across = Scaled(On(GpuType.Float3, GpuOp.Cross, axis, vector), GpuType.Float3, Number(2));
                return On(GpuType.Float3, GpuOp.Add, On(GpuType.Float3, GpuOp.Add, vector, Scaled(across, GpuType.Float3, Lane(unit, 3))),
                    On(GpuType.Float3, GpuOp.Cross, axis, across));
            }

            private string Degrees(string y, string x) => Mul(One(GpuOp.FAtan2, y, x), Number(180 / Math.PI));

            private string Wrapped(string degrees) => One(GpuOp.Select, On(GpuType.Bool, GpuOp.LessThan, degrees, Number(180)), degrees, Sub(degrees, Number(360)));

            public string ToEuler(string q)
            {
                var unit = Unit(q);
                var (x, y, z, w) = (Lane(unit, 0), Lane(unit, 1), Lane(unit, 2), Lane(unit, 3));
                var r = this;
                string Diagonal(string a, string b) => r.Sub(r.Number(1), r.Mul(r.Number(2), r.Add(r.Mul(a, a), r.Mul(b, b))));
                string Twice(string value) => r.Mul(r.Number(2), value);
                var (r0, r3, r8) = (Diagonal(y, z), Twice(Add(Mul(x, y), Mul(z, w))), Diagonal(x, y));
                var sinPitch = One(GpuOp.Clamp, Twice(Sub(Mul(x, z), Mul(y, w))), Number(-1), Number(1));
                var cosPitch = One(GpuOp.Sqrt, Add(Mul(r0, r0), Mul(r3, r3)));
                var free = Three(Wrapped(Degrees(Minus(Twice(Add(Mul(y, z), Mul(x, w)))), r8)), Degrees(sinPitch, cosPitch), Wrapped(Degrees(r3, r0)));
                var up = One(GpuOp.Select, On(GpuType.Bool, GpuOp.LessThan, sinPitch, Number(0)), Number(-90), Number(90));
                var locked = Three(Number(0), up, Wrapped(Degrees(Minus(Twice(Sub(Mul(x, y), Mul(z, w)))), Diagonal(x, z))));
                return On(GpuType.Float3, GpuOp.Select, Over(cosPitch, Number(GimbalTolerance)), free, locked);
            }

            /// <summary>The angle from the two chords, which is precise for a small one too.</summary>
            public string Slerp(string a, string b, string t)
            {
                var ((first, firstValid), (end, endValid)) = (Direction(a, GpuType.Float4), Direction(b, GpuType.Float4));
                t = One(GpuOp.Saturate, t);
                var dot = One(GpuOp.Dot, first, end);
                var second = On(GpuType.Float4, GpuOp.Select, On(GpuType.Bool, GpuOp.LessThan, dot, Number(0)), On(GpuType.Float4, GpuOp.Sub, builder.Constant(GpuType.Float4, 0, 0, 0, 0), end), end);
                var angle = Mul(Number(2), One(GpuOp.FAtan2, One(GpuOp.Length, On(GpuType.Float4, GpuOp.Sub, first, second)), One(GpuOp.Length, On(GpuType.Float4, GpuOp.Add, first, second))));
                var (rest, sine) = (Sub(Number(1), t), One(GpuOp.Sin, angle));
                var far = On(GpuType.Bool, GpuOp.LessThan, One(GpuOp.Abs, dot), Number(SlerpLinearDot));
                var from = One(GpuOp.Select, far, One(GpuOp.Div, One(GpuOp.Sin, Mul(rest, angle)), sine), rest);
                var to = One(GpuOp.Select, far, One(GpuOp.Div, One(GpuOp.Sin, Mul(t, angle)), sine), t);
                var blended = Unit(On(GpuType.Float4, GpuOp.Add, Scaled(first, GpuType.Float4, from), Scaled(second, GpuType.Float4, to)));
                return On(GpuType.Float4, GpuOp.Select, firstValid, On(GpuType.Float4, GpuOp.Select, endValid, blended, Identity), Identity);
            }

            /// <summary>A row of Transform: Rz(yaw) Ry(-pitch) Rx(-roll) with the scale and the position in this order (TransformOrder).</summary>
            public string TransformRow(Translation t, int order, int row)
            {
                if (order is < 0 or > 5) throw new InvalidDataException("Transform order must be a declared TransformOrder value.");
                if (row == 3) return Identity;
                var (position, rotation, scale) = (t.Input("position", GpuType.Float3), t.Input("rotation", GpuType.Float3), t.Input("scale", GpuType.Float3));
                var ((sr, cr), (sp, cp), (sy, cy)) = (Turn(Lane(rotation, 0)), Turn(Lane(rotation, 1)), Turn(Lane(rotation, 2)));
                var axis = row switch
                {
                    0 => Three(Mul(cy, cp), Sub(Mul(Mul(cy, sp), sr), Mul(sy, cr)), Minus(Add(Mul(Mul(cy, sp), cr), Mul(sy, sr)))),
                    1 => Three(Mul(sy, cp), Add(Mul(Mul(sy, sp), sr), Mul(cy, cr)), Sub(Mul(cy, sr), Mul(Mul(sy, sp), cr))),
                    _ => Three(sp, Minus(Mul(cp, sr)), Mul(cp, cr))
                };
                var own = Lane(scale, row);
                var linear = order is 1 or 4 or 5 ? Scaled(axis, GpuType.Float3, own) : On(GpuType.Float3, GpuOp.Mul, axis, scale); // TSR, STR, SRT: the scale is on the left
                var place = order switch
                {
                    4 => Mul(Lane(position, row), own),
                    2 => One(GpuOp.Dot, axis, position),
                    3 => One(GpuOp.Dot, axis, On(GpuType.Float3, GpuOp.Mul, position, scale)),
                    5 => Mul(One(GpuOp.Dot, axis, position), own),
                    _ => Lane(position, row)
                };
                return Four(Lane(linear, 0), Lane(linear, 1), Lane(linear, 2), place);
            }

            /// <summary>Rows of 0 and Valid 0 for a matrix without an inverse. A last row that is the constant (0, 0, 0, 1) says 3x3 or 3x4.</summary>
            public (string[] Rows, string Valid) InverseMatrix(Translation t)
            {
                var rows = Enumerable.Range(0, 4).Select(row => t.Input($"row{row}", GpuType.Float4)).ToArray();
                return builder.Known(rows[3]) is [0, 0, 0, 1] ? Affine(rows) : General(rows);
            }

            // The largest number of the matrix becomes 1, so that a small or a large one has no overflow.
            private string Down(IEnumerable<string> rows, GpuType type)
            {
                var r = this;
                var largest = rows.Select(row => r.On(type, GpuOp.Abs, row)).Aggregate((a, b) => r.On(type, GpuOp.Max, a, b));
                var most = Enumerable.Range(0, Width(type)).Select(lane => r.Lane(largest, lane)).Aggregate((a, b) => r.One(GpuOp.Max, a, b));
                return One(GpuOp.Div, Number(1), One(GpuOp.Select, Over(most, Number(0)), most, Number(1)));
            }

            private string Regular(string determinant, IEnumerable<string> rows)
            {
                var r = this;
                var bound = rows.Select(row => r.One(GpuOp.Length, row)).Aggregate(r.Mul);
                return Over(One(GpuOp.Abs, determinant), Mul(Number(InverseTolerance), bound));
            }

            private (string[] Rows, string Valid) Affine(string[] matrix)
            {
                var r = this;
                var linear = matrix.Take(3).Select(row => r.Three(r.Lane(row, 0), r.Lane(row, 1), r.Lane(row, 2))).ToArray();
                var down = Down(linear, GpuType.Float3);
                var m = linear.Select(row => r.Scaled(row, GpuType.Float3, down)).ToArray();
                string[] columns = [On(GpuType.Float3, GpuOp.Cross, m[1], m[2]), On(GpuType.Float3, GpuOp.Cross, m[2], m[0]), On(GpuType.Float3, GpuOp.Cross, m[0], m[1])];
                var determinant = One(GpuOp.Dot, m[0], columns[0]);
                var valid = Regular(determinant, m);
                var by = One(GpuOp.Div, down, One(GpuOp.Select, valid, determinant, Number(1)));
                var none = builder.Constant(GpuType.Float4, 0, 0, 0, 0);
                var result = Enumerable.Range(0, 3).Select(row =>
                {
                    var lanes = columns.Select(column => r.Mul(r.Lane(column, row), by)).ToArray();
                    var place = r.Minus(r.Add(r.Add(r.Mul(lanes[0], r.Lane(matrix[0], 3)), r.Mul(lanes[1], r.Lane(matrix[1], 3))), r.Mul(lanes[2], r.Lane(matrix[2], 3))));
                    return r.On(GpuType.Float4, GpuOp.Select, valid, r.Four([.. lanes, place]), none);
                }).ToArray();
                return ([.. result, matrix[3]], One(GpuOp.Select, valid, Number(1), Number(0)));
            }

            // Cofactors from the determinants of two by two numbers of the upper and of the lower rows, as LbTypedMath.cpp does it.
            private (string[] Rows, string Valid) General(string[] matrix)
            {
                var r = this;
                var down = Down(matrix, GpuType.Float4);
                var m = matrix.Select(row => r.Scaled(row, GpuType.Float4, down)).ToArray();
                string A(int index) => r.Lane(m[index / 4], index % 4);
                string Two(int a, int b, int c, int d) => r.Sub(r.Mul(A(a), A(b)), r.Mul(A(c), A(d)));
                string Sum(params (int Sign, string A, string B)[] parts) => parts.Aggregate("", (sum, part) =>
                {
                    var product = r.Mul(part.A, part.B);
                    return sum.Length == 0 ? part.Sign > 0 ? product : r.Minus(product) : part.Sign > 0 ? r.Add(sum, product) : r.Sub(sum, product);
                });
                string[] s = [Two(0, 5, 4, 1), Two(0, 6, 4, 2), Two(0, 7, 4, 3), Two(1, 6, 5, 2), Two(1, 7, 5, 3), Two(2, 7, 6, 3)];
                string[] c = [Two(8, 13, 12, 9), Two(8, 14, 12, 10), Two(8, 15, 12, 11), Two(9, 14, 13, 10), Two(9, 15, 13, 11), Two(10, 15, 14, 11)];
                var determinant = Sum((1, s[0], c[5]), (-1, s[1], c[4]), (1, s[2], c[3]), (1, s[3], c[2]), (-1, s[4], c[1]), (1, s[5], c[0]));
                var valid = Regular(determinant, m);
                var by = builder.Coerce(One(GpuOp.Div, down, One(GpuOp.Select, valid, determinant, Number(1))), GpuType.Float4);
                var none = builder.Constant(GpuType.Float4, 0, 0, 0, 0);
                // Each number is of three others: the row of the source, its determinants, and the sign of the first.
                string Cell(int sign, int row, string[] pairs, params (int Lane, int Pair)[] parts) => Sum([.. parts.Select((part, index) =>
                    (index % 2 == 0 ? sign : -sign, A(row * 4 + part.Lane), pairs[part.Pair]))]);
                string Row((int, int) first, (int, int) second, (int, int) third, int sign) => r.On(GpuType.Float4, GpuOp.Select, valid, r.On(GpuType.Float4, GpuOp.Mul, r.Four(
                    Cell(sign, 1, c, first, second, third), Cell(-sign, 0, c, first, second, third), Cell(sign, 3, s, first, second, third), Cell(-sign, 2, s, first, second, third)), by), none);
                return ([Row((1, 5), (2, 4), (3, 3), 1), Row((0, 5), (2, 2), (3, 1), -1), Row((0, 4), (1, 2), (3, 0), 1), Row((0, 3), (1, 1), (2, 0), -1)],
                    One(GpuOp.Select, valid, Number(1), Number(0)));
            }
        }
    }
}
