using System.Runtime.InteropServices;
using System.Buffers.Binary;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Gpu;

internal static partial class Program
{
    private static int passed;
    private static void Check(bool value, string message)
    { if (!value) throw new InvalidOperationException(message); }
    private static void Reject(GpuProgram p, string code)
    {
        var diagnostics = GpuCompiler.Validate(p);
        Check(diagnostics.Any(d => d.Code == code), $"Expected {code}, got {string.Join(",", diagnostics.Select(d => d.Code))}");
        try { GpuCompiler.Compile(p); throw new InvalidOperationException("Invalid program compiled."); }
        catch (GpuValidationException) { }
    }
    private static void JsonReject(string text, string? code = null, GpuLimits? limits = null)
    {
        try { GpuCompiler.Parse(text, limits); throw new InvalidOperationException("Invalid JSON accepted."); }
        catch (GpuValidationException e) { if (code is not null) Check(e.Diagnostics.Any(d => d.Code == code), $"Expected {code}."); }
    }
    private static void DslReject(string text)
    {
        try { GpuDsl.Compile(text, "k", KernelStage.Update); throw new InvalidOperationException("Invalid DSL accepted."); }
        catch (GpuValidationException e) { Check(e.Diagnostics.Any(d => d.Span is not null), "DSL diagnostic needs text span."); }
    }
    private static GpuNode C(string id, GpuType t, params double[] value) => new() { Id = id, Op = GpuOp.Constant, Type = t, Value = value.ToList() };
    private static GpuProgram One(params GpuNode[] nodes) => new()
    {
        Id = "p",
        Capacity = 128,
        Kernels = [new() { Id = "k", Stage = KernelStage.Update, Nodes = nodes.ToList() }],
        Flow = [new() { Id = "f", Kind = FlowKind.Update, Kernel = "k" }]
    };
    private static GpuProgram WithWrite(GpuProgram p, string attr, string value) => p with
    { Kernels = [p.Kernels[0] with { Writes = [new("w", attr, value)] }] };
    private static void Run(string name, Action action)
    { action(); passed++; Console.WriteLine($"PASS {name}"); }
    public static int Main(string[] args)
    {
        try
        {
            // First in this process: the descriptors are built once.
            Run("packets, names and hashes do not build the operators' descriptors (#318)", () =>
            {
                Check(GpuOperatorNames.BuiltInPacketHash != 0 && GpuOperatorNames.Packs.Count == 1, "The packet hash and packs");
                Check(GpuOperatorNames.FullName(GpuInstructionOpcode.Mul) == "libera.nodes.gpu/Mul", "An instruction's name");
                Check(GpuOperationRegistry.DecomposeOutputs.Count == 5 && GpuOperationRegistry.DecomposeType(4) == GpuType.Float4, "Decompose outputs");
                Check(!GpuOperationRegistry.Built, "None of them may build the descriptors");
                Check(GpuOperationRegistry.Operations[GpuOp.DecomposeTransform].Outputs.Select(output => output.Id)
                    .SequenceEqual(GpuOperationRegistry.DecomposeOutputs) && GpuOperationRegistry.Built, "The first operator builds them");
            });
            Run("validation reports a node of any type, and never throws (#320)", () =>
            {
                foreach (var (op, descriptor) in GpuOperationRegistry.Operations)
                    foreach (var type in Enum.GetValues<GpuType>())
                    {
                        var problems = GpuCompiler.Validate(One(new GpuNode { Id = "n", Op = op, Type = type,
                            Inputs = [.. Enumerable.Repeat("", descriptor.MinInputs)] }));
                        Check(type != GpuType.Quaternion || problems.Any(problem => problem.NodeId == "n"), $"{op} accepts the type Quaternion.");
                    }
            });
            Run("every operator accepts its own unconnected inputs (#322)", () =>
            {
                foreach (var (op, descriptor) in GpuOperationRegistry.Operations)
                    if (descriptor.Policy is not (TypePolicy.Literal or TypePolicy.Attribute or TypePolicy.Uniform))
                        Check(Enum.GetValues<GpuType>().Where(type => type != GpuType.Quaternion).Any(type => GpuOperationRegistry.TypesMatch(op, type,
                            GpuOperationRegistry.GetDefaultInputs(op, type).Take(descriptor.MinInputs).Select(input => input.DefaultType).ToArray())),
                            $"{op} refuses the types of its unconnected inputs.");
            });
            Run("particle and uniform ABI", () =>
            {
                // #225: the rows that a particle has follow from what is stored, value by value as in Core's GpuContractParityTests.
                Check(GpuParticleLayout.Of([]) == 2 && GpuParticleLayout.Of(["Position", "Size", "Age", "Lifetime", "Alive", "Seed"]) == 2 &&
                    GpuParticleLayout.Of(["Velocity"]) == 67 && GpuParticleLayout.Of(["Rotation"]) == 67 && GpuParticleLayout.Of(["Color"]) == 131 &&
                    GpuParticleLayout.Of(ParticleAbi.Attributes.Select(item => item.Id)) == 196, "The layout word");
                Check(GpuParticleLayout.Bytes(2) == 32 && GpuParticleLayout.Bytes(131) == 48 && GpuParticleLayout.Bytes(196) == GpuParticleLayout.FullBytes &&
                    GpuParticleLayout.FullBytes == 64 && GpuParticleLayout.NamedSlot == 9, "The bytes of a particle");
                Check(GpuParticleLayout.Attributes.Select((a, slot) => Enum.Parse<GpuAttributeSlot>(a.Id) == (GpuAttributeSlot)slot).All(same => same), "Generated slots");
                Check(Marshal.SizeOf<LiberaGpuUniforms>() == 48, "Uniform stride");
                Check(Marshal.OffsetOf<LiberaGpuUniforms>(nameof(LiberaGpuUniforms.EmitterPosition)).ToInt32() == 32, "Emitter offset");
            });
            Run("roundtrip deterministic exports and metadata isolation", () =>
            {
                var p = GpuSamples.CreateEmitter();
                var c = GpuCompiler.Compile(p);
                var json = GpuCompiler.Serialize(p);
                Check(GpuCompiler.Serialize(GpuCompiler.Parse(json)) == json, "JSON roundtrip");
                var reordered = p with { Kernels = p.Kernels.AsEnumerable().Reverse().Select(k => k with { Nodes = k.Nodes.AsEnumerable().Reverse().ToList() }).ToList() };
                var other = GpuCompiler.Compile(reordered);
                Check(c.ContentHash == other.ContentHash, "Canonical hash must ignore node/kernel list ordering");
                static string Packets(CompiledGpuProgram program) => string.Join(",", program.RegisterKernels
                    .OrderBy(k => k.KernelId, StringComparer.Ordinal).Select(k => Convert.ToBase64String(k.SerializeLittleEndian())));
                Check(Packets(c) == Packets(other), "Deterministic register packets");
                Check(c.Kernels.All(k => k.ThreadsX == 64 && k.DispatchGroupsX == 64), "Dispatch metadata");
                Check(c.ParticleBufferBytes == 4096UL * (uint)c.ParticleStride && c.ParticleStride == GpuParticleLayout.Bytes(c.ParticleLayout) && c.GetExportMetadata().ParticleStride == c.ParticleStride &&
                    c.RegisterKernels.All(k => BitConverter.ToUInt32(k.SerializeLittleEndian(), 52) == c.ParticleLayout) && !c.RuntimeExecuted, "Export-only metadata");
                var metadata = JsonNode.Parse(c.ExportMetadataJson())!;
                Check(metadata["purpose"]!.GetValue<string>() == "SourceExport", "Metadata enum strings");
                Check(metadata["flow"]![0]!["kernelId"]!.GetValue<string>() == "spawn", "Flow kernel references");
                var before = c.ExportMetadataJson();
                p.Kernels.Clear(); p.Flow.Clear(); p.Attributes.Clear();
                Check(c.ExportMetadataJson() == before, "Compiled object must snapshot frontend lists");
            });
            Run("GPU Spawn emitter shapes", VerifyEmitterShapes);
            Run("Shared CPU/GPU random rule (#213)", VerifySharedRandom);
            Run("Constraint settings, lowering and metadata", VerifyConstraintModel);
            Run("Constraint solver twin: rope, cloth, pin, break, recycled slots", VerifyConstraintSolve);
            Run("Particle sort twin: keys, bitonic network, dead slots and ties (#168)", VerifyParticleSort);
            Run("Particle sort twin: Cells and Buckets digits and the stable counting order (#226)", VerifyParticleBucketSort);
            Run("Particle Goal spring and arrive lowering", VerifyGoals);
            Run("Named attributes nothing writes are not stored", VerifyUnwrittenAttributes);
            Run("Variables of a kernel", VerifyVariables);
            Run("Collide Shape lowering matches the CPU Collide nodes", VerifyCollideShapes);
            Run("Scalability and Quality Tier in GPU programs", VerifyScalability);
            Run("an F-Curve in a GPU Particle is one instruction (#270)", () =>
            {
                var program = GpuCompiler.Compile(WithWrite(One(C("time", GpuType.Float, 0.5),
                    new() { Id = "curve", Op = GpuOp.FCurve, Type = GpuType.Float, Inputs = ["time"], Curve = GpuCurveData.DefaultLinear() }), "Rotation", "curve"));
                Check(program.RegisterKernels.Single().Instructions.Any(i => i.Opcode == GpuInstructionOpcode.CurveLut), "An F-Curve is one CurveLut instruction");
            });
            Run("node packs: what the registry and the lowering builder refuse (#320)", VerifyNodePacks);
            Run("node pack files: read whole or refused whole, and what their nodes say (#323)", VerifyNodePackFiles);
            Run("node pack formulas: what they refuse, where, and that they give the hand-made nodes (#323)", VerifyNodePackFormulas);
            Run("node pack DLLs: run only with permission for exactly their content, and give the hand-made nodes (#325)", VerifyNodePackDlls);
            Run("the longest lifetime of GPU particles", VerifyLifetimeBounds);
            Run("Finish State uniforms", VerifyFinishUniforms);
            Run("Matrix pins, lowering and Decompose Transform (#182)", VerifyMatrices);
            Run("strict JSON", () =>
            {
                var json = GpuCompiler.Serialize(GpuSamples.CreateEmitter());
                JsonReject(json.Replace("\"version\": 1", "\"version\": 1, \"version\": 1"), "DuplicateProperty");
                JsonReject(json.Replace("\"version\": 1", "\"version\": 1, \"Version\": 1"), "DuplicateProperty");
                JsonReject(json.Replace("\"version\": 1", "\"version\": 1, \"unknown\": 1"), "InvalidJson");
                JsonReject(json.Replace("\"stage\": \"Spawn\"", "\"stage\": 0"), "InvalidJson");
                JsonReject(json.Replace("\"capacity\": 4096", "\"capacity\": 1e400"), "NonFinite");
                JsonReject(json.Replace("\"capacity\": 4096", "\"capacity\": 1.5"), "InvalidJson");
                JsonReject("null", "JsonNull");
                JsonReject(json, null, new() { MaxJsonBytes = 100 });
                JsonReject(json, "PropertyLimit", new() { MaxPropertiesPerObject = 1 });
                JsonReject(json, "InvalidJson", new() { MaxJsonDepth = 2 });
                var obj = JsonNode.Parse(json)!.AsObject(); obj["kernels"] = null;
                JsonReject(obj.ToJsonString(), "NullCollection");
            });
            Run("graph references cycles and IDs", () =>
            {
                Reject(One(C("x", GpuType.Float, 1), C("x", GpuType.Float, 2)), "DuplicateId");
                Reject(One(new GpuNode() { Id = "a", Op = GpuOp.Add, Type = GpuType.Float, Inputs = ["missing", "missing"] }), "UndefinedNode");
                Reject(One(C("c", GpuType.Float, 1),
                    new() { Id = "a", Op = GpuOp.Add, Type = GpuType.Float, Inputs = ["b", "c"] },
                    new() { Id = "b", Op = GpuOp.Add, Type = GpuType.Float, Inputs = ["a", "c"] }), "Cycle");
                Reject(One(C("a", GpuType.Float, 1)) with { Flow = [new() { Id = "k", Kind = FlowKind.Update, Kernel = "k" }] }, "DuplicateId");
                Reject(One(new GpuNode() { Id = "cpuSignal", Op = (GpuOp)999, Type = GpuType.Float }), "UnsupportedOp");
            });
            Run("numeric type and literal validation", () =>
            {
                Reject(One(C("a", GpuType.Float, double.NaN)), "Literal");
                Reject(One(C("a", GpuType.Float, double.MaxValue)), "Literal");
                Reject(One(C("a", GpuType.Int, 1.5)), "Literal");
                Reject(One(C("a", GpuType.UInt, -1)), "Literal");
                Reject(One(C("a", GpuType.Bool, 2)), "Literal");
                Reject(One(C("a", GpuType.Float3, 1, 2)), "Components");
                Reject(One(C("a", GpuType.Quaternion, 0, 0, 0, 1)), "UnsupportedType");
                Reject(One(C("a", GpuType.Float2, 1, 2), C("b", GpuType.Float3, 1, 2, 3),
                    new() { Id = "m", Op = GpuOp.Mul, Type = GpuType.Float3, Inputs = ["a", "b"] }), "TypeMismatch");
                Reject(One(C("a", GpuType.Bool, 1),
                    new() { Id = "m", Op = GpuOp.Add, Type = GpuType.Bool, Inputs = ["a", "a"] }), "TypeMismatch");
                Reject(One(C("a", GpuType.Float, 1),
                    new() { Id = "m", Op = GpuOp.Compose, Type = GpuType.Float2, Inputs = ["a", "a", "a"] }), "TypeMismatch");
                Reject(One(new GpuNode() { Id = "a", Op = GpuOp.ReadUniform, Type = GpuType.Float, Uniform = "hostPointer" }), "TypeMismatch");
                Reject(One(C("a", GpuType.Float, 1) with { Attribute = "Position" }), "Payload");
                Reject(One(C("a", GpuType.Float2, 1, 2),
                    new() { Id = "c", Op = GpuOp.Component, Type = GpuType.Float, Inputs = ["a"], ComponentIndex = 2 }), "TypeMismatch");
                var broadcast = One(C("scalar", GpuType.Float, 2), C("vec", GpuType.Float3, 1, 2, 3),
                    new() { Id = "result", Op = GpuOp.Add, Type = GpuType.Float3, Inputs = ["scalar", "vec"] });
                Check(GpuCompiler.Validate(broadcast).Count == 0, "Float scalar broadcast allowed");
            });
            Run("writes and spawn/update lifecycle", () =>
            {
                Reject(WithWrite(One(C("a", GpuType.Float, 1)), "Unknown", "a"), "IllegalWrite");
                Reject(WithWrite(One(C("a", GpuType.Float, 1)), "Position", "a"), "TypeMismatch");
                Reject(WithWrite(One(C("a", GpuType.Float, 1)), "Age", "missing"), "UndefinedNode");
                var p = WithWrite(One(C("a", GpuType.Float, 1)), "Age", "a");
                Reject(p with { Kernels = [p.Kernels[0] with { Writes = [new("w", "Age", "a"), new("w2", "Age", "a")] }] }, "DuplicateWrite");
                // Default age and spawn semantics run in the shared interpreter (GpuParticle) and are checked on the GPU.
                Check(GpuCompiler.Compile(p).RegisterKernels.Single().Instructions.Count > 0, "Explicit Age write lowers to a packet");
            });
            Run("resources flow limits and overflow", () =>
            {
                var p = GpuSamples.CreateEmitter();
                Reject(p with { Capacity = uint.MaxValue }, "Capacity");
                Reject(p with { Capacity = 0 }, "Capacity");
                Reject(p with { Version = 2 }, "Version");
                Reject(p with { Resources = [new() { Id = "billboardTexture", Width = uint.MaxValue, Height = uint.MaxValue }] }, "ResourceSize");
                Reject(p with { Resources = [new() { Id = "billboardTexture", Width = 1, Height = 0 }] }, "ResourceSize");
                Reject(p with { Resources = [new() { Id = "billboardTexture", Kind = ResourceKind.StorageTexture2D }] }, "UnsupportedResource");
                Reject(p with { Flow = p.Flow.Select(f => f.Kind == FlowKind.RenderSprite ? f with { Resource = "missingTexture" } : f).ToList() }, "UndefinedResource");
                Reject(p with { Flow = [new() { Id = "future", Kind = FlowKind.ComputePass }] }, "UnsupportedPass");
                Reject(p with { Flow = p.Flow.AsEnumerable().Reverse().ToList() }, "FlowOrder");
                Reject(p with { Flow = [new() { Id = "bad", Kind = FlowKind.Update, Kernel = "spawn" }] }, "StageMismatch");
                Reject(p with { Flow = [new() { Id = "bad", Kind = FlowKind.Spawn, Kernel = "none" }] }, "UndefinedKernel");
                Reject(p with { Flow = [new() { Id = "f1", Kind = FlowKind.Update, Kernel = "update" }, new() { Id = "f2", Kind = FlowKind.Update, Kernel = "update" }] }, "StageLimit");
                Check(GpuCompiler.Validate(p, new() { MaxNodesPerKernel = 1 }).Any(d => d.Code == "Limit"), "Node limits");
                var nodes = p.Kernels[0].Nodes.ToList(); nodes.Add(null!);
                Reject(p with { Kernels = [p.Kernels[0] with { Nodes = nodes }] }, "Id");
            });
            Run("safe identifier and binding generation", () =>
            {
                var p = One(C("userName; #include bad", GpuType.Float, 1)) with { Id = "p\"; malicious", Kernels = [] };
                p = p with { Kernels = [new() { Id = "shader name\n", Stage = KernelStage.Update }] };
                Reject(p, "Id");
                p = One(C("userName; #include bad", GpuType.Float, 1));
                var c = GpuCompiler.Compile(p);
                Check(!c.ExportMetadataJson().Contains("userName"), "User node IDs never reach the runtime metadata");
            });
            Run("DSL AST shares IR and preserves generated expression IDs", () =>
            {
                var source = """
                    let direction = normalize(float3(1, 2, 3));
                    @Velocity = direction * 4;
                    @Position += @Velocity * dt;
                    @Position.x = @Position.x + 1;
                    @Color.rgb = float3(0.1, 0.2, 0.3);
                    @Color.a = clamp(1 - @Age / @Lifetime, 0, 1);
                    @Seed = 4294967295u;
                    @Alive = select(true, false, true);
                    """;
                var ast = GpuDsl.Parse(source);
                var kernel = GpuDsl.Lower(ast, "k", KernelStage.Update);
                Check(kernel.Nodes.All(n => n.SourceSpan is not null), "Nodes carry source spans");
                Check(kernel.Writes.Count == 5, "Sequential assignments collapse to final stores");
                var generated = GpuDsl.Emit(kernel);
                var reconstructed = GpuDsl.Compile(generated.Text, "k", KernelStage.Update, options: new()
                { NodeIdsBySpan = generated.NodeIdsBySpan, WriteIdsBySpan = generated.WriteIdsBySpan });
                Check(reconstructed.Writes.Select(w => w.Id).SequenceEqual(kernel.Writes.Select(w => w.Id)), "Write IDs preserved");
                Check(kernel.Nodes.All(n => reconstructed.Nodes.Any(r => r.Id == n.Id)), "Generated grammar preserves original expression IDs");
                var p = One() with { Kernels = [kernel] };
                var c = GpuCompiler.Compile(p);
            });
            Run("DSL rejects unsafe or unsupported constructs", () =>
            {
                foreach (var text in new[]
                {
                    "while(true) {}", "for(;;) {}", "@Position = injectedHlsl();", "@Position = float3(1,2);",
                    "@Position.w = 1;", "@Color.xx = float2(1,2);", "@Age = param(\"secret\");",
                    "@Age = 1e400;", "@Seed = -1u;", "@Alive = 1;", "let dt = 1;", "let a = 1; let a = 2;",
                    "@Age = unknown;", "@Age = 1 // missing semicolon"
                }) DslReject(text);
                // A message says what stands there and what can stand there.
                foreach (var (text, said) in new[] { ("Age = 1;", "no statement: 'Age'"), ("Age = 1;", "'let name = …;'"), ("let 3 = 1;", "here is '3'"), ("@Age 1;", "+="), ("@Age = (1;", "Expected ')'; here is ';'") })
                    try { GpuDsl.Parse(text); Check(false, $"'{text}' was read."); }
                    catch (GpuValidationException error) { Check(error.Diagnostics.Any(item => item.Message.Contains(said, StringComparison.Ordinal)), $"'{text}': {error.Message}"); }
                DslReject("@Age = " + new string('(', 70) + "1" + new string(')', 70) + ";");
                var k = GpuDsl.Compile("@Seed = 2147483647u; @Age = -1;", "k", KernelStage.Update);
                Check(k.Nodes.Any(n => n.Op == GpuOp.Constant && n.Value.Contains(-1)), "Signed literal");
                var minimal = GpuDsl.Compile("@Position = float3(1,2,3);", "k", KernelStage.Update, new() { MaxNodesPerKernel = 1 });
                Check(minimal.Nodes.Count == 1, "Literal vector respects the actual lowered node limit");
            });
            Run("DSL negation preserves shared constants and mapped duplicate reads", () =>
            {
                var k = GpuDsl.Compile("let a = 1; @Age = a; @Rotation = -a; @Lifetime = a;", "k", KernelStage.Update);
                Check(k.Writes.Where(w => w.Attribute is "Age" or "Lifetime").All(w => k.Nodes.Any(n => n.Id == w.Value && n.Op == GpuOp.Constant)), "Shared constant preserved");
                var visual = One(
                    new GpuNode { Id = "text_000000", Op = GpuOp.ReadAttribute, Type = GpuType.Float3, Attribute = "Position" },
                    new GpuNode { Id = "secondRead", Op = GpuOp.ReadAttribute, Type = GpuType.Float3, Attribute = "Position" },
                    new GpuNode { Id = "sum", Op = GpuOp.Add, Type = GpuType.Float3, Inputs = ["text_000000", "secondRead"] }).Kernels[0];
                var source = GpuDsl.Emit(visual);
                var copy = GpuDsl.Compile(source.Text, "k", KernelStage.Update, options: new() { NodeIdsBySpan = source.NodeIdsBySpan, WriteIdsBySpan = source.WriteIdsBySpan });
                Check(visual.Nodes.All(n => copy.Nodes.Any(c => c.Id == n.Id)), "Both visual read-node IDs retained");
            });
            Run("register packet exact little endian and GUID contract", () =>
            {
                var p = WithWrite(One(C("unsigned", GpuType.UInt, uint.MaxValue), C("signed", GpuType.Int, int.MinValue), C("float", GpuType.Float, 1.25)), "Seed", "unsigned");
                const string guid = "00112233-4455-6677-8899-aabbccddeeff";
                p = p with { Kernels = [p.Kernels[0] with { Id = guid }], Flow = [new() { Id = "f", Kind = FlowKind.Update, Kernel = guid }] };
                var c = GpuCompiler.Compile(p).RegisterKernels[0];
                var bytes = c.SerializeLittleEndian();
                Check(Convert.ToHexString(bytes.AsSpan(32, 16)) == "00112233445566778899AABBCCDDEEFF", "Canonical big endian GUID");
                // #225: 32-byte instructions, then the constant pool; constants are pool operands, never instructions.
                var encoded = c.Encoded;
                Check(BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(8, 4)) == 32, "Instruction bytes");
                Check(BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(12, 4)) == encoded.Instructions.Count, "Count");
                Check(BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(16, 4)) == encoded.RegisterWords, "Register words");
                Check(BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(28, 4)) == encoded.Constants.Count, "Constant words");
                Check(bytes.Length == 64 + encoded.Instructions.Count * 32 + (encoded.Constants.Count + 3) / 4 * 16, "Packet size");
                Check(BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(48, 4)) == 1, "Default age flag");
                Check(encoded.Instructions.All(words => (words[0] & 0xffff) != (uint)GpuInstructionOpcode.Constant), "No constant instructions");
                var store = encoded.Instructions[^1];
                Check((store[0] & 0xffff) == (uint)GpuInstructionOpcode.WriteAttribute && store[1] == uint.MaxValue &&
                    (store[2] & GpuEncodedKernel.ConstantBit) != 0 && (store[2] >> 24 & 15) == (uint)GpuType.UInt, "The store reads a UInt pool constant");
                var pool = 64 + encoded.Instructions.Count * 32;
                Check(BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(pool + 4 * (int)(store[2] & 0xffffff), 4)) == uint.MaxValue,
                    "Uint constant is exact");
                for (int i = 0; i < encoded.Instructions.Count; i++)
                    for (int k = 0; k < 8; k++)
                        Check(BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(64 + i * 32 + 4 * k, 4)) == encoded.Instructions[i][k], "Instruction LE");
                Check(c.Instructions[^1].Opcode == GpuInstructionOpcode.WriteAttribute, "Stores last");
                bytes[0] = 0;
                Check(c.SerializeLittleEndian()[0] == 'L', "Packet arrays are independent");
            });
            Run("all safe operations shader fixture", () => Check(GpuCompiler.Validate(AllOps()).Count == 0, "Fixture validates"));
            Run("fcurve shader emission and register bytecode lowering", () =>
            {
                var curve = new GpuCurveData
                {
                    Keys = [new(0, 0), new(0.5, 1), new(1, 0.25)]
                };
                var p = WithWrite(One(
                    new GpuNode { Id = "age", Op = GpuOp.ReadAttribute, Type = GpuType.Float, Attribute = "Age" },
                    new GpuNode { Id = "fc", Op = GpuOp.FCurve, Type = GpuType.Float, Inputs = ["age"], Curve = curve }),
                    "Rotation", "fc");
                var compiled = GpuCompiler.Compile(p);
                var rk = compiled.RegisterKernels[0];
                // #270: one CurveLut instruction; its table words sit in the constant pool at Aux.
                var lut = rk.Instructions.Single(i => i.Opcode == GpuInstructionOpcode.CurveLut);
                var table = curve.Table();
                Check(lut.Integer == (512u | 16u << 16) && lut.Aux == 0 && rk.CurveTables.Count == 1 && rk.CurveTables[0].SameAs(table),
                    "FCurve lowers to one CurveLut instruction with the default table");
                var encodedLut = rk.Encoded.Instructions.Single(i => (i[0] & 0xffff) == (uint)GpuInstructionOpcode.CurveLut);
                Check(rk.Encoded.Constants.Skip((int)encodedLut[6]).Take(table.Words.Length).SequenceEqual(table.Words),
                    "The table's words are in the constant pool at the encoded Aux");
                Check(Math.Abs(table.Lookup(0.5f) - 1f) < 1e-3f && Math.Abs(table.Lookup(2f) - 0.25f) < 1e-3f, "The table matches the curve");
                using (GpuCurveTable.UseResolution(64, 8))
                {
                    var small = GpuCompiler.Compile(p).RegisterKernels[0].Instructions.Single(i => i.Opcode == GpuInstructionOpcode.CurveLut);
                    Check(small.Integer == (64u | 8u << 16), "The effect's table resolution and precision reach GPU particles");
                }
                // #356: the number of keys has no limit, and it costs the game nothing: the table has the same size.
                var many = new GpuCurveData { Keys = [.. Enumerable.Range(0, 300).Select(k => new GpuCurveKey(k / 299d, Math.Sin(k * .05)))] };
                var manyKernel = GpuCompiler.Compile(WithWrite(One(
                    new GpuNode { Id = "age", Op = GpuOp.ReadAttribute, Type = GpuType.Float, Attribute = "Age" },
                    new GpuNode { Id = "fc", Op = GpuOp.FCurve, Type = GpuType.Float, Inputs = ["age"], Curve = many }), "Rotation", "fc")).RegisterKernels[0];
                Check(manyKernel.CurveTables[0].Words.Length == table.Words.Length && manyKernel.SerializeLittleEndian().Length == rk.SerializeLittleEndian().Length &&
                    Math.Abs(many.Table().Lookup(100 / 299f) - Math.Sin(5)) < 1e-2, "A curve of 300 keys costs the game as much as one of 3");
                Check(rk.SerializeLittleEndian().Length == 64 + rk.Encoded.Instructions.Count * 32 + (rk.Encoded.Constants.Count + 3) / 4 * 16, "Serialized packet length matches");
            });
            RunExtensionTests();
            RunFluid2DTests();
            RunResourcePlanTests();
            Run("the passes and the account of the instruction IR (#395)", IrTests.Run);
            PacketPassTests.Run();
            PackageBlockTests.Run();
            if (args.Length == 0) // --export also runs outside the repository
                Run("the reference values that the Unreal tests read are what this program writes", CheckReferenceCases);
            if (args.Length == 2 && args[0] == "--export-fluid")
            {
                ExportFluid2D(args[1]);
            }
            if (args.Length == 2 && args[0] == "--export")
            {
                Directory.CreateDirectory(args[1]);
                foreach (var (name, p) in new[] { ("sample", GpuSamples.CreateEmitter()), ("allops", AllOps()),
                    ("noise",GpuSamples.CreateNoiseProbe()),("noiseguards",GpuSamples.CreateNoiseGuardProbe()),
                    ("math",GpuSamples.CreateMathProbe()) })
                {
                    var c = GpuCompiler.Compile(p);
                    File.WriteAllText(Path.Combine(args[1], name + ".json"), c.CanonicalJson);
                    File.WriteAllText(Path.Combine(args[1], name + ".metadata.json"), c.ExportMetadataJson());
                    if (name is not ("math" or "noise" or "noiseguards")) continue;
                    foreach (var kernel in c.RegisterKernels)
                        File.WriteAllBytes(Path.Combine(args[1], $"{name}.{kernel.KernelId}.lgpk"), kernel.SerializeLittleEndian());
                    // Unreal's tests read committed copies of the packets in one file.
                    File.WriteAllText(Path.Combine(args[1], name + ".kernels.json"), JsonSerializer.Serialize(new { contentHash = c.ContentHash, kernels =
                        c.RegisterKernels.Select(kernel => new { id = kernel.KernelId, stage = kernel.Stage.ToString(), base64 = Convert.ToBase64String(kernel.SerializeLittleEndian()) }) },
                        new JsonSerializerOptions { WriteIndented = true }));
                }
                ExportReferenceCases(args[1]);
            }
            Console.WriteLine($"{passed} focused GPU tests passed; packets exported, not GPU-executed.");
            return 0;
        }
        catch (Exception e) { Console.Error.WriteLine(e); return 1; }
    }

    private static GpuProgram AllOps()
    {
        var k = GpuDsl.Compile("""
            let a = 1.5;
            let b = 2.5;
            let s = sin(a) + cos(b);
            let minimum = min(a, b);
            let maximum = max(a, b);
            let bounded = clamp(s, minimum, maximum);
            let vector = float3(bounded, a, b);
            let norm = normalize(vector);
            let magnitude = length(vector);
            let scaled = norm * a / b - norm;
            let randomValue = random(@Seed);
            @Position = select(@Alive, scaled, vector);
            @Velocity = normalize(float3(0, 0, 0));
            @Color = float4(randomValue, s, magnitude, 1);
            @Size = normalize(float2(a, b)) / float2(0, b);
            let q = normalize(float4(a, b, s, 1)) / a;
            @Rotation = q.w;
            @Age = 3 / 0;
            @Seed = min(7u, 4u) + max(2u, 5u) - 1u * 2u / 0u;
            let signed = clamp(-2147483648i, -2147483648i, 2147483647i) / -1i;
            let signedMath = min(signed, 1i) + max(signed, 2i) - 3i * 4i;
            @Alive = select(true, @Alive, false);
            """, "k", KernelStage.Update);
        return One() with { Kernels = [k] };
    }
}
