using System.Numerics;
using System.Text.Json;

internal static partial class Program
{
    private static void Near(float a, float b, float tolerance, string message)
        => Check(float.IsFinite(a) && MathF.Abs(a - b) <= tolerance, $"{message}: {a} vs {b}");
    private static void RunExtensionTests()
    {
        Run("read-by-id attribute payload validation", () =>
        {
            var read = new LiberaGpu.Core.GpuNode { Id = "read", Op = LiberaGpu.Core.GpuOp.ReadAttributeById,
                Type = LiberaGpu.Core.GpuType.Float3, Attribute = "Position", Inputs = ["id"] };
            var program = WithWrite(One(C("id", LiberaGpu.Core.GpuType.Float, 0), read), "Velocity", "read");
            var compiled = LiberaGpu.Core.GpuCompiler.Compile(program);
            Check(compiled.RegisterKernels.Single().Instructions.Count > 0, "Read By ID lowers to a register packet.");
            Reject(WithWrite(One(C("id", LiberaGpu.Core.GpuType.Float, 0), read with { Attribute = "Missing" }), "Velocity", "read"), "TypeMismatch");
            Reject(One(C("id", LiberaGpu.Core.GpuType.Float, 0), read with { Op = LiberaGpu.Core.GpuOp.ReadParticleFound, Type = LiberaGpu.Core.GpuType.Bool }), "Payload");
        });
        Run("new math policies and four-lane lowering", () =>
        {
            var p = LiberaGpu.Core.GpuSamples.CreateMathProbe();
            Check(LiberaGpu.Core.GpuCompiler.Validate(p).Count == 0, "Math fixture validates");
            var c = LiberaGpu.Core.GpuCompiler.Compile(p);
            Check(c.Kernels.Count == 18 + 2 + 7 + 5, "All common math extension operations, Sin, Cos, the seven Fast ops and the five Decompose Transform outputs");
            foreach (var op in LiberaGpu.Core.GpuOperationRegistry.Operations.Keys.Where(o => (int)o >= 19 && o is not (LiberaGpu.Core.GpuOp.ReadAttributeById or LiberaGpu.Core.GpuOp.SampleField or LiberaGpu.Core.GpuOp.WorldField or LiberaGpu.Core.GpuOp.SceneDepth or LiberaGpu.Core.GpuOp.SceneCollide or LiberaGpu.Core.GpuOp.CollideShape or LiberaGpu.Core.GpuOp.PointSetRead or LiberaGpu.Core.GpuOp.DecomposeTransform)))
            {
                var defaults = LiberaGpu.Core.GpuOperationRegistry.GetDefaultInputs(op);
                Check(LiberaGpu.Core.GpuOperationRegistry.TryInferType(op, defaults.Select(i => i.DefaultType).ToArray(), out _), $"Valid registry defaults {op}");
            }
            Check(LiberaGpu.Core.GpuOperationRegistry.TypesMatch(LiberaGpu.Core.GpuOp.ReadAttributeById, LiberaGpu.Core.GpuType.Float4, [LiberaGpu.Core.GpuType.Float]),
                "Read By ID gets its result type from the selected attribute.");
            Check(LiberaGpu.Core.GpuOperationRegistry.TypesMatch(LiberaGpu.Core.GpuOp.SampleField, LiberaGpu.Core.GpuType.Float3, [LiberaGpu.Core.GpuType.Float3]) &&
                !LiberaGpu.Core.GpuOperationRegistry.TryInferType(LiberaGpu.Core.GpuOp.SampleField, [LiberaGpu.Core.GpuType.Float3], out _),
                "Sample Field gets its result type from the selected field.");
            Check(!LiberaGpu.Core.GpuOperationRegistry.TryInferType(LiberaGpu.Core.GpuOp.Lerp,
                [LiberaGpu.Core.GpuType.Float2, LiberaGpu.Core.GpuType.Float3, LiberaGpu.Core.GpuType.Float], out _), "Mixed dimensions rejected");
            Check(LiberaGpu.Core.GpuOperationRegistry.TryInferType(LiberaGpu.Core.GpuOp.Lerp,
                [LiberaGpu.Core.GpuType.Float4, LiberaGpu.Core.GpuType.Float, LiberaGpu.Core.GpuType.Float], out var t) && t == LiberaGpu.Core.GpuType.Float4, "Lerp scalar broadcast");
            Check(!LiberaGpu.Core.GpuOperationRegistry.TryInferType(LiberaGpu.Core.GpuOp.Cross,
                [LiberaGpu.Core.GpuType.Float4, LiberaGpu.Core.GpuType.Float4], out _), "Cross requires float3");
            Check(LiberaGpu.Core.GpuOperationRegistry.TryInferType(LiberaGpu.Core.GpuOp.Dot,
                [LiberaGpu.Core.GpuType.Float4, LiberaGpu.Core.GpuType.Float4], out t) && t == LiberaGpu.Core.GpuType.Float, "Dot float4->float");
            var remapDefaults = LiberaGpu.Core.GpuOperationRegistry.GetDefaultInputs(LiberaGpu.Core.GpuOp.Remap, LiberaGpu.Core.GpuType.Float4);
            Check(remapDefaults[0].DefaultType == LiberaGpu.Core.GpuType.Float4 && remapDefaults[1].DefaultValue.SequenceEqual(new double[] { 0, 1 }), "Remap defaults keep ranges while adapting lanes");
            // The Decompose Transform probes read rows, which only lowered programs have (#182).
            foreach (var kernel in p.Kernels.Where(kernel => !kernel.Id.StartsWith("decompose", StringComparison.Ordinal)))
            {
                var text = LiberaGpu.Core.GpuDsl.Emit(kernel);
                var copy = LiberaGpu.Core.GpuDsl.Compile(text.Text, kernel.Id, kernel.Stage, options: new()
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
            Near(LiberaGpu.Core.GpuMath.Mod(-5.5f, 2), -1.5f, 0, "Float mod follows dividend sign");
            Check(LiberaGpu.Core.GpuMath.Mod(-5, 2) == -1 && LiberaGpu.Core.GpuMath.Mod(int.MinValue, -1) == 0, "Signed remainder and overflow guard");
            Check(LiberaGpu.Core.GpuMath.Abs(int.MinValue) == int.MinValue, "Int abs wrapping minimum");
            Check(LiberaGpu.Core.GpuMath.Sign(uint.MaxValue) == 1 && LiberaGpu.Core.GpuMath.Mod(uint.MaxValue, 0) == 0, "Exact uint guards");
            foreach (var (a, b) in new[] { (2.5f, 2f), (3.5f, 4f), (-2.5f, -2f), (-3.5f, -4f) })
                Near(LiberaGpu.Core.GpuMath.Round(a), b, 0, "Ties-to-even round");
            Near(LiberaGpu.Core.GpuMath.Frac(-1.25f), 0.75f, 0, "Frac is floor-relative");
            Near(LiberaGpu.Core.GpuMath.Pow(-2, 3), -8, 1e-5f, "Negative integer power");
            Check(LiberaGpu.Core.GpuMath.Pow(-2, 0.5f) == 0 && LiberaGpu.Core.GpuMath.Pow(0, 0) == 1 && LiberaGpu.Core.GpuMath.Pow(0, -1) == 0, "Power domain");
            Check(LiberaGpu.Core.GpuMath.Exp(100) == 0 && LiberaGpu.Core.GpuMath.Sqrt(-1) == 0 && LiberaGpu.Core.GpuMath.Log(0) == 0, "Overflow/domain sanitization");
            Near(LiberaGpu.Core.GpuMath.Lerp(0, 10, 2), 20, 0, "Lerp not clamped");
            Near(LiberaGpu.Core.GpuMath.Smoothstep(0, 1, 0.5f), 0.5f, 0, "Smoothstep midpoint");
            Check(LiberaGpu.Core.GpuMath.Smoothstep(1, 1, 1) == 0, "Equal-edge smoothstep");
            Near(LiberaGpu.Core.GpuMath.Remap(3, new(0, 1), new(10, 20)), 40, 0, "Remap not clamped");
            Check(LiberaGpu.Core.GpuMath.Remap(3, new(0, 0), new(10, 20)) == 0, "Degenerate remap");
            Near(LiberaGpu.Core.GpuMath.Dot(new Vector3(1, 2, 3), new Vector3(4, 5, 6)), 32, 0, "Dot");
            Near(LiberaGpu.Core.GpuMath.Dot(new Vector4(1, 2, 3, 4), new Vector4(5, 6, 7, 8)), 70, 0, "Four-component dot");
            Check(LiberaGpu.Core.GpuMath.Cross(Vector3.UnitX, Vector3.UnitY) == Vector3.UnitZ, "Right-handed cross");
            foreach (var op in LiberaGpu.Core.GpuOperationRegistry.Operations.Keys.Where(o => (int)o is >= 19 and <= 36 && o is not (LiberaGpu.Core.GpuOp.Dot or LiberaGpu.Core.GpuOp.Cross or LiberaGpu.Core.GpuOp.Distance)))
                foreach (var a in new[] { float.NaN, float.PositiveInfinity, float.NegativeInfinity })
                    Check(ScalarMath(op, a, 2) == 0, $"Nonfinite math guard {op}");
        });
        Run("noise defaults types bounds and canonical identity", () =>
        {
            var kernel = LiberaGpu.Core.GpuDsl.Compile("@Position = curlnoise(@Position); @Age = fbm(@Position); @Rotation = turbulence(@Position);", "k", LiberaGpu.Core.KernelStage.Update);
            var p = One() with { Kernels = [kernel] };
            var c = LiberaGpu.Core.GpuCompiler.Compile(p);
            Check(kernel.Nodes.Where(n => n.Op is LiberaGpu.Core.GpuOp.Fbm or LiberaGpu.Core.GpuOp.Turbulence or LiberaGpu.Core.GpuOp.CurlNoise).All(n => n.Inputs.Count == 4), "DSL optional arguments materialized in IR");
            Check(LiberaGpu.Core.GpuCompiler.Serialize(LiberaGpu.Core.GpuCompiler.Parse(c.CanonicalJson)) == c.CanonicalJson, "New strings JSON roundtrip");
            var text = LiberaGpu.Core.GpuDsl.Emit(kernel);
            var copy = LiberaGpu.Core.GpuDsl.Compile(text.Text, "k", kernel.Stage, options: new() { NodeIdsBySpan = text.NodeIdsBySpan, WriteIdsBySpan = text.WriteIdsBySpan });
            Check(kernel.Nodes.All(n => copy.Nodes.Any(x => x.Id == n.Id && x.Op == n.Op)), "Noise graph/text same typed nodes");
            foreach (var source in new[] {"@Age=fbm(@Position,0u,0i,0.5);","@Age=turbulence(@Position,0u,9i,0.5);",
                "@Position=curlnoise(@Position,0u,4i,1.1);","@Age=fbm(@Position,0u,4,0.5);","@Age=gradientnoise3d(@Position,0);"})
                DslReject(source);
            JsonReject(c.CanonicalJson.Replace("\"Fbm\"", "\"UnknownFutureNoise\""), "InvalidJson");
            Check(LiberaGpu.Core.GpuCompiler.Validate(LiberaGpu.Core.GpuSamples.CreateNoiseGuardProbe()).Count == 0, "Computed invalid params are bounded runtime zeros");
        });
        Run("flow map resource semantics and backend lowering", () =>
        {
            var resources = new[]
            {
                new LiberaGpu.Core.ResourceDeclaration
                {
                    Id = "wind map/flow",
                    Kind = LiberaGpu.Core.ResourceKind.FlowMap2D,
                    FlowMap = new()
                    {
                        AxisU = LiberaGpu.Core.GpuAxis.Y,
                        AxisV = LiberaGpu.Core.GpuAxis.X,
                        WorldMinimumU = -10,
                        WorldMaximumU = 30,
                        WorldMinimumV = -20,
                        WorldMaximumV = 20
                    }
                }
            };
            var kernel = LiberaGpu.Core.GpuDsl.Compile(
                "@Velocity = sampleFlowMap(\"wind map/flow\", @Position); @Age = turbulence(@Position);",
                "k", LiberaGpu.Core.KernelStage.Update, resources: resources);
            var program = One() with { Resources = resources.ToList(), Kernels = [kernel] };
            var compiled = LiberaGpu.Core.GpuCompiler.Compile(program);
            Check(LiberaGpu.Core.GpuBackendCapabilities.Unreal.Validate(compiled).Count == 0 &&
                LiberaGpu.Core.GpuBackendCapabilities.Unity.Validate(compiled).Count == 0,
                "Both built-in backends accept the same canonical FlowMap and noise fixture");
            var limited = new LiberaGpu.Core.GpuBackendCapabilities("sample-host",
                LiberaGpu.Core.GpuBackendInput.RegisterPackets, 1,
                Enum.GetValues<LiberaGpu.Core.GpuInstructionOpcode>().Where(op =>
                    op != LiberaGpu.Core.GpuInstructionOpcode.SampleFlowMap),
                [LiberaGpu.Core.ResourceKind.Texture2D], 256, 256UL * 1024 * 1024);
            var registry = new LiberaGpu.Core.GpuBackendRegistry([limited]);
            var unsupported = registry.Validate(limited.Id, compiled);
            Check(registry.Profiles.Keys.ToHashSet(StringComparer.Ordinal)
                    .SetEquals(["unreal-lgpk", "unity-compute", "godot-lgpk", "sample-host"]) &&
                registry.Profiles[limited.Id].Resources.SetEquals([LiberaGpu.Core.ResourceKind.Texture2D]),
                "Capability discovery must expose the same registered profiles used to validate delivery");
            Check(registry.Validate("missing-host", compiled).Single().Code == "BackendUnknown",
                "Unregistered backends are rejected instead of falling back to an engine profile");
            Check(unsupported.Any(d => d.Code == "BackendResource" && d.Message.Contains("wind map/flow")) &&
                unsupported.Any(d => d.Code == "BackendOpcode" && d.KernelId == "k" && d.NodeId is not null && d.Span is not null),
                "A custom backend must reject unsupported resources and identify the authored operation");
            var incompatible = new LiberaGpu.Core.GpuBackendCapabilities("future-host",
                LiberaGpu.Core.GpuBackendInput.GeneratedShader, 2, [], [], null, 1);
            var constrained = new LiberaGpu.Core.GpuBackendCapabilities("small-host",
                LiberaGpu.Core.GpuBackendInput.RegisterPackets, 1,
                LiberaGpu.Core.GpuBackendCapabilities.Unreal.Opcodes,
                LiberaGpu.Core.GpuBackendCapabilities.Unreal.Resources, 1, compiled.ParticleBufferBytes);
            var customRegistry = new LiberaGpu.Core.GpuBackendRegistry([incompatible, constrained]);
            Check(customRegistry.Validate(incompatible.Id, compiled).Single().Code == "BackendAbi",
                "A backend must reject an incompatible ABI before evaluating its capabilities");
            var capacityDiagnostics = customRegistry.Validate(constrained.Id, compiled);
            Check(capacityDiagnostics.Any(d => d.Code == "BackendRegisters" && d.KernelId == "k") &&
                capacityDiagnostics.Any(d => d.Code == "BackendBudget"),
                "Interpreter admission must charge register scratch and packet storage in addition to particles");
            var instruction = compiled.RegisterKernels.Single().Instructions.Single(i =>
                i.Opcode == LiberaGpu.Core.GpuInstructionOpcode.SampleFlowMap);
            Check(instruction.Type == LiberaGpu.Core.GpuType.Float3 && instruction.Aux == 0 &&
                instruction.D == 1 && instruction.FloatImmediate == new Vector4(-10, -20, 40, 40),
                "World sampling packs the typed resource index, axis pair and bounds");
            using var metadataDocument = JsonDocument.Parse(compiled.ExportMetadataJson());
            var metadata = metadataDocument.RootElement;
            Check(metadata.GetProperty("resources")[0].GetProperty("kind").GetString() == "FlowMap2D" &&
                metadata.GetProperty("resources")[0].GetProperty("flowMap").GetProperty("axisU").GetString() == "Y" &&
                metadata.GetProperty("kernels")[0].GetProperty("flowMapResourceIds")[0].GetString() == "wind map/flow",
                "Backend metadata carries the resource meaning and per-kernel binding");
            using var textureMetadataDocument = JsonDocument.Parse(
                LiberaGpu.Core.GpuCompiler.Compile(LiberaGpu.Core.GpuSamples.CreateEmitter() with
                    { Resources = [new() { Id = "plainTexture", Kind = LiberaGpu.Core.ResourceKind.Texture2D }] })
                    .ExportMetadataJson());
            Check(!textureMetadataDocument.RootElement.GetProperty("resources")[0].TryGetProperty("flowMap", out _),
                "Ordinary Texture2D metadata omits optional FlowMap settings for Unreal import");
            var emitted = LiberaGpu.Core.GpuDsl.Emit(kernel, resources: resources);
            var copy = LiberaGpu.Core.GpuDsl.Compile(emitted.Text, "k", kernel.Stage, options: new()
            {
                NodeIdsBySpan = emitted.NodeIdsBySpan,
                WriteIdsBySpan = emitted.WriteIdsBySpan
            }, resources: resources);
            Check(copy.Nodes.Any(node => node.Op == LiberaGpu.Core.GpuOp.SampleFlowMap &&
                node.Resource == "wind map/flow" && node.Type == LiberaGpu.Core.GpuType.Float3),
                "Flow-map DSL roundtrip preserves resource ID and coordinate type");
            var uvKernel = LiberaGpu.Core.GpuDsl.Compile(
                "@Size = sampleFlowMap(\"wind map/flow\", float2(0.25, 0.75));",
                "k", LiberaGpu.Core.KernelStage.Update, resources: resources);
            var uvInstruction = LiberaGpu.Core.GpuCompiler.Compile(
                One() with { Resources = resources.ToList(), Kernels = [uvKernel] })
                .RegisterKernels.Single().Instructions.Single(i =>
                    i.Opcode == LiberaGpu.Core.GpuInstructionOpcode.SampleFlowMap);
            Check(uvInstruction.Type == LiberaGpu.Core.GpuType.Float2 &&
                uvInstruction.D == uint.MaxValue && uvInstruction.FloatImmediate == Vector4.Zero,
                "UV sampling needs no world-projection payload");
            var invalid = program with { Resources = [resources[0] with { FlowMap = resources[0].FlowMap! with { AxisV = LiberaGpu.Core.GpuAxis.Y } }] };
            Check(LiberaGpu.Core.GpuCompiler.Validate(invalid).Any(d => d.Code == "FlowMapSettings"),
                "Duplicate world axes are rejected");
            var wrongKind = program with { Resources = [resources[0] with { Kind = LiberaGpu.Core.ResourceKind.Texture2D }] };
            Check(LiberaGpu.Core.GpuCompiler.Validate(wrongKind).Any(d => d.Code == "FlowMapResource"),
                "Flow-map sampling cannot bind an ordinary Texture2D declaration");
        });
        Run("noise range determinism derivatives and lattice continuity", () =>
        {
            float maxDerivativeError = 0;
            bool seedVaries = false;
            foreach (uint seed in new[] { 0u, 7u, uint.MaxValue })
                for (int i = 0; i < 30; i++)
                {
                    var p = new Vector3(i * 0.173f - 2.11f, i * 0.239f + 0.417f, 1.73f - i * 0.127f);
                    var sample = LiberaGpu.Core.GpuNoise.GradientNoiseDerivative3D(p, seed);
                    Check(sample.Value is >= -1 and <= 1, "Gradient noise range");
                    Check(LiberaGpu.Core.GpuNoise.GradientNoise3D(p, seed) == LiberaGpu.Core.GpuNoise.GradientNoise3D(p, seed), "Noise determinism");
                    seedVaries |= MathF.Abs(sample.Value - LiberaGpu.Core.GpuNoise.GradientNoise3D(p, seed + 1)) > 1e-4f;
                    const float h = 0.001f;
                    foreach (var (axis, expected) in new[] { (Vector3.UnitX, sample.Derivative.X), (Vector3.UnitY, sample.Derivative.Y), (Vector3.UnitZ, sample.Derivative.Z) })
                    {
                        var central = (LiberaGpu.Core.GpuNoise.GradientNoise3D(p + axis * h, seed) - LiberaGpu.Core.GpuNoise.GradientNoise3D(p - axis * h, seed)) / (2 * h);
                        maxDerivativeError = MathF.Max(maxDerivativeError, MathF.Abs(central - expected));
                    }
                    for (int octaves = 1; octaves <= 8; octaves++)
                    {
                        float fbm = LiberaGpu.Core.GpuNoise.Fbm(p, seed, octaves);
                        float turbulence = LiberaGpu.Core.GpuNoise.Turbulence(p, seed, octaves);
                        var curl = LiberaGpu.Core.GpuNoise.CurlNoise(p, seed, octaves);
                        Check(fbm is >= -1 and <= 1 && turbulence is >= 0 and <= 1, "Fractal output ranges");
                        Check(MathF.Abs(curl.X) <= 1.6f && MathF.Abs(curl.Y) <= 1.6f && MathF.Abs(curl.Z) <= 1.6f, "Curl component bound (not vector normalization)");
                    }
                }
            Check(seedVaries && maxDerivativeError < 0.0015f, $"Seed variation and analytic derivatives {maxDerivativeError}");
            var left = LiberaGpu.Core.GpuNoise.GradientNoiseDerivative3D(new(-0.0001f, 0.23f, 0.47f), 3);
            var right = LiberaGpu.Core.GpuNoise.GradientNoiseDerivative3D(new(0.0001f, 0.23f, 0.47f), 3);
            Check(MathF.Abs(left.Value - right.Value) < 0.001f && Vector3.Distance(left.Derivative, right.Derivative) < 0.003f, "C1 lattice boundary");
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
                        var length = LiberaGpu.Core.GpuNoise.CurlNoise(p, 17, octaves, gain).Length();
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
                var dx = (LiberaGpu.Core.GpuNoise.CurlNoise(p + Vector3.UnitX * h, 7, 3) - LiberaGpu.Core.GpuNoise.CurlNoise(p - Vector3.UnitX * h, 7, 3)) / (2 * h);
                var dy = (LiberaGpu.Core.GpuNoise.CurlNoise(p + Vector3.UnitY * h, 7, 3) - LiberaGpu.Core.GpuNoise.CurlNoise(p - Vector3.UnitY * h, 7, 3)) / (2 * h);
                var dz = (LiberaGpu.Core.GpuNoise.CurlNoise(p + Vector3.UnitZ * h, 7, 3) - LiberaGpu.Core.GpuNoise.CurlNoise(p - Vector3.UnitZ * h, 7, 3)) / (2 * h);
                max = MathF.Max(max, MathF.Abs(dx.X + dy.Y + dz.Z));
            }
            Check(max < 0.0015f, $"Curl central-difference divergence {max}");
            Console.WriteLine($"  measured max divergence {max:G6}, h={h}");
        });
        Run("noise nonfinite domain and bounded octave guards", () =>
        {
            foreach (var p in new[] { new Vector3(float.NaN, 0, 0), new(float.PositiveInfinity, 0, 0), new(1048577, 0, 0) })
            {
                Check(LiberaGpu.Core.GpuNoise.GradientNoise3D(p) == 0 && LiberaGpu.Core.GpuNoise.Fbm(p) == 0 &&
                    LiberaGpu.Core.GpuNoise.Turbulence(p) == 0 && LiberaGpu.Core.GpuNoise.CurlNoise(p) == Vector3.Zero, "Invalid noise domain zero");
            }
            foreach (int octave in new[] { int.MinValue, 0, 9, int.MaxValue })
                Check(LiberaGpu.Core.GpuNoise.CurlNoise(new(1, 2, 3), 3, octave) == Vector3.Zero && LiberaGpu.Core.GpuNoise.Fbm(new(1, 2, 3), 3, octave) == 0, "Octaves never unbounded");
            foreach (float gain in new[] { -1f, 1.1f, float.NaN, float.PositiveInfinity })
                Check(LiberaGpu.Core.GpuNoise.Turbulence(new(1, 2, 3), 3, 4, gain) == 0, "Gain guard");
            Check(LiberaGpu.Core.GpuNoise.Fbm(new(8193, 0, 0), 0, 8) == 0, "Highest octave coordinate bound");
            Near(LiberaGpu.Core.GpuNoise.Fbm(new(0.2f, 0.3f, 0.4f), 7, 8, 0), LiberaGpu.Core.GpuNoise.Fbm(new(0.2f, 0.3f, 0.4f), 7, 1, 0), 0, "Zero gain leaves first octave");
        });
        Run("append-only typed packet operands for math and noise", () =>
        {
            foreach (var p in new[] { LiberaGpu.Core.GpuSamples.CreateMathProbe(), LiberaGpu.Core.GpuSamples.CreateNoiseProbe() })
                foreach (var k in LiberaGpu.Core.GpuCompiler.Compile(p).RegisterKernels)
                {
                    var types = new Dictionary<uint, LiberaGpu.Core.GpuType>();
                    foreach (var instruction in k.Instructions)
                    {
                        if (instruction.Opcode == LiberaGpu.Core.GpuInstructionOpcode.WriteAttribute) continue;
                        var op = (LiberaGpu.Core.GpuOp)instruction.Opcode;
                        var d = LiberaGpu.Core.GpuOperationRegistry.Operations[op];
                        var refs = new[] { instruction.A, instruction.B, instruction.C, instruction.D }.Take(d.MaxInputs).Where(r => r != uint.MaxValue).ToArray();
                        if (d.Policy is not (LiberaGpu.Core.TypePolicy.Literal or LiberaGpu.Core.TypePolicy.Attribute or LiberaGpu.Core.TypePolicy.Uniform))
                            Check(LiberaGpu.Core.GpuOperationRegistry.TypesMatch(op, instruction.Type, refs.Select(r => types[r]).ToArray()), $"Packet types {op}");
                        if ((int)op >= 19) Check((int)instruction.Opcode == (int)op && (instruction.Aux == 0 || op == LiberaGpu.Core.GpuOp.DecomposeTransform), "New ops no aux or opcode drift");
                        types[instruction.Destination] = instruction.Type;
                    }
                    // #225: every encoded operand carries the type of the SSA value it names.
                    var bytes = k.SerializeLittleEndian();
                    Check(bytes.Length == 64 + 32 * k.Encoded.Instructions.Count + (k.Encoded.Constants.Count + 3) / 4 * 16, "Packet size");
                    for (var n = 0; n < k.Encoded.Instructions.Count; n++)
                    {
                        var source = k.Instructions[k.Encoded.Sources[n]];
                        var words = k.Encoded.Instructions[n];
                        var refs = new[] { source.A, source.B, source.C, source.D };
                        for (var j = 0; j < 4; j++)
                        {
                            if (refs[j] == uint.MaxValue || (j == 3 && LiberaGpu.Core.GpuEncodedKernel.HasImmediateOperand(source))) continue;
                            Check((words[2 + j] >> 24 & 15) == (uint)k.Instructions[(int)refs[j]].Type, $"Operand type {source.Opcode}");
                        }
                    }
                }
            Check((uint)LiberaGpu.Core.GpuInstructionOpcode.WriteAttribute == 18 && (int)LiberaGpu.Core.GpuOp.CurlNoise == 40, "Store18 reservation");
        });
    }
    private static float ScalarMath(LiberaGpu.Core.GpuOp op, float a, float b) => op switch
    {
        LiberaGpu.Core.GpuOp.Abs => LiberaGpu.Core.GpuMath.Abs(a),
        LiberaGpu.Core.GpuOp.Floor => LiberaGpu.Core.GpuMath.Floor(a),
        LiberaGpu.Core.GpuOp.Ceil => LiberaGpu.Core.GpuMath.Ceil(a),
        LiberaGpu.Core.GpuOp.Round => LiberaGpu.Core.GpuMath.Round(a),
        LiberaGpu.Core.GpuOp.Frac => LiberaGpu.Core.GpuMath.Frac(a),
        LiberaGpu.Core.GpuOp.Mod => LiberaGpu.Core.GpuMath.Mod(a, b),
        LiberaGpu.Core.GpuOp.Sign => LiberaGpu.Core.GpuMath.Sign(a),
        LiberaGpu.Core.GpuOp.Pow => LiberaGpu.Core.GpuMath.Pow(a, b),
        LiberaGpu.Core.GpuOp.Sqrt => LiberaGpu.Core.GpuMath.Sqrt(a),
        LiberaGpu.Core.GpuOp.Exp => LiberaGpu.Core.GpuMath.Exp(a),
        LiberaGpu.Core.GpuOp.Log => LiberaGpu.Core.GpuMath.Log(a),
        LiberaGpu.Core.GpuOp.Lerp => LiberaGpu.Core.GpuMath.Lerp(a, b, 0.25f),
        LiberaGpu.Core.GpuOp.Smoothstep => LiberaGpu.Core.GpuMath.Smoothstep(-1, 1, a),
        LiberaGpu.Core.GpuOp.Remap => LiberaGpu.Core.GpuMath.Remap(a, new(-1, 1), new(0, 10)),
        LiberaGpu.Core.GpuOp.Saturate => LiberaGpu.Core.GpuMath.Saturate(a),
        LiberaGpu.Core.GpuOp.Sin => LiberaGpu.Core.GpuShaderMath.Sin(a),
        LiberaGpu.Core.GpuOp.Cos => LiberaGpu.Core.GpuShaderMath.Cos(a),
        >= LiberaGpu.Core.GpuOp.FSin and <= LiberaGpu.Core.GpuOp.FPow => LiberaGpu.Core.GpuMath.Fast(op, a, b),
        _ => throw new InvalidOperationException()
    };
    private static float[] Array(Vector3 p) => [p.X, p.Y, p.Z];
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
            expectedPosition = Array(LiberaGpu.Core.GpuNoise.CurlNoise(x.P, x.Seed, 3, 0.5f)),
            expectedVelocity = new[] { LiberaGpu.Core.GpuNoise.GradientNoise3D(x.P, x.Seed), LiberaGpu.Core.GpuNoise.Fbm(x.P, x.Seed, 3, 0.5f), LiberaGpu.Core.GpuNoise.Turbulence(x.P, x.Seed, 3, 0.5f) },
            expectedColor = new[] { LiberaGpu.Core.GpuNoise.GradientNoise3D(x.P, unchecked(x.Seed + 1)), LiberaGpu.Core.GpuNoise.Fbm(x.P, x.Seed, 8, 1), LiberaGpu.Core.GpuNoise.Turbulence(x.P, x.Seed, 8, 1), 1f },
            expectedSize = new[] { LiberaGpu.Core.GpuNoise.Fbm(x.P, x.Seed, 1, 0), LiberaGpu.Core.GpuNoise.Turbulence(x.P, x.Seed, 1, 0) }
        }).ToArray();
        var options = new JsonSerializerOptions { WriteIndented = true };
        File.WriteAllText(Path.Combine(directory, "noise.reference.json"), JsonSerializer.Serialize(new { floatTolerance = 0.0002, finiteDifferenceEpsilon = h, divergenceTolerance = 0.006, cases }, options));
        var mathCases = new List<object>();
        foreach (var op in LiberaGpu.Core.GpuOperationRegistry.Operations.Keys.Where(o => (int)o is >= 19 and <= 36 or 7 or 8 or >= 70 and <= 76))
            foreach (var inputs in new[] { new float[] { -2.5f, -1.5f, 0.25f, 4 }, new[] { 0f, 1, 2, 0.5f }, new[] { 100f, 1e30f, -1e30f, -0f } })
            {
                // ±1e30 also covers the 2 pi wrap of huge angles: its products are exact, so GPUs that fuse its
                // multiply-subtract give the same wrapped angle as the CPU (LiberaMathWrapTwoPi).
                var a = new Vector3(1, 2, 3); var b = new Vector3(4, 5, 6);
                float[] expected = op == LiberaGpu.Core.GpuOp.Cross ? Array(LiberaGpu.Core.GpuMath.Cross(a, b)) :
                    op == LiberaGpu.Core.GpuOp.Dot ? [LiberaGpu.Core.GpuMath.Dot(a, b)] :
                    op == LiberaGpu.Core.GpuOp.Distance ? [LiberaGpu.Core.GpuMath.Distance(a, b)] :
                    inputs.Select((x, i) => ScalarMath(op, x, new[] { 0.5f, 2, -2, 0 }[i])).ToArray();
                mathCases.Add(new
                {
                    kernelId = op.ToString().ToLowerInvariant(),
                    inputPosition = Array(a),
                    inputVelocity = Array(b),
                    inputColor = inputs,
                    outputAttribute = op == LiberaGpu.Core.GpuOp.Cross ? "Position" : op is LiberaGpu.Core.GpuOp.Dot or LiberaGpu.Core.GpuOp.Distance ? "Rotation" : "Color",
                    expected
                });
            }
        // #182 Decompose Transform: rotation with non-uniform scale, a reflection (negative scale), a gimbal-lock pitch,
        // a tiny uniform scale and a shear (not TRS: zeros, quaternion identity, Valid 0). Expected values are the CPU
        // algorithm's (GpuDecompose is its port; --matrix-nodes checks the native CPU against the same matrices).
        foreach (var (row0, row1, row2) in DecomposeReferenceMatrices())
        {
            var result = LiberaGpu.Core.GpuDecompose.Decompose(row0, row1, row2, new(0, 0, 0, 1));
            for (var selector = 0; selector < LiberaGpu.Core.GpuOperationRegistry.DecomposeOutputs.Count; selector++)
            {
                var value = result.Output(selector);
                var output = LiberaGpu.Core.GpuOperationRegistry.DecomposeOutputs[selector];
                mathCases.Add(new
                {
                    kernelId = "decompose" + char.ToUpperInvariant(output[0]) + output[1..],
                    inputPosition = new[] { row1.X, row1.Y, row1.Z },
                    inputVelocity = new[] { row2.X, row2.Y, row2.Z },
                    inputColor = Array4(row0),
                    outputAttribute = selector == 4 ? "Color" : selector == 3 ? "Rotation" : "Position",
                    expected = selector == 4 ? Array4(value) : selector == 3 ? [value.X] : new[] { value.X, value.Y, value.Z }
                });
            }
        }
        File.WriteAllText(Path.Combine(directory, "math.reference.json"), JsonSerializer.Serialize(new { absoluteTolerance = 0.0002, relativeTolerance = 0.0001, cases = mathCases }, options));
    }

    private static float[] Array4(Vector4 v) => [v.X, v.Y, v.Z, v.W];

    // Rows 0..2 of the Decompose Transform reference matrices; translation is (row0.w, 2, -3) as in
    // GpuSamples.CreateDecomposeProbe.
    internal static (Vector4 Row0, Vector4 Row1, Vector4 Row2)[] DecomposeReferenceMatrices()
    {
        (Vector4, Vector4, Vector4) Trs(Vector3 degrees, Vector3 scale, float x)
        {
            var r = LiberaGpu.Core.GpuDecompose.Rotation(degrees);
            return (new(r[0] * scale.X, r[1] * scale.Y, r[2] * scale.Z, x), new(r[3] * scale.X, r[4] * scale.Y, r[5] * scale.Z, 2),
                new(r[6] * scale.X, r[7] * scale.Y, r[8] * scale.Z, -3));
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
