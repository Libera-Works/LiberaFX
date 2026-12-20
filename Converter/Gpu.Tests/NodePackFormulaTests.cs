using System.Text.Json;
using LiberaFx.Converter.Gpu;

// #323 (docs/design/node-pack-contract.md, section 1.1): an operator of a pack is a formula. It is checked when the pack is read, and
// becomes ordinary nodes before anything else of the converter sees it.
internal static partial class Program
{
    private static void VerifyNodePackFormulas()
    {
        var root = Path.Combine(AppContext.BaseDirectory, "node-formulas-" + Guid.NewGuid().ToString("N"));
        var file = Path.Combine(Directory.CreateDirectory(Path.Combine(root, "fx")).FullName, NodePackFile.FileName);
        static object Input(string id, string type = "Float", object? value = null) => value is null ? new { id, type } : new { id, type, @default = value };
        static object Op(string id, string policy, string graph, params object[] inputs) => new { id, typePolicy = policy, graph, inputs };
        NodePackFile Read(params object[] operators)
        {
            File.WriteAllText(file, JsonSerializer.Serialize(new { schemaVersion = 1, id = "studio.nodes.fx", version = "1.0", operators }));
            return NodePackFile.Read(file, "studio");
        }
        void Bad(object[] operators, params string[] expected)
        {
            try { Read(operators); }
            catch (InvalidDataException error)
            {
                foreach (var part in expected) Check(error.Message.Contains(part, StringComparison.Ordinal), $"'{part}' is not in: {error.Message}");
                return;
            }
            throw new InvalidOperationException($"A formula was accepted that must say: {string.Join(" / ", expected)}");
        }
        void Formula(string graph, params string[] expected) => Bad([Op("Pulse", "FloatUnary", graph, Input("time"))], expected);
        try
        {
            // The place: line and column in the formula, the line, and a mark under it.
            Formula("0.5 + 0.5 * sine(time)", "operator 'Pulse', graph, line 1, column 13: Unknown function 'sine'", "sine'.\n  0.5 + 0.5 * sine(time)\n              ^");
            Formula("0.5 +\n  wave", "line 2, column 3: 'wave' is not an input", "\n    wave\n    ^");
            Formula("Sin(time)", "column 1", "Did you mean 'sin'?");
            Formula("deltaTime * time", "column 1", "To use the effect's deltaTime, add an input");
            Formula("@Age * time", "does not read particle attributes", "wire Age");
            Formula("param(\"time\") * time", "cannot use 'param'");
            foreach (var call in new[] { "scalability(1, 2, 3, 4, 5)", "fcurve(time)", "emitEvent(time)", "spring(time, time, time, time, time)", "worldField(\"F:distance\", time)" })
                Formula(call, $"cannot use '{call[..call.IndexOf('(')]}'");
            Formula("time;", "one expression");
            Formula("let a = time; a", "one expression");
            Formula("time time", "column 6", "one expression");
            Formula("   ", "The formula is empty");
            Formula("(time", "Expected ')'");
            Formula("time % 2", "column 6", "Unexpected character '%'");
            Formula("float3(time, time, time)", "with time = Float");
            Formula("length(time)", "with time = Float");
            Bad([Op("Twice", "ArithmeticBroadcast", "a * 2", Input("a"))], "a = Int", "FloatBroadcast");
            Bad([Op("Six", "FloatBroadcast", "a", [.. "abcdef".Select(c => Input(c.ToString()))])], "6 inputs", "at most 5");
            Bad([Op("sin", "FloatUnary", "time", Input("time"))], "'sin'", "built-in function");
            Bad([Op("Pulse", "FloatUnary", "time", Input("true"))], "cannot be named 'true'");

            // Operators of the same pack.
            Bad([Op("A", "FloatUnary", "B(x)", Input("x")), Op("B", "FloatUnary", "1 + C(x)", Input("x")), Op("C", "FloatUnary", "A(x)", Input("x"))], "operator 'A'", "column 1", "A → B → C → A");
            Bad([Op("A", "FloatUnary", "A(x)", Input("x"))], "A → A");
            Bad([Op("A", "FloatUnary", "1 + B(x)", Input("x")), Op("B", "FloatUnary", "nothing", Input("x"))], "operator 'A'", "column 5", "In 'B': 'nothing' is not an input");
            Bad([Op("A", "FloatUnary", "B(x, x)", Input("x")), Op("B", "FloatUnary", "x", Input("x"))], "'B' takes 1 inputs, not 2");
            // Both limits: operators that double their nodes, and operators that only call each other.
            object[] Doubling(string first, string call) => [.. Enumerable.Range(0, 24).Select(index =>
                Op("N" + (char)('a' + index), "FloatUnary", index == 0 ? first : string.Format(call, "N" + (char)('a' + index - 1)), Input("x")))];
            Bad(Doubling("sin(x)", "{0}(x) + {0}(x)"), "more than 256 nodes");
            Bad(Doubling("x", "{0}({0}(x))"), "more than 4096 steps");

            // Every policy has a formula that fits it.
            var watch = System.Diagnostics.Stopwatch.StartNew();
            Read(Op("Sum", "ArithmeticBroadcast", "a + b + c + d + e", [.. "abcde".Select(c => Input(c.ToString()))]),
                Op("Wide", "FloatBroadcast", "sin(a) + b * c + d / (e + 1)", [.. "abcde".Select(c => Input(c.ToString()))]),
                Op("Twice", "NumericUnary", "a + a", Input("a")), Op("Unit", "VectorUnary", "normalize(a)", Input("a", "Float3")),
                Op("Size", "Length", "length(a) * 2", Input("a", "Float3")), Op("Pair", "Compose", "float2(b, a)", Input("a"), Input("b")),
                Op("Pick", "Select", "select(which, b, a)", Input("which", "Bool"), Input("a"), Input("b")),
                Op("Facing", "Dot", "saturate(dot(a, b))", Input("a", "Float3"), Input("b", "Float3")), Op("Side", "Cross", "cross(b, a)", Input("a", "Float3"), Input("b", "Float3")),
                Op("Far", "Distance", "distance(a, b) + 1", Input("a", "Float3"), Input("b", "Float3")), Op("Above", "ScalarComparison", "greaterthan(a + c, b)", Input("a"), Input("b"), Input("c")));
            Console.WriteLine($"  11 operators read in {watch.Elapsed.TotalMilliseconds:0} ms");

            // A formula gives the nodes one would wire by hand: same operators, same number of instructions.
            Read(Op("Pulse", "FloatUnary", "0.5 + 0.5 * sin(time)", Input("time")), Op("Same", "FloatUnary", "x", Input("x")),
                Op("Wave", "FloatBroadcast", "Pulse(x) * size", Input("x"), Input("size", value: 2)));
            NodePackChoice[] chosen = [new("studio.nodes.fx", "1.0")];
            ProjectNodePacks.Use([root], "studio", chosen);
            static GpuOp Own(string name) { Check(GpuOperatorNames.TryParse("studio.nodes.fx/" + name, out var op, out var problem), problem); return op; }
            static GpuNode N(string id, GpuOp op, GpuType type, params string[] inputs) => new() { Id = id, Op = op, Type = type, Inputs = [.. inputs] };
            static GpuNode Age() => new() { Id = "age", Op = GpuOp.ReadAttribute, Type = GpuType.Float, Attribute = "Age" };
            static string Operators(GpuProgram program) => string.Join(",", GpuCompiler.Lower(program).Kernels[0].Nodes.Select(node => $"{node.Op}:{node.Type}:{string.Join("/", node.Value)}").Order(StringComparer.Ordinal));
            var formula = WithWrite(One(Age(), N("wave", Own("Pulse"), GpuType.Float, "age")), "Rotation", "wave");
            var hand = WithWrite(One(Age(), C("half", GpuType.Float, 0.5), C("half2", GpuType.Float, 0.5), N("sine", GpuOp.Sin, GpuType.Float, "age"),
                N("times", GpuOp.Mul, GpuType.Float, "half2", "sine"), N("sum", GpuOp.Add, GpuType.Float, "half", "times")), "Rotation", "sum");
            Check(Operators(formula) == Operators(hand), $"The same nodes as by hand: {Operators(formula)} / {Operators(hand)}");
            Check(GpuCompiler.Compile(formula).RegisterKernels.Single().Instructions.Count == GpuCompiler.Compile(hand).RegisterKernels.Single().Instructions.Count, "The same number of instructions");

            // One input as it is, one operator reading another of the same kind, an unconnected input, a call with a default.
            var chain = WithWrite(One(Age(), N("a", Own("Same"), GpuType.Float, "age"), N("b", Own("Same"), GpuType.Float, "a"), N("c", Own("Wave"), GpuType.Float, "b", "")), "Rotation", "c");
            var nodes = GpuCompiler.Lower(chain).Kernels[0];
            Check(nodes.Nodes.Single(node => node.Op == GpuOp.Sin).Inputs.Single() == "age" && nodes.Nodes.All(node => Enum.IsDefined(node.Op)), "Replaced nodes that read replaced nodes");
            Check(nodes.Nodes.Any(node => node.Op == GpuOp.Constant && node.Value.SequenceEqual([2d])), "The unconnected input has the pack's default");
            var same = WithWrite(One(Age(), N("a", Own("Same"), GpuType.Float, "age")), "Rotation", "a");
            Check(GpuCompiler.Lower(same).Kernels[0].Writes.Single().Value == "age", "A formula that is its input leaves no node");
            var json = GpuCompiler.Serialize(formula);
            Check(json.Contains("\"studio.nodes.fx/Pulse\"", StringComparison.Ordinal) && GpuCompiler.Serialize(GpuCompiler.Parse(json)) == json, "Saved by its name");
            try { GpuDsl.Emit(formula.Kernels[0]); throw new InvalidOperationException("The kernel text has no word for an operator of a pack"); }
            catch (GpuValidationException error) { Check(error.Diagnostics[0].NodeId == "wave", "The text names the node"); }

            // The author changed the operator under the same name (U4, user 2026-12-20): every effect takes the new formula.
            var before = Operators(formula);
            Read(Op("Pulse", "FloatUnary", "0.5 + 0.5 * sin(time * 3)", Input("time")));
            Check(ProjectNodePacks.Use([root], "studio", chosen) && !ProjectNodePacks.Use([root], "studio", chosen), "The change is noticed once");
            Check(Operators(formula) != before && Operators(formula).Contains("Constant:Float:3", StringComparison.Ordinal), "The changed formula is used: " + Operators(formula));
            Check(ProjectNodePacks.Use([root], "studio", null), "Switching the pack off is a change");
            Reject(formula, "MissingOperator");
        }
        finally
        {
            ProjectNodePacks.Use([], null, null);
            Directory.Delete(root, true);
        }
    }
}
