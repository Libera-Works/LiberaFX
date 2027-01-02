using System.Numerics;
using System.Text.Json;
using LiberaFx.Converter.Gpu;

internal static partial class Program
{
    private static void Near(float a, float b, float tolerance, string message)
        => Check(float.IsFinite(a) && MathF.Abs(a - b) <= tolerance, $"{message}: {a} vs {b}");
    private static void RunExtensionTests()
    {
        Run("read-by-id attribute payload validation", () =>
        {
            var read = new LiberaFx.Converter.Gpu.GpuNode { Id = "read", Op = LiberaFx.Converter.Gpu.GpuOp.ReadAttributeById,
                Type = LiberaFx.Converter.Gpu.GpuType.Float3, Attribute = "Position", Inputs = ["id"] };
            // A Spawn stores the ID that a reader looks for.
            static GpuProgram Born(GpuProgram program) => program with { Kernels = [new() { Id = "s", Stage = KernelStage.Spawn }, .. program.Kernels], Flow = [new() { Id = "b", Kind = FlowKind.Spawn, Kernel = "s" }, .. program.Flow] };
            var program = Born(WithWrite(One(C("id", LiberaFx.Converter.Gpu.GpuType.Float, 0), read), "Velocity", "read"));
            var words = LiberaFx.Converter.Gpu.GpuCompiler.Compile(program).RegisterKernels.Select(kernel => kernel.SerializeLittleEndian()).ToArray();
            Check(words.Count(packet => (BitConverter.ToUInt32(packet, 56) & 2) != 0) == 1, "The header of the packet that reads another particle says so.");
            Check(words.SelectMany(LiberaFx.Converter.Gpu.GpuPacketReader.Instructions).Where(item => item.Destination != uint.MaxValue).All(item => item.Destination >= 4),
                "The words that keep the ID and the Position belong to no value.");
            _ = LiberaFx.Converter.Gpu.GpuCompiler.Compile(Born(WithWrite(One(C("id", LiberaFx.Converter.Gpu.GpuType.Float, 0), read with { Op = LiberaFx.Converter.Gpu.GpuOp.ReadParticleFound, Type = LiberaFx.Converter.Gpu.GpuType.Bool, Attribute = null }), "Alive", "read")));
            Reject(Born(WithWrite(One(C("id", LiberaFx.Converter.Gpu.GpuType.Float, 0), read with { Attribute = "Missing" }), "Velocity", "read")), "TypeMismatch");
            Reject(Born(One(C("id", LiberaFx.Converter.Gpu.GpuType.Float, 0), read with { Op = LiberaFx.Converter.Gpu.GpuOp.ReadParticleFound, Type = LiberaFx.Converter.Gpu.GpuType.Bool })), "Payload");
            Reject(program with { Kernels = [program.Kernels[1]], Flow = [program.Flow[1]] }, "ReadByIdSpawn");
        });
        Run("formulas made of other instructions give the CPU's recorded results (#395)", () =>
        {
            var recorded = FormulaReferenceCases.Read().ToLookup(item => item.Kernel);
            foreach (var name in LiberaFx.Converter.Gpu.VmFormulas.Names.Where(name => name != "Floor"))
            {
                var cases = recorded[name.ToLowerInvariant() + "Edges"].ToArray();
                Check(cases.Length >= 20, $"{name} has recorded cases");
                foreach (var item in cases)
                {
                    float[] numbers = [.. item.Position, .. item.Velocity];
                    var inputs = numbers.Take(LiberaFx.Converter.Gpu.VmFormulas.InputCount(name)).Select(number => CoreGpu.F(number)).ToArray();
                    var result = LiberaFx.Converter.Gpu.VmFormulas.Make(name, inputs, (op, number, values) =>
                    {
                        var type = op is LiberaFx.Converter.Gpu.GpuOp.LessThan or LiberaFx.Converter.Gpu.GpuOp.GreaterThan ? 3u : CoreGpu.FloatType;
                        return op == LiberaFx.Converter.Gpu.GpuOp.Constant ? CoreGpu.F((float)number) : (type, CoreGpu.Pure((uint)op, type, 0, values));
                    });
                    var value = BitConverter.UInt32BitsToSingle(result.Item2[0]);
                    Check(MathF.Abs(value - item.Expected[0]) <= item.Absolute + item.Relative * MathF.Abs(item.Expected[0]),
                        $"{name}({string.Join(", ", numbers.Take(inputs.Length))}) = {value:R}, recorded {item.Expected[0]:R}");
                }
            }
        });
        Run("new math policies and four-lane lowering", () =>
        {
            var p = LiberaFx.Converter.Gpu.GpuSamples.CreateMathProbe();
            Check(LiberaFx.Converter.Gpu.GpuCompiler.Validate(p).Count == 0, "Math fixture validates");
            var c = LiberaFx.Converter.Gpu.GpuCompiler.Compile(p);
            Check(c.Kernels.Count == 18 + 2 + 7 + 5 + 27, "All common math extension operations, Sin, Cos, the seven Fast ops, the five Decompose Transform outputs and the edges of 27 shared formulas");
            // #395: one instruction where the author places Mad; Mul and Add stay the two that they are.
            var words = (string formula) => LiberaFx.Converter.Gpu.GpuCompiler.Compile(p with { Kernels = [LiberaFx.Converter.Gpu.GpuDsl.Compile(
                $"@Color = {formula}; @Age = 0; @Lifetime = 100;", "abs", LiberaFx.Converter.Gpu.KernelStage.Update)] }).RegisterKernels[0].Instructions
                .Select(instruction => instruction.Opcode.ToString()).Where(name => name is "Mad" or "Mul" or "Add").ToArray();
            Check(words("mad(@Color, @Rotation, @Color)") is ["Mad"], "Mad is one instruction, for four lanes too");
            Check(words("@Color * @Rotation + @Color") is ["Mul", "Add"], "Multiply and Add are never joined");
            foreach (var op in LiberaFx.Converter.Gpu.GpuOperationRegistry.Operations.Keys.Where(o => (int)o >= 19 && o is not (LiberaFx.Converter.Gpu.GpuOp.ReadAttributeById or LiberaFx.Converter.Gpu.GpuOp.WorldField or LiberaFx.Converter.Gpu.GpuOp.SceneDepth or LiberaFx.Converter.Gpu.GpuOp.SceneCollide or LiberaFx.Converter.Gpu.GpuOp.CollideShape or LiberaFx.Converter.Gpu.GpuOp.PointSetRead or LiberaFx.Converter.Gpu.GpuOp.DecomposeTransform or
                LiberaFx.Converter.Gpu.GpuOp.Group or LiberaFx.Converter.Gpu.GpuOp.GroupOutput)))
            {
                var defaults = LiberaFx.Converter.Gpu.GpuOperationRegistry.GetDefaultInputs(op);
                Check(LiberaFx.Converter.Gpu.GpuOperationRegistry.TryInferType(op, defaults.Select(i => i.DefaultType).ToArray(), out _), $"Valid registry defaults {op}");
            }
            Check(LiberaFx.Converter.Gpu.GpuOperationRegistry.TypesMatch(LiberaFx.Converter.Gpu.GpuOp.ReadAttributeById, LiberaFx.Converter.Gpu.GpuType.Float4, [LiberaFx.Converter.Gpu.GpuType.Float]),
                "Read By ID gets its result type from the selected attribute.");
            Check(LiberaFx.Converter.Gpu.GpuOperationRegistry.TypesMatch(LiberaFx.Converter.Gpu.GpuOp.WorldField, LiberaFx.Converter.Gpu.GpuType.Float3, [LiberaFx.Converter.Gpu.GpuType.Float3]) &&
                LiberaFx.Converter.Gpu.GpuOperationRegistry.TypesMatch(LiberaFx.Converter.Gpu.GpuOp.WorldField, LiberaFx.Converter.Gpu.GpuType.Float3, [LiberaFx.Converter.Gpu.GpuType.Float3, LiberaFx.Converter.Gpu.GpuType.Bool]) &&
                !LiberaFx.Converter.Gpu.GpuOperationRegistry.TryInferType(LiberaFx.Converter.Gpu.GpuOp.WorldField, [LiberaFx.Converter.Gpu.GpuType.Float3], out _),
                "World Field gets its result type from the selected output.");
            Check(!LiberaFx.Converter.Gpu.GpuOperationRegistry.TryInferType(LiberaFx.Converter.Gpu.GpuOp.Lerp,
                [LiberaFx.Converter.Gpu.GpuType.Float2, LiberaFx.Converter.Gpu.GpuType.Float3, LiberaFx.Converter.Gpu.GpuType.Float], out _), "Mixed dimensions rejected");
            Check(LiberaFx.Converter.Gpu.GpuOperationRegistry.TryInferType(LiberaFx.Converter.Gpu.GpuOp.Lerp,
                [LiberaFx.Converter.Gpu.GpuType.Float4, LiberaFx.Converter.Gpu.GpuType.Float, LiberaFx.Converter.Gpu.GpuType.Float], out var t) && t == LiberaFx.Converter.Gpu.GpuType.Float4, "Lerp scalar broadcast");
            Check(!LiberaFx.Converter.Gpu.GpuOperationRegistry.TryInferType(LiberaFx.Converter.Gpu.GpuOp.Cross,
                [LiberaFx.Converter.Gpu.GpuType.Float4, LiberaFx.Converter.Gpu.GpuType.Float4], out _), "Cross requires float3");
            Check(LiberaFx.Converter.Gpu.GpuOperationRegistry.TryInferType(LiberaFx.Converter.Gpu.GpuOp.Dot,
                [LiberaFx.Converter.Gpu.GpuType.Float4, LiberaFx.Converter.Gpu.GpuType.Float4], out t) && t == LiberaFx.Converter.Gpu.GpuType.Float, "Dot float4->float");
            var remapDefaults = LiberaFx.Converter.Gpu.GpuOperationRegistry.GetDefaultInputs(LiberaFx.Converter.Gpu.GpuOp.Remap, LiberaFx.Converter.Gpu.GpuType.Float4);
            Check(remapDefaults[0].DefaultType == LiberaFx.Converter.Gpu.GpuType.Float4 && remapDefaults[1].DefaultValue.SequenceEqual(new double[] { 0, 1 }), "Remap defaults keep ranges while adapting lanes");
            // The Decompose Transform probes read rows, which only lowered programs have (#182).
            foreach (var kernel in p.Kernels.Where(kernel => !kernel.Id.StartsWith("decompose", StringComparison.Ordinal)))
            {
                var text = LiberaFx.Converter.Gpu.GpuDsl.Emit(kernel);
                var copy = LiberaFx.Converter.Gpu.GpuDsl.Compile(text.Text, kernel.Id, kernel.Stage, options: new()
                { NodeIdsBySpan = text.NodeIdsBySpan, WriteIdsBySpan = text.WriteIdsBySpan });
                Check(kernel.Nodes.All(n => copy.Nodes.Any(x => x.Id == n.Id && x.Op == n.Op && x.Type == n.Type)), $"Math graph/text identity {kernel.Id}");
            }
            DslReject("@Age = dot(1,2);");
            DslReject("@Color = cross(float4(1,2,3,4),float4(1,2,3,4));");
            DslReject("@Age = pow(2i,3i);");
            DslReject("@Age = remap(1,0,1);");
            DslReject("@Color = smoothstep(float2(0,0),float3(1,1,1),1);");
        });
        Run("guarded scalar math numerical edges", () =>
        {
            Near(CoreGpu.Scalar(GpuOp.Mod, -5.5f, 2f), -1.5f, 0, "Float mod follows dividend sign");
            Check(CoreGpu.Scalar(GpuOp.Mod, -5, 2) == -1 && CoreGpu.Scalar(GpuOp.Mod, int.MinValue, -1) == 0, "Signed remainder and overflow guard");
            Check(CoreGpu.Scalar(GpuOp.Abs, int.MinValue) == int.MinValue, "Int abs wrapping minimum");
            Check(CoreGpu.Scalar(GpuOp.Sign, uint.MaxValue) == 1u && CoreGpu.Scalar(GpuOp.Mod, uint.MaxValue, 0u) == 0u, "Exact uint guards");
            foreach (var (a, b) in new[] { (2.5f, 3f), (3.5f, 4f), (-2.5f, -3f), (-3.5f, -4f), (0.49999997f, 0f) })
                Near(CoreGpu.Scalar(GpuOp.Round, a), b, 0, "A half goes away from 0");
            Near(CoreGpu.Scalar(GpuOp.Frac, -1.25f), 0.75f, 0, "Frac is floor-relative");
            Near(CoreGpu.Scalar(GpuOp.Pow, -2f, 3f), -8, 1e-5f, "Negative integer power");
            Check(CoreGpu.Scalar(GpuOp.Pow, -2f, 0.5f) == 0 && CoreGpu.Scalar(GpuOp.Pow, 0f, 0f) == 1 && CoreGpu.Scalar(GpuOp.Pow, 0f, -1f) == 0, "Power domain");
            Check(CoreGpu.Scalar(GpuOp.Exp, 100f) == 0 && CoreGpu.Scalar(GpuOp.Sqrt, -1f) == 0 && CoreGpu.Scalar(GpuOp.Log, 0f) == 0, "Overflow/domain sanitization");
            Near(CoreGpu.Scalar(GpuOp.Lerp, 0f, 10f, 2f), 20, 0, "Lerp not clamped");
            Check(CoreGpu.Scalar(GpuOp.Lerp, 1e8f, 1f, 1f) == 1f, "Lerp gives its second input exactly at 1");
            Check(CoreGpu.Scalar(GpuOp.Clamp, 5f, 2f, 1f) == 1f && CoreGpu.Scalar(GpuOp.Min, float.NaN, 1f) == 0f && CoreGpu.Scalar(GpuOp.Max, 1f, float.PositiveInfinity) == 0f, "Clamp with swapped limits; a number that is not finite gives 0");
            Near(CoreGpu.Scalar(GpuOp.Smoothstep, 0f, 1f, 0.5f), 0.5f, 0, "Smoothstep midpoint");
            Check(CoreGpu.Scalar(GpuOp.Smoothstep, 1f, 1f, 1f) == 0, "Equal-edge smoothstep");
            Near(CoreGpu.Remap(3, new(0, 1), new(10, 20)), 40, 0, "Remap not clamped");
            Check(CoreGpu.Remap(3, new(0, 0), new(10, 20)) == 0, "Degenerate remap");
            Near(CoreGpu.Dot(new Vector3(1, 2, 3), new Vector3(4, 5, 6)), 32, 0, "Dot");
            Near(CoreGpu.Dot(new Vector4(1, 2, 3, 4), new Vector4(5, 6, 7, 8)), 70, 0, "Four-component dot");
            Check(CoreGpu.Cross(Vector3.UnitX, Vector3.UnitY) == Vector3.UnitZ, "Right-handed cross");
            foreach (var op in LiberaFx.Converter.Gpu.GpuOperationRegistry.Operations.Keys.Where(o => (int)o is >= 19 and <= 36 && o is not (LiberaFx.Converter.Gpu.GpuOp.Dot or LiberaFx.Converter.Gpu.GpuOp.Cross or LiberaFx.Converter.Gpu.GpuOp.Distance)))
                foreach (var a in new[] { float.NaN, float.PositiveInfinity, float.NegativeInfinity })
                    Check(ScalarMath(op, a, 2) == 0, $"Nonfinite math guard {op}");
        });
        Run("noise defaults types bounds and canonical identity", () =>
        {
            var kernel = LiberaFx.Converter.Gpu.GpuDsl.Compile("@Position = curlnoise(@Position); @Age = fbm(@Position); @Rotation = turbulence(@Position);", "k", LiberaFx.Converter.Gpu.KernelStage.Update);
            var p = One() with { Kernels = [kernel] };
            var c = LiberaFx.Converter.Gpu.GpuCompiler.Compile(p);
            Check(kernel.Nodes.Where(n => n.Op is LiberaFx.Converter.Gpu.GpuOp.Fbm or LiberaFx.Converter.Gpu.GpuOp.Turbulence or LiberaFx.Converter.Gpu.GpuOp.CurlNoise).All(n => n.Inputs.Count == 4), "DSL optional arguments materialized in IR");
            Check(LiberaFx.Converter.Gpu.GpuCompiler.Serialize(LiberaFx.Converter.Gpu.GpuCompiler.Parse(c.CanonicalJson)) == c.CanonicalJson, "New strings JSON roundtrip");
            var text = LiberaFx.Converter.Gpu.GpuDsl.Emit(kernel);
            var copy = LiberaFx.Converter.Gpu.GpuDsl.Compile(text.Text, "k", kernel.Stage, options: new() { NodeIdsBySpan = text.NodeIdsBySpan, WriteIdsBySpan = text.WriteIdsBySpan });
            Check(kernel.Nodes.All(n => copy.Nodes.Any(x => x.Id == n.Id && x.Op == n.Op)), "Noise graph/text same typed nodes");
            foreach (var source in new[] {"@Age=fbm(@Position,0u,0i,0.5);","@Age=turbulence(@Position,0u,9i,0.5);",
                "@Position=curlnoise(@Position,0u,4i,1.1);","@Age=fbm(@Position,0u,4,0.5);","@Age=gradientnoise3d(@Position,0);"})
                DslReject(source);
            // The message names the function, what it was given and what it takes.
            foreach (var (source, message) in new[]
            {
                ("@Velocity = curlnoise(@Position, 0.25, 2, time);",
                    "'curlnoise' does not take (Float3, Float, Float, Float). Its inputs: position Float3, seed UInt, octaves Int, gain Float. A whole number is written 2i (Int) or 7u (UInt)."),
                ("@Age = random(@Seed, 1, 2);", "'random' does not take (UInt, Float, Float). Its inputs: seed UInt, sampleIndex UInt, stream UInt."),
                ("@Age = dot(@Position, 1);", "'dot' does not take (Float3, Float). Its inputs: a, b."),
                ("@Age = clamp(@Age, 1);", "'clamp' does not take 2 inputs. Its inputs: value, minimum, maximum.")
            })
            {
                var given = "accepted";
                try { LiberaFx.Converter.Gpu.GpuDsl.Compile(source, "k", LiberaFx.Converter.Gpu.KernelStage.Update); }
                catch (LiberaFx.Converter.Gpu.GpuValidationException error) { given = error.Message; }
                Check(given.Contains(message, StringComparison.Ordinal), $"{source}: {given}");
            }
            JsonReject(c.CanonicalJson.Replace("\"libera.nodes.gpu/Fbm\"", "\"libera.nodes.gpu/UnknownFutureNoise\""), "MissingOperator");
            JsonReject(c.CanonicalJson.Replace("\"libera.nodes.gpu/Fbm\"", "\"studio.nodes.fx/Fbm\""), "MissingOperator");
            JsonReject(c.CanonicalJson.Replace("\"libera.nodes.gpu/Fbm\"", "\"UnknownFutureNoise\""), "InvalidJson");
            Check(LiberaFx.Converter.Gpu.GpuCompiler.Validate(LiberaFx.Converter.Gpu.GpuSamples.CreateNoiseGuardProbe()).Count == 0, "Computed invalid params are bounded runtime zeros");
        });
        Run("the budget of a program charges registers and packets", () =>
        {
            var kernel = LiberaFx.Converter.Gpu.GpuDsl.Compile("@Velocity = @Position; @Age = turbulence(@Position);",
                "k", LiberaFx.Converter.Gpu.KernelStage.Update);
            var program = One() with { Kernels = [kernel] };
            Check(LiberaFx.Converter.Gpu.GpuProgramBudget.Check(LiberaFx.Converter.Gpu.GpuCompiler.Compile(program)).Count == 0,
                "The noise fixture is inside the limits of a program");
            // The registers and the packet count as well: particles that fill the budget to the last whole one are too many.
            var full = LiberaFx.Converter.Gpu.GpuCompiler.Compile(program with
                { Capacity = (uint)(LiberaFx.Converter.Gpu.GpuProgramBudget.MaxWorkBytes / LiberaFx.Converter.Gpu.GpuParticleLayout.FullBytes) });
            Check(full.ParticleBufferBytes <= LiberaFx.Converter.Gpu.GpuProgramBudget.MaxWorkBytes &&
                LiberaFx.Converter.Gpu.GpuProgramBudget.Check(full).Single().Code == "WorkBudget",
                "The work budget charges registers and packets in addition to particles");
        });
        Run("a kernel that needs too many registers is named", () =>
        {
            // #225: 200 Float4 values live at once (each Color + its own constant, summed only afterwards) need 800 register words, past the
            // 512-word limit. Ids order the kernel: constants (c), then the reads (r), the values (a), the sums (s).
            const int liveValues = 200;
            var nodes = new List<GpuNode>();
            void Add(string id, GpuOp op, params string[] inputs) => nodes.Add(new() { Id = id, Op = op, Type = GpuType.Float4, Inputs = [.. inputs] });
            nodes.Add(new() { Id = "r", Op = GpuOp.ReadAttribute, Type = GpuType.Float4, Attribute = "Color" });
            for (var i = 0; i < liveValues; i++)
            {
                nodes.Add(new() { Id = $"c{i:000}", Op = GpuOp.Constant, Type = GpuType.Float4, Value = [i, i, i, i] });
                Add($"a{i:000}", GpuOp.Add, "r", $"c{i:000}");
            }
            Add("s000", GpuOp.Add, "a000", "a001");
            for (var i = 2; i < liveValues; i++) Add($"s{i - 1:000}", GpuOp.Add, $"s{i - 2:000}", $"a{i:000}");
            var program = new GpuProgram
            {
                Id = "registerLimit", Capacity = 1,
                Kernels = [new() { Id = "update", Stage = KernelStage.Update, Nodes = nodes, Writes = [new("w", "Color", $"s{liveValues - 2:000}")] }],
                Flow = [new() { Id = "updateStep", Kind = FlowKind.Update, Kernel = "update" }]
            };
            Check(GpuProgramBudget.Check(GpuCompiler.Compile(program)) is [{ Code: "RegisterWords", KernelId: "update" }],
                "The register limit names its kernel");
        });
        Run("sampling an asset directly is no operation: a Flow Map is read as a Field", () =>
        {
            foreach (var name in new[] { "sampleFlowMap", "sampleField", "fieldInside" })
                DslReject($"@Velocity = {name}(\"wind\", @Position);");
        });
        Run("noise range determinism and lattice continuity", () =>
        {
            // The values are the GPU interpreter's (the shader source compiled into Core, #291). The analytic derivatives
            // are checked through curl's divergence below and by liberafx_gpu_reference_tests against the CPU nodes.
            bool seedVaries = false;
            foreach (uint seed in new[] { 0u, 7u, uint.MaxValue })
                for (int i = 0; i < 30; i++)
                {
                    var p = new Vector3(i * 0.173f - 2.11f, i * 0.239f + 0.417f, 1.73f - i * 0.127f);
                    var value = CoreGpu.Noise(GpuOp.GradientNoise3D, p, seed);
                    Check(value is >= -1 and <= 1, "Gradient noise range");
                    Check(value == CoreGpu.Noise(GpuOp.GradientNoise3D, p, seed), "Noise determinism");
                    seedVaries |= MathF.Abs(value - CoreGpu.Noise(GpuOp.GradientNoise3D, p, seed + 1)) > 1e-4f;
                    for (int octaves = 1; octaves <= 8; octaves++)
                    {
                        float fbm = CoreGpu.Noise(GpuOp.Fbm, p, seed, octaves);
                        float turbulence = CoreGpu.Noise(GpuOp.Turbulence, p, seed, octaves);
                        var curl = CoreGpu.CurlNoise(p, seed, octaves);
                        Check(fbm is >= -1 and <= 1 && turbulence is >= 0 and <= 1, "Fractal output ranges");
                        Check(MathF.Abs(curl.X) <= 1.6f && MathF.Abs(curl.Y) <= 1.6f && MathF.Abs(curl.Z) <= 1.6f, "Curl component bound (not vector normalization)");
                    }
                }
            Check(seedVaries, "Seed variation");
            var left = CoreGpu.Noise(GpuOp.GradientNoise3D, new(-0.0001f, 0.23f, 0.47f), 3);
            var right = CoreGpu.Noise(GpuOp.GradientNoise3D, new(0.0001f, 0.23f, 0.47f), 3);
            Check(MathF.Abs(left - right) < 0.001f, "Continuous across a lattice boundary");
        });
        Run("curl noise RMS magnitude is about 0.5 for every octave count and gain", () =>
        {
            // The scale 0.4 * sum(amplitude) / sqrt(sum((amplitude * frequency)^2)) keeps the speed the same whatever
            // the octaves and gain, so Strength means the same push everywhere (#166).
            var random = new Random(17);
            var points = new Vector3[4000];
            for (int i = 0; i < points.Length; i++)
                points[i] = new((float)random.NextDouble() * 20 - 10, (float)random.NextDouble() * 20 - 10, (float)random.NextDouble() * 20 - 10);
            foreach (float gain in new[] { 0.3f, 0.5f, 0.8f, 1f })
                for (int octaves = 1; octaves <= 8; octaves++)
                {
                    double sum = 0, longest = 0;
                    foreach (var p in points)
                    {
                        var length = CoreGpu.CurlNoise(p, 17, octaves, gain).Length();
                        sum += length * length;
                        longest = Math.Max(longest, length);
                    }
                    var rms = Math.Sqrt(sum / points.Length);
                    Check(rms is > 0.44 and < 0.54 && longest < 1.8, $"Curl RMS {rms:F3} max {longest:F3} (octaves {octaves}, gain {gain})");
                }
        });
        Run("curl analytic field is divergence-free inside guarded domain", () =>
        {
            float max = 0;
            const float h = 0.001f;
            for (int i = 0; i < 25; i++)
            {
                var p = new Vector3(0.123f + i * 0.091f, 0.456f - i * 0.063f, -0.789f + i * 0.043f);
                var dx = (CoreGpu.CurlNoise(p + Vector3.UnitX * h, 7, 3) - CoreGpu.CurlNoise(p - Vector3.UnitX * h, 7, 3)) / (2 * h);
                var dy = (CoreGpu.CurlNoise(p + Vector3.UnitY * h, 7, 3) - CoreGpu.CurlNoise(p - Vector3.UnitY * h, 7, 3)) / (2 * h);
                var dz = (CoreGpu.CurlNoise(p + Vector3.UnitZ * h, 7, 3) - CoreGpu.CurlNoise(p - Vector3.UnitZ * h, 7, 3)) / (2 * h);
                max = MathF.Max(max, MathF.Abs(dx.X + dy.Y + dz.Z));
            }
            Check(max < 0.0015f, $"Curl central-difference divergence {max}");
            Console.WriteLine($"  measured max divergence {max:G6}, h={h}");
        });
        Run("noise nonfinite domain and bounded octave guards", () =>
        {
            foreach (var p in new[] { new Vector3(float.NaN, 0, 0), new(float.PositiveInfinity, 0, 0), new(1048577, 0, 0) })
            {
                Check(CoreGpu.Noise(GpuOp.GradientNoise3D, p) == 0 && CoreGpu.Noise(GpuOp.Fbm, p) == 0 &&
                    CoreGpu.Noise(GpuOp.Turbulence, p) == 0 && CoreGpu.CurlNoise(p) == Vector3.Zero, "Invalid noise domain zero");
            }
            foreach (int octave in new[] { int.MinValue, 0, 9, int.MaxValue })
                Check(CoreGpu.CurlNoise(new(1, 2, 3), 3, octave) == Vector3.Zero && CoreGpu.Noise(GpuOp.Fbm, new(1, 2, 3), 3, octave) == 0, "Octaves never unbounded");
            foreach (float gain in new[] { -1f, 1.1f, float.NaN, float.PositiveInfinity })
                Check(CoreGpu.Noise(GpuOp.Turbulence, new(1, 2, 3), 3, 4, gain) == 0, "Gain guard");
            Check(CoreGpu.Noise(GpuOp.Fbm, new(8193, 0, 0), 0, 8) == 0, "Highest octave coordinate bound");
            Near(CoreGpu.Noise(GpuOp.Fbm, new(0.2f, 0.3f, 0.4f), 7, 8, 0), CoreGpu.Noise(GpuOp.Fbm, new(0.2f, 0.3f, 0.4f), 7, 1, 0), 0, "Zero gain leaves first octave");
        });
        Run("append-only typed packet operands for math and noise", () =>
        {
            foreach (var p in new[] { LiberaFx.Converter.Gpu.GpuSamples.CreateMathProbe(), LiberaFx.Converter.Gpu.GpuSamples.CreateNoiseProbe() })
                foreach (var k in LiberaFx.Converter.Gpu.GpuCompiler.Compile(p).RegisterKernels)
                {
                    foreach (var instruction in k.Instructions)
                    {
                        if (instruction.Opcode == LiberaFx.Converter.Gpu.GpuInstructionOpcode.WriteAttribute) continue;
                        var op = (LiberaFx.Converter.Gpu.GpuOp)instruction.Opcode;
                        var d = LiberaFx.Converter.Gpu.GpuOperationRegistry.Operations[op];
                        var refs = instruction.Inputs.Select(input => input.Value.ValueType).ToArray();
                        if (d.Policy is not (LiberaFx.Converter.Gpu.TypePolicy.Literal or LiberaFx.Converter.Gpu.TypePolicy.Attribute or LiberaFx.Converter.Gpu.TypePolicy.Uniform))
                            Check(LiberaFx.Converter.Gpu.GpuOperationRegistry.TypesMatch(op, instruction.ValueType, refs), $"Packet types {op}");
                        if ((int)op >= 19) Check((int)instruction.Opcode == (int)op && (instruction.Aux == 0 || op == LiberaFx.Converter.Gpu.GpuOp.DecomposeTransform), "New ops no aux or opcode drift");
                    }
                    // #225: every encoded operand carries the type of the value it names.
                    var bytes = k.SerializeLittleEndian();
                    Check(bytes.Length == 64 + 32 * k.Encoded.Instructions.Count + (k.Encoded.Constants.Count + 3) / 4 * 16, "Packet size");
                    for (var n = 0; n < k.Encoded.Instructions.Count; n++)
                    {
                        var source = k.Encoded.Sources[n];
                        var words = k.Encoded.Instructions[n];
                        for (var j = 0; j < source.Inputs.Count; j++)
                            Check((words[2 + j] >> 24 & 15) == (source.Inputs[j].Lane < 0 ? (uint)source.Inputs[j].Value.ValueType : (uint)LiberaFx.Converter.Gpu.GpuType.Float), $"Operand type {source.Opcode}");
                    }
                }
            Check((uint)LiberaFx.Converter.Gpu.GpuInstructionOpcode.WriteAttribute == 18 && (int)LiberaFx.Converter.Gpu.GpuOp.CurlNoise == 40, "Store18 reservation");
        });
    }
    // The GPU interpreter's value of a scalar operation (Core, libera_gpu_pure_operation; #291).
    private static float ScalarMath(LiberaFx.Converter.Gpu.GpuOp op, float a, float b) => op switch
    {
        LiberaFx.Converter.Gpu.GpuOp.Lerp => CoreGpu.Scalar(op, a, b, 0.25f),
        LiberaFx.Converter.Gpu.GpuOp.Smoothstep => CoreGpu.Scalar(op, -1, 1, a),
        LiberaFx.Converter.Gpu.GpuOp.Remap => CoreGpu.Remap(a, new(-1, 1), new(0, 10)),
        _ => CoreGpu.Scalar(op, a, b)
    };
    private static float[] Array(Vector3 p) => [p.X, p.Y, p.Z];
    // Of the cases without a recorded reference (#395 gives the others the tolerance of their operation).
    private const float MathAbsolute = 0.0002f, MathRelative = 0.0001f;
    // Unreal reads committed copies of the two files; the other engines get them from --export.
    private static void CheckReferenceCases()
    {
        const string Copies = "Plugins/Unreal/LiberaRuntimeForUnreal/Source/LiberaTests/Private/Gpu/Fixtures";
        var root = new DirectoryInfo(AppContext.BaseDirectory);
        while (!File.Exists(Path.Combine(root.FullName, "LiberaFx.slnx"))) root = root.Parent ?? throw new InvalidOperationException("The repository was not found.");
        var directory = Directory.CreateTempSubdirectory("liberafx-references-");
        try
        {
            ExportReferenceCases(directory.FullName);
            foreach (var name in new[] { "math.reference.json", "noise.reference.json" })
            {
                string Text(string folder) => File.ReadAllText(Path.Combine(folder, name)).ReplaceLineEndings("\n").TrimEnd();
                Check(Text(directory.FullName) == Text(Path.Combine(root.FullName, Copies)), $"{Copies}/{name} is out of date: write it with Converter/Gpu.Tests --export <folder> and copy it");
            }
        }
        finally { directory.Delete(true); }
    }
    private static void ExportReferenceCases(string directory)
    {
        var points = new List<(string Label, Vector3 P, uint Seed)>
        {
            ("origin",Vector3.Zero,0),("positive",new(0.23f,0.41f,0.67f),0),("negative",new(-1.23f,0.41f,-0.67f),7),
            ("seed_max",new(0.23f,0.41f,0.67f),uint.MaxValue),("seed_one",new(0.23f,0.41f,0.67f),1),
            ("lattice_boundary",new(-0.0001f,0.23f,0.47f),3),("beyond_octave8",new(8193,0.23f,0.47f),0),
            ("outside_domain",new(1048577,0,0),0),("computed_overflow",new(2,3,4),9)
        };
        var center = new Vector3(0.123f, 0.456f, -0.789f); const float h = 0.001f;
        points.Add(("divergence_center", center, 7));
        foreach (var (label, axis) in new[] { ("x", Vector3.UnitX), ("y", Vector3.UnitY), ("z", Vector3.UnitZ) })
        { points.Add(($"divergence_plus_{label}", center + axis * h, 7)); points.Add(($"divergence_minus_{label}", center - axis * h, 7)); }
        var cases = points.Select(x => new
        {
            label = x.Label,
            inputPosition = Array(x.P),
            seed = x.Seed,
            expectedPosition = Array(CoreGpu.CurlNoise(x.P, x.Seed, 3, 0.5f)),
            expectedVelocity = new[] { CoreGpu.Noise(GpuOp.GradientNoise3D, x.P, x.Seed), CoreGpu.Noise(GpuOp.Fbm, x.P, x.Seed, 3, 0.5f), CoreGpu.Noise(GpuOp.Turbulence, x.P, x.Seed, 3, 0.5f) },
            expectedColor = new[] { CoreGpu.Noise(GpuOp.GradientNoise3D, x.P, unchecked(x.Seed + 1)), CoreGpu.Noise(GpuOp.Fbm, x.P, x.Seed, 8, 1), CoreGpu.Noise(GpuOp.Turbulence, x.P, x.Seed, 8, 1), 1f },
            expectedSize = new[] { MathF.Max(CoreGpu.Noise(GpuOp.Fbm, x.P, x.Seed, 1, 0), 0), /* a Size below 0 is 0 (#581) */ CoreGpu.Noise(GpuOp.Turbulence, x.P, x.Seed, 1, 0) }
        }).ToArray();
        var options = new JsonSerializerOptions { WriteIndented = true };
        File.WriteAllText(Path.Combine(directory, "noise.reference.json"), JsonSerializer.Serialize(new { floatTolerance = 0.0002, finiteDifferenceEpsilon = h, divergenceTolerance = 0.006, cases }, options));
        var mathCases = new List<object>();
        foreach (var op in LiberaFx.Converter.Gpu.GpuOperationRegistry.Operations.Keys.Where(o => (int)o is >= 19 and <= 36 or 7 or 8 or >= 70 and <= 76))
            foreach (var inputs in new[] { new float[] { -2.5f, -1.5f, 0.25f, 4 }, new[] { 0f, 1, 2, 0.5f }, new[] { 100f, 1e30f, -1e30f, -0f } })
            {
                // ±1e30 also covers the 2 pi wrap of huge angles: its products are exact, so GPUs that fuse its
                // multiply-subtract give the same wrapped angle as the CPU (LiberaMathWrapTwoPi).
                var a = new Vector3(1, 2, 3); var b = new Vector3(4, 5, 6);
                float[] expected = op == LiberaFx.Converter.Gpu.GpuOp.Cross ? Array(CoreGpu.Cross(a, b)) :
                    op == LiberaFx.Converter.Gpu.GpuOp.Dot ? [CoreGpu.Dot(a, b)] :
                    op == LiberaFx.Converter.Gpu.GpuOp.Distance ? [CoreGpu.Distance(a, b)] :
                    inputs.Select((x, i) => ScalarMath(op, x, new[] { 0.5f, 2, -2, 0 }[i])).ToArray();
                mathCases.Add(new
                {
                    kernelId = op.ToString().ToLowerInvariant(),
                    inputPosition = Array(a),
                    inputVelocity = Array(b),
                    inputColor = inputs,
                    outputAttribute = op == LiberaFx.Converter.Gpu.GpuOp.Cross ? "Position" : op is LiberaFx.Converter.Gpu.GpuOp.Dot or LiberaFx.Converter.Gpu.GpuOp.Distance ? "Rotation" : "Color",
                    expected,
                    absoluteTolerance = MathAbsolute,
                    relativeTolerance = MathRelative
                });
            }
        // #182 Decompose Transform: rotation with non-uniform scale, a reflection (negative scale), a gimbal-lock pitch,
        // a tiny uniform scale and a shear (not TRS: zeros, quaternion identity, Valid 0). Expected values are the shader's
        // own, compiled into Core (#291); --matrix-nodes checks the native CPU against the same matrices.
        foreach (var (row0, row1, row2) in DecomposeReferenceMatrices())
        {
            for (var selector = 0; selector < LiberaFx.Converter.Gpu.GpuOperationRegistry.DecomposeOutputs.Count; selector++)
            {
                var value = CoreGpu.Decompose(row0, row1, row2, new(0, 0, 0, 1), (uint)selector);
                var output = LiberaFx.Converter.Gpu.GpuOperationRegistry.DecomposeOutputs[selector];
                mathCases.Add(new
                {
                    kernelId = "decompose" + char.ToUpperInvariant(output[0]) + output[1..],
                    inputPosition = new[] { row1.X, row1.Y, row1.Z },
                    inputVelocity = new[] { row2.X, row2.Y, row2.Z },
                    inputColor = Array4(row0),
                    outputAttribute = selector == 4 ? "Color" : selector == 3 ? "Rotation" : "Position",
                    expected = selector == 4 ? Array4(value) : selector == 3 ? [value.X] : new[] { value.X, value.Y, value.Z },
                    absoluteTolerance = MathAbsolute,
                    relativeTolerance = MathRelative
                });
            }
        }
        foreach (var recorded in FormulaReferenceCases.Read())
        {
            mathCases.Add(new
            {
                kernelId = recorded.Kernel,
                inputPosition = recorded.Position,
                inputVelocity = recorded.Velocity,
                inputColor = recorded.Color,
                outputAttribute = recorded.Output,
                expected = recorded.Expected,
                absoluteTolerance = recorded.Absolute,
                relativeTolerance = recorded.Relative
            });
        }
        File.WriteAllText(Path.Combine(directory, "math.reference.json"), JsonSerializer.Serialize(new { cases = mathCases }, options));
    }

    private static float[] Array4(Vector4 v) => [v.X, v.Y, v.Z, v.W];

    // Rows 0..2 of the Decompose Transform reference matrices; translation is (row0.w, 2, -3) as in
    // GpuSamples.CreateDecomposeProbe.
    internal static (Vector4 Row0, Vector4 Row1, Vector4 Row2)[] DecomposeReferenceMatrices()
    {
        (Vector4, Vector4, Vector4) Trs(Vector3 degrees, Vector3 scale, float x)
        {
            return CoreGpu.ComposeTrs(new(x, 2, -3), degrees, scale);
        }
        return
        [
            Trs(new(10, -20, 30), new(2, 0.5f, 1.5f), 1),
            Trs(new(0, 0, 90), new(-1, 2, 3), -4),
            Trs(new(15, 90, 40), new(1, 1, 1), 0.5f),
            Trs(new(-120, 35, -150), new(0.001f, 0.001f, 0.001f), 7),
            (new(1, 0.5f, 0, 0), new(0, 1, 0, 2), new(0, 0, 1, -3))
        ];
    }
}
