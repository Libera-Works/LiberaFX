using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Gpu;

public static partial class GpuRenderGraph
{
    /// <summary>
    /// #562: rotations and matrices, made of operators. The formulas are those of Core/Shared/Vm/Rotations.lsl, for CPU and GPU. Sines and
    /// cosines are the GPU's, so a quarter turn is not exact to the last bit.
    /// </summary>
    private sealed partial class GpuRenderKernelBuilder
    {
        private const double InverseTolerance = 1.0 / 1048576;

        private static void AddRotationNodes(Action<Action<Translation>, ReadOnlySpan<string>> add)
        {
            void Add(string name, Func<Rotations, Translation, string> value) => add(t => t.Output(value(new(t.Builder), t)), [name]);
            void Shared(string node, string function, params (string Port, GpuType Type)[] inputs) =>
                Add(node, (r, t) => r.Shared(function, [.. inputs.Select(input => t.Input(input.Port, input.Type))]));
            const GpuType One = GpuType.Float, Three = GpuType.Float3, Four = GpuType.Float4;
            Add("QuaternionIdentity", (_, t) => t.Builder.Constant(Four, 0, 0, 0, 1));
            Add("QuaternionCompose", (_, t) => t.Emit(GpuOp.Compose, t.Input("x", One), t.Input("y", One), t.Input("z", One), t.Input("w", One)));
            Shared("QuaternionNormalize", "Unit", ("q", Four));
            Shared("QuaternionConjugate", "Conjugate", ("q", Four));
            Shared("QuaternionInverse", "Inverse", ("q", Four));
            Shared("QuaternionMultiply", "Multiply", ("a", Four), ("b", Four));
            Shared("QuaternionFromEuler", "FromEuler", ("euler", Three));
            Shared("QuaternionToEuler", "ToEuler", ("q", Four));
            Shared("QuaternionAxisAngle", "AxisAngle", ("axis", Three), ("angle", One));
            Shared("QuaternionSlerp", "Slerp", ("a", Four), ("b", Four), ("t", One));
            Shared("QuaternionRotateVector", "Rotate", ("q", Four), ("vector", Three));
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

            private string Identity => builder.Constant(GpuType.Float4, 0, 0, 0, 1);

            /// <summary>A function of Core/Shared/Vm/Rotations.lsl.</summary>
            public string Shared(string name, params string[] inputs)
            {
                var own = builder;
                return RotationFormulas.Make<string>(name, inputs, (step, values) => step.Op == GpuOp.Constant ? own.Constant(step.Type, step.Value!)
                    : step.Lane is { } lane ? own.Component(values[0], lane) : own.Emit(step.Op, step.Type, values));
            }

            /// <summary>A row of Transform: Rz(yaw) Ry(-pitch) Rx(-roll) with the scale and the position in this order (TransformOrder).</summary>
            public string TransformRow(Translation t, int order, int row)
            {
                if (order is < 0 or > 5) throw new InvalidDataException("Transform order must be a declared TransformOrder value.");
                if (row == 3) return Identity;
                var (position, rotation, scale) = (t.Input("position", GpuType.Float3), t.Input("rotation", GpuType.Float3), t.Input("scale", GpuType.Float3));
                // Whole turns go first: a large angle stays precise.
                var turn = On(GpuType.Float3, GpuOp.Mul, On(GpuType.Float3, GpuOp.Mod, rotation, builder.Constant(GpuType.Float3, 360, 360, 360)),
                    builder.Constant(GpuType.Float3, Math.PI / 180, Math.PI / 180, Math.PI / 180));
                var axis = Shared($"Row{row}", On(GpuType.Float3, GpuOp.Sin, turn), On(GpuType.Float3, GpuOp.Cos, turn));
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

            private (string[] Rows, string Valid) General(string[] matrix)
            {
                var r = this;
                var down = Down(matrix, GpuType.Float4);
                var m = matrix.Select(row => r.Scaled(row, GpuType.Float4, down)).ToArray();
                string Without(int row, int lane) => r.Three([.. Enumerable.Range(0, 4).Where(item => item != lane).Select(item => r.Lane(m[row], item))]);
                var cofactors = Enumerable.Range(0, 4).Select(lane => r.Shared("Cofactors", [.. Enumerable.Range(0, 4).Select(row => Without(row, lane))])).ToArray();
                var determinant = One(GpuOp.Dot, r.Four([.. m.Select(row => r.Lane(row, 0))]), cofactors[0]);
                var valid = Regular(determinant, m);
                var by = builder.Coerce(One(GpuOp.Div, down, One(GpuOp.Select, valid, determinant, Number(1))), GpuType.Float4);
                var none = builder.Constant(GpuType.Float4, 0, 0, 0, 0);
                return ([.. cofactors.Select((row, lane) => r.On(GpuType.Float4, GpuOp.Select, valid,
                        r.On(GpuType.Float4, GpuOp.Mul, row, lane % 2 == 0 ? by : r.On(GpuType.Float4, GpuOp.Sub, none, by)), none))],
                    One(GpuOp.Select, valid, Number(1), Number(0)));
            }
        }
    }
}
