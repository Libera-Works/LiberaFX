using System.Text.Json;
using LiberaFx.Converter.Gpu;

// #325 (docs/design/node-pack-contract.md, section 9): the DLL of a pack. The one built from Gpu.Tests.Pack counts how often its code starts.
internal static partial class Program
{
    private static void VerifyNodePackDlls()
    {
        const string runs = "liberafx.test.pack.runs", mistake = "liberafx.test.pack.mistake";
        static int Runs() => AppContext.GetData(runs) as int? ?? 0;
        var built = Path.Combine(AppContext.BaseDirectory, "TestPack", "StudioTestNodes.dll");
        var root = Path.Combine(AppContext.BaseDirectory, "node-dlls-" + Guid.NewGuid().ToString("N"));
        object[] operators =
        [
            new { id = "Ripple", typePolicy = "FloatBroadcast", handler = true, inputs = new object[] { new { id = "x", type = "Float" }, new { id = "waves", type = "Float", @default = 3 } } },
            new { id = "RippleSoft", typePolicy = "FloatBroadcast", handler = true, inputs = new object[] { new { id = "x", type = "Float" }, new { id = "waves", type = "Float", @default = 2 } } },
            new { id = "Last", typePolicy = "FloatUnary", handler = true, inputs = new object[] { new { id = "x", type = "Float" } } },
            new { id = "Half", typePolicy = "FloatUnary", graph = "x * 0.5", inputs = new object[] { new { id = "x", type = "Float" } } }
        ];
        // Each case has a pack of its own, because a process runs one content of a pack's DLL.
        NodePackFile Pack(string area, object[]? own = null, object? assembly = null, bool copy = true)
        {
            var folder = Directory.CreateDirectory(Path.Combine(root, area, "pack")).FullName;
            if (copy) File.Copy(built, Path.Combine(folder, "StudioTestNodes.dll"), true);
            var file = Path.Combine(folder, NodePackFile.FileName);
            File.WriteAllText(file, JsonSerializer.Serialize(new { schemaVersion = 1, id = "studio.nodes." + area, version = "1.0", assembly = assembly ?? "StudioTestNodes.dll", operators = own ?? operators }));
            return NodePackFile.Read(file, "studio");
        }
        void Use(NodePackFile pack, string? hash) =>
            ProjectNodePacks.Use([Path.Combine(root, pack.Id.Split('.')[^1])], "studio", null, hash is null ? null : new HashSet<(string, string)> { (pack.Id, hash) });
        static GpuOp Own(NodePackFile pack, string name) { Check(GpuOperatorNames.TryRead($"{pack.Id}/{name}", out var op, out var problem), problem); return op; }
        static GpuNode N(string id, GpuOp op, params string[] inputs) => new() { Id = id, Op = op, Type = GpuType.Float, Inputs = [.. inputs] };
        static GpuProgram Effect(NodePackFile pack) => WithWrite(One(C("x", GpuType.Float, 0.25), N("ripple", Own(pack, "Ripple"), "x", "")), "Rotation", "ripple");
        static string Problem(GpuProgram program)
        {
            try { GpuCompiler.Compile(program); return ""; }
            catch (GpuValidationException error) { return $"{error.Diagnostics[0].Code} {error.Diagnostics[0].NodeId}: {error.Diagnostics[0].Message}"; }
        }
        void Refused(Func<NodePackFile> read, params string[] expected)
        {
            try { read(); }
            catch (InvalidDataException error)
            {
                foreach (var part in expected) Check(error.Message.Contains(part, StringComparison.Ordinal), $"'{part}' is not in: {error.Message}");
                return;
            }
            throw new InvalidOperationException($"A pack was read that must say: {string.Join(" / ", expected)}");
        }
        try
        {
            // Without trust: everything can be read, listed and asked about, and no code has run.
            var pack = Pack("main");
            var dll = pack.Assembly!;
            var effect = Effect(pack);
            var formula = WithWrite(One(C("x", GpuType.Float, 0.25), N("half", Own(pack, "Half"), "x")), "Rotation", "half");
            foreach (var hash in new[] { null, new string('0', 64), dll.Hash.ToUpperInvariant(), "" })
            {
                Use(pack, hash);
                Check(!ProjectNodePacks.IsTrusted(pack) && ProjectNodePacks.Usable.Single().Id == "Half" && ProjectNodePacks.DllError(pack.Id) is null, "Only the formula is offered");
                Check(Problem(effect) is var text && text.StartsWith("MissingOperator ripple") && text.Contains("not trusted") && text.EndsWith($"--trust-pack {pack.Id}={dll.Hash}"), "Says how to allow it: " + text);
                Check(Problem(formula) == "", "The formula of the pack needs no trust: " + Problem(formula));
            }
            // Trust in another pack of the same content is not trust in this one.
            ProjectNodePacks.Use([Path.Combine(root, "main")], "studio", null, new HashSet<(string, string)> { ("studio.nodes.other", dll.Hash) });
            Check(!ProjectNodePacks.IsTrusted(pack) && Problem(effect).Contains("not trusted"), "Trust is for one pack");
            // The project's shader is made from the text files alone (command "shaders"): it needs no permission and runs nothing.
            var shaders = Directory.CreateDirectory(Path.Combine(root, "mixed", "pack", "shaders")).FullName;
            File.WriteAllText(Path.Combine(shaders, "wobble.lsl"), "float StudioWobble(float x)\n{\n    return x * 2.0;\n}\n");
            var mixed = Pack("mixed", [.. operators, new { id = "Wobble", typePolicy = "FloatUnary", lsl = "StudioWobble", inputs = new object[] { new { id = "x", type = "Float" } } }]);
            Use(mixed, null);
            Check(ProjectNodePacks.Interpreter().Single().Operators.Single().Operator.Id == "Wobble", "The shader operator of a pack with a DLL that may not run");
            var wobble = Problem(WithWrite(One(C("x", GpuType.Float, 0.25), N("wobble", Own(mixed, "Wobble"), "x")), "Rotation", "wobble"));
            Check(wobble == "", "An effect with that operator is converted: " + wobble);
            // Trusted but switched off: not run either.
            ProjectNodePacks.Use([Path.Combine(root, "main")], "studio", [pack.Id], new HashSet<(string, string)> { (pack.Id, dll.Hash) });
            Check(Problem(effect).Contains("switched off") && ProjectNodePacks.DllError(pack.Id) is null, "Switched off: " + Problem(effect));
            Check(Runs() == 0, $"No code of the DLL has run without permission, not {Runs()} times");

            // Trusted: it runs once, and gives the nodes one would wire by hand.
            Check(ProjectNodePacks.Use([Path.Combine(root, "main")], "studio", null, new HashSet<(string, string)> { (pack.Id, dll.Hash) }), "Permission is a change: what was made before is old");
            Check(Runs() == 0, "Nothing runs before an operator is asked about");
            Check(Problem(effect) == "", Problem(effect));
            Check(Runs() == 1 && ProjectNodePacks.Usable.Count() == 4, "The code runs once");
            static string Operators(GpuProgram program) => string.Join(",", GpuCompiler.Lower(program).Kernels[0].Nodes.Select(node => $"{node.Op}:{node.Type}:{node.Attribute}{string.Join("/", node.Value)}").Order(StringComparer.Ordinal));
            var hand = WithWrite(One(C("x", GpuType.Float, 0.25), C("n", GpuType.Float, 3), new GpuNode { Id = "age", Op = GpuOp.ReadAttribute, Type = GpuType.Float, Attribute = "Age" }, N("m0", GpuOp.Mul, "x", "age"), C("c0", GpuType.Float, 0), N("a0", GpuOp.Add, "c0", "m0"),
                C("c1", GpuType.Float, 2), N("m1", GpuOp.Mul, "x", "c1"), N("s1", GpuOp.Sin, "m1"), N("a1", GpuOp.Add, "a0", "s1"),
                C("c2", GpuType.Float, 4), N("m2", GpuOp.Mul, "x", "c2"), N("s2", GpuOp.Sin, "m2"), N("a2", GpuOp.Add, "a1", "s2")), "Rotation", "a2");
            Check(Operators(effect) == Operators(hand), $"The same nodes as by hand: {Operators(effect)} / {Operators(hand)}");
            Check(GpuCompiler.Compile(effect).RegisterKernels.Single().SerializeLittleEndian().SequenceEqual(GpuCompiler.Compile(effect).RegisterKernels.Single().SerializeLittleEndian()), "The same instructions each time");
            // The editor also lowers a program that is not checked yet: a fault in it is the validator's to name.
            var twice = effect with { Kernels = [.. effect.Kernels, effect.Kernels[0]] };
            Check(GpuCompiler.Lower(twice).Kernels.Count == effect.Kernels.Count + 1 && Problem(twice).StartsWith("DuplicateId"), "Two kernels with one id: " + Problem(twice));
            // A GPU Render Graph has the same step (#328).
            var drawn = GpuRenderKernel.Compile(new KernelGraph { Id = "render", Stage = KernelStage.Render, Writes = [new("w", "output:0", "ripple")],
                Nodes = [C("x", GpuType.Float, 0.25), N("ripple", Own(pack, "Ripple"), "x", "")] }, GpuParticleRecord.Fixed);
            Check(drawn.Instructions.Count > 6, "The nodes of the DLL are in a Render Graph");
            // Two operators in one call share the attribute; one uses a formula of the pack; one gives another replaced node as it is.
            var chain = WithWrite(One(C("x", GpuType.Float, 0.25), N("a", Own(pack, "Ripple"), "x", ""), N("b", Own(pack, "RippleSoft"), "a", ""), N("c", Own(pack, "Last"), "b"), N("d", Own(pack, "Last"), "c")), "Rotation", "d");
            var nodes = GpuCompiler.Lower(chain).Kernels[0].Nodes;
            Check(Problem(chain) == "" && nodes.Count(node => node.Op == GpuOp.ReadAttribute) == 1 && nodes.All(node => Enum.IsDefined(node.Op)), "All operators are replaced: " + Problem(chain));
            Check(nodes.Any(node => node.Op == GpuOp.Constant && node.Value.SequenceEqual([0.5])), "The formula that the handler used is there");

            // The handler's own message, on the artist's node; and the mistakes of a handler, which name the pack's operator.
            var nine = WithWrite(One(C("x", GpuType.Float, 0.25), C("nine", GpuType.Float, 9), N("ripple", Own(pack, "Ripple"), "x", "nine")), "Rotation", "ripple");
            Check(Problem(nine) == $"NodePack ripple: {pack.Id}/Ripple: Waves must be a number from 1 to 8.", Problem(nine));
            foreach (var (wrong, expected) in new[] { ("nothing", "does not replace the node"), ("type", "gives Float2, but the node is Float"), ("operator", "ArgumentException: 'libera.nodes.gpu/ReadAttribute' is not an operator"), ("itself", "by itself") })
            {
                AppContext.SetData(mistake, wrong);
                Check(Problem(effect) is var text && text.StartsWith($"NodePack ripple: {pack.Id}/Ripple: ") && text.Contains(expected), $"{wrong}: {text}");
            }
            AppContext.SetData(mistake, null);
            Check(Problem(effect) == "", "The pack works again");

            // Another JSON with the same DLL: no new permission, and the code is not loaded again, but the operators are the new ones.
            pack = Pack("main", [.. operators[..3], new { id = "Half", typePolicy = "FloatUnary", graph = "x * 0.75", inputs = new object[] { new { id = "x", type = "Float" } } }], copy: false);
            Use(pack, dll.Hash);
            Check(Problem(chain) == "" && Runs() == 1 && GpuCompiler.Lower(chain).Kernels[0].Nodes.Any(node => node.Op == GpuOp.Constant && node.Value.SequenceEqual([0.75])), "The changed formula is used by the handler: " + Problem(chain));
            pack = Pack("main", [.. operators, new { id = "More", typePolicy = "FloatUnary", handler = true, inputs = new object[] { new { id = "x", type = "Float" } } }], copy: false);
            Use(pack, dll.Hash);
            Check(Problem(effect).Contains("no handler for More"), "An operator the DLL does not know: " + Problem(effect));
            pack = Pack("main", copy: false);
            Use(pack, dll.Hash);
            Check(Problem(effect) == "", "Works again: " + Problem(effect));

            // The file changes: the permission is gone, and after a new one this process still does not run a second content.
            File.AppendAllText(dll.Path, " ");
            Use(pack, dll.Hash);
            var changed = ProjectNodePacks.Found.Single().Pack!;
            Check(changed.Assembly!.Hash != dll.Hash && changed.ContentHash != pack.ContentHash && !ProjectNodePacks.IsTrusted(changed) && Problem(effect).Contains("not trusted"), "Another content is not trusted: " + Problem(effect));
            Use(pack, changed.Assembly.Hash);
            Check(Problem(effect).Contains("Start the program again") && Runs() == 1, "Needs a restart: " + Problem(effect));
            // Exchanged between the look at the file and the moment it is run: the bytes that run are the ones that are checked.
            var late = Pack("late");
            Use(late, late.Assembly!.Hash);
            Check(ProjectNodePacks.IsTrusted(late), "Allowed");
            File.AppendAllText(late.Assembly.Path, " ");
            Check(Problem(Effect(late)).Contains("has just changed") && Runs() == 1, "Not run: " + Problem(Effect(late)));

            // A DLL that cannot start is an error of its pack, not of the program.
            foreach (var (wrong, expected) in new[] { ("register", "the licence server does not answer"), ("foreign", "registers 'Other'"), ("missing", "no handler for Last") })
            {
                var broken = Pack(wrong);
                AppContext.SetData(mistake, wrong);
                Use(broken, broken.Assembly!.Hash);
                Check(Problem(Effect(broken)) is var text && text.StartsWith("MissingOperator") && text.Contains("cannot be used") && text.Contains(expected) && ProjectNodePacks.DllError(broken.Id)!.Contains(expected), $"{wrong}: {text}");
                AppContext.SetData(mistake, null);
            }

            // Refused when the pack is read: nobody is asked to trust these.
            var before = Runs();
            foreach (var name in new[] { "../StudioTestNodes.dll", "C:\\StudioTestNodes.dll", "sub/a.dll", "StudioTestNodes.exe" }) Refused(() => Pack("bad", assembly: name), "must be the name of a .dll file");
            Refused(() => Pack("bad", assembly: "None.dll"), "'None.dll' is not in the pack's folder");
            Refused(() => { Pack("text"); File.WriteAllText(Path.Combine(root, "text", "pack", "StudioTestNodes.dll"), "MZ no"); return Pack("text", copy: false); }, "not a .NET assembly");
            Refused(() => { Pack("own"); File.Copy(typeof(LiberaFx.Nodes.GpuType).Assembly.Location, Path.Combine(root, "own", "pack", "Own.dll")); return Pack("own", assembly: "Own.dll"); }, "it does not use LiberaFx.Nodes.Abstractions");
            Refused(() => { Pack("own"); File.Copy(typeof(Program).Assembly.Location, Path.Combine(root, "own", "pack", "Tests.dll")); return Pack("own", assembly: "Tests.dll"); }, "it uses 'LiberaFx.Converter.Gpu'", "LiberaFx.Nodes.Abstractions only");
            Refused(() => Pack("bad", [operators[3]]), "no operator has \"handler\"");
            Refused(() => Pack("bad", [new { id = "Ripple", typePolicy = "FloatUnary", handler = true, graph = "x", inputs = new[] { new { id = "x", type = "Float" } } }]), "\"graph\" and \"handler\"");
            Refused(() => Pack("bad", [new { id = "Ripple", typePolicy = "FloatUnary", handler = true, cpu = "graph", renderNodes = new[] { "Studio.Ripple" }, inputs = new[] { new { id = "x", type = "Float" } } }]),
                "is made by the pack's DLL", "Write its C++ version");
            Refused(() => Pack("bad", [new { id = "Ripple", typePolicy = "FloatUnary", handler = "Ripple", inputs = new[] { new { id = "x", type = "Float" } } }]), "can only be true");
            Refused(() => Pack("bad", [new { id = "Ripple", typePolicy = "Cross", handler = true, inputs = new[] { new { id = "a", type = "Float" }, new { id = "b", type = "Float" } } }]), "do not fit \"typePolicy\" Cross");
            Refused(() => Pack("bad", [.. operators, new { id = "Uses", typePolicy = "FloatUnary", graph = "Last(x)", inputs = new[] { new { id = "x", type = "Float" } } }]), "made by the pack's DLL; a formula cannot call it");
            Refused(() =>
            {
                Pack("bad");
                var file = Path.Combine(root, "bad", "pack", NodePackFile.FileName);
                File.WriteAllText(file, File.ReadAllText(file).Replace("\"assembly\":\"StudioTestNodes.dll\",", ""));
                return NodePackFile.Read(file, "studio");
            }, "needs the pack's \"assembly\"");
            Check(Runs() == before, "Reading a pack runs nothing");
            // Both assemblies have the enum: a type that is added to one must not be forgotten.
            Check(Enum.GetNames<GpuType>().Except(["Quaternion", "Matrix"]).Order().SequenceEqual(Enum.GetNames<LiberaFx.Nodes.GpuType>().Order()) &&
                Enum.GetNames<KernelStage>().SequenceEqual(Enum.GetNames<LiberaFx.Nodes.GpuKernelStage>()), "The contract has the converter's types");
        }
        finally
        {
            AppContext.SetData(mistake, null);
            ProjectNodePacks.Use([], null);
            Directory.Delete(root, true);
        }
    }
}
