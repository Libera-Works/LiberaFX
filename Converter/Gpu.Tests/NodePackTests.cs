using LiberaFx.Converter.Gpu;

// #320 (docs/design/node-pack-contract.md): what the registry and the kernel builder refuse, with packs that are not the built-in one.
internal static partial class Program
{
    private sealed class TestPack(Action<IGpuPackRegistry> register) : IGpuNodePack
    {
        public void Register(IGpuPackRegistry registry) => register(registry);
    }

    private sealed class TestLowering(Action<GpuKernelBuilder, GpuNode> lower) : IGpuLoweringHandler
    {
        public void Lower(GpuKernelBuilder kernel, IReadOnlyList<GpuNode> nodes) { foreach (var node in nodes) lower(kernel, node); }
    }

    private sealed class TestInstruction : IGpuInstructionHandler
    {
        public GpuInstructionWords Encode(GpuNode node, GpuEncoding encoding) => default;
    }

    private sealed class TestCheckedInstruction : IGpuInstructionHandler, IGpuOperatorChecks
    {
        public GpuInstructionWords Encode(GpuNode node, GpuEncoding encoding) => default;
    }

    private static void VerifyNodePacks()
    {
        static void PackReject(string text, Action<IGpuPackRegistry> register)
        {
            try { new GpuPackTable().Add("studio.test", new TestPack(register), op => op is GpuOp.Sin or GpuOp.Cos); }
            catch (InvalidOperationException error)
            {
                Check(error.Message.Contains("studio.test", StringComparison.Ordinal) && error.Message.Contains(text, StringComparison.Ordinal), error.Message);
                return;
            }
            throw new InvalidOperationException($"The registry accepted a pack: {text}");
        }
        var nothing = new TestLowering((_, _) => { });
        PackReject("Tan, which is not its operator", registry => registry.Encode(new TestInstruction(), GpuOp.Sin, GpuOp.FTan));
        PackReject("second instruction handler for Sin", registry =>
        {
            registry.Encode(new TestInstruction(), GpuOp.Sin);
            registry.Encode(new TestInstruction(), GpuOp.Sin);
        });
        PackReject("second lowering handler for Cos", registry =>
        {
            registry.Lower(GpuLoweringStage.Early, "__a_", nothing, GpuOp.Sin, GpuOp.Cos);
            registry.Lower(GpuLoweringStage.Late, "__b_", nothing, GpuOp.Cos);
        });
        var both = new GpuPackTable();
        both.Add("studio.test", new TestPack(registry =>
        {
            registry.Lower(GpuLoweringStage.Normal, "__a_", nothing, GpuOp.Sin);
            registry.Encode(new TestCheckedInstruction(), GpuOp.Sin);
        }), Enum.IsDefined);
        Check(both.Instruction(GpuOp.Sin) is not null && both.Checks(GpuOp.Sin) is TestCheckedInstruction && both.Lowerings.Count == 1 &&
            both.Instruction(GpuOp.Cos) is null, "An operator may have one handler of each kind.");

        var kernel = new KernelGraph
        {
            Id = "k", Stage = KernelStage.Update,
            Nodes = [C("x", GpuType.Float, 1), new() { Id = "s", Op = GpuOp.Sin, Type = GpuType.Float, Inputs = ["x"] }],
            Writes = [new("w", "Age", "s")]
        };
        KernelGraph Lower(Action<GpuKernelBuilder, GpuNode> lower) =>
            GpuLowering.Run(kernel, new GpuLoweringRegistration(GpuLoweringStage.Normal, "__test_", new TestLowering(lower), [GpuOp.Sin]));
        void LowerReject(string node, string text, Action<GpuKernelBuilder, GpuNode> lower)
        {
            try { Lower(lower); }
            catch (GpuValidationException error)
            {
                var found = error.Diagnostics.Single();
                Check(found.Code == "Lowering" && found.NodeId == node && found.Message.Contains("__test_", StringComparison.Ordinal) &&
                    found.Message.Contains(text, StringComparison.Ordinal), $"{found.NodeId}: {found.Message}");
                return;
            }
            throw new InvalidOperationException($"The builder accepted a lowering that {text}.");
        }
        Check(Lower((b, node) => b.Add(GpuOp.Cos, GpuType.Float, [node.Inputs[0]], node.Id)).Nodes.Select(node => (node.Id, node.Op))
            .SequenceEqual([("x", GpuOp.Constant), ("s", GpuOp.Cos)]), "A node takes over the replaced node's id.");
        Check(Lower((b, node) => b.Replace(node.Id, b.Float(GpuOp.Cos, node.Inputs[0]))).Writes.Single().Value == "__test_0",
            "Readers follow a node that stands for the replaced one.");
        LowerReject("s", "leaves it without a replacement", (b, node) => b.Float(GpuOp.Cos, node.Inputs[0]));
        LowerReject("s", "leaves it without a replacement", (b, node) => b.Replace(node.Id, "nowhere"));
        LowerReject("s", "wires an input to 'nowhere'", (b, node) => b.Add(GpuOp.Cos, GpuType.Float, ["nowhere"], node.Id));
        LowerReject("x", "adds a second node with this id", (b, node) => b.Add(GpuOp.Cos, GpuType.Float, [node.Inputs[0]], "x"));
    }
}
