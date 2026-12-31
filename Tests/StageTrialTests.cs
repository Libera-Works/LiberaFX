using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

/// <summary>#562, trial of step d: --stage-trial [part of a file name]. The stages of every CPU Particle of the tracked projects as kernels.</summary>
internal static class StageTrialTests
{
    private const double Frame = 1 / 60d;
    private const int Frames = 90, Followed = 12;
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostCreate(byte[] bytes, ulong size, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostAdvance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostRelease(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] system, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ParticleAt(ulong host, byte[] system, uint index, byte[] particle);
    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern int libera_gpu_pure_operation(uint[] instruction, uint[] operands, uint[]? curves, uint curveWords, [Out] uint[] result);

    private static string? s_fixtures;
    private static int s_written;

    /// <summary>--stage-trial-fixtures directory: a pair of packages for each particle of a sample, for stage_trial_smoke.gd.</summary>
    public static void WriteFixtures(string directory, string? only)
    {
        Directory.CreateDirectory(directory);
        s_fixtures = directory;
        Run(only);
    }

    public static void Run(string? only)
    {
        var library = NativeLibrary.Load("liberafx_native", typeof(StageTrialTests).Assembly, null);
        var root = GodotPackagePreviewTests.FindRepositoryRoot();
        var files = new[] { "Editor/Assets/Samples", "Tests/PastAssets", "Samples", "Plugins/Godot/Tests", "Tools/FinishedGame" }
            .SelectMany(folder => Directory.EnumerateFiles(Path.Combine(root, folder), "*.lfxproj", SearchOption.AllDirectories)).Order(StringComparer.Ordinal);
        foreach (var file in files)
        {
            var name = Path.GetRelativePath(root, file).Replace('\\', '/');
            if (only is not null && !name.Contains(only, StringComparison.OrdinalIgnoreCase)) continue;
            GraphSnapshot graph;
            try { using var stream = File.OpenRead(file); graph = Task.Run(() => ProjectDocumentReader.LoadAsync(stream)).GetAwaiter().GetResult().Graph; }
            catch (Exception error) { Console.WriteLine($"FILE\t{name}\t{Short(error)}"); continue; }
            var layers = GraphLayers.Containers(graph).ToArray();
            foreach (var (particle, owner) in Particles(graph, "")) Console.WriteLine($"{Look(library, particle, layers)}\t{name}\t{owner}{particle.Name}");
        }
    }

    private static IEnumerable<(GraphNodeSnapshot, string)> Particles(GraphSnapshot graph, string owner)
    {
        foreach (var node in graph.Nodes)
            if (CpuParticleSchema.IsContainer(node.Kind)) yield return (node, owner);
            else if (node.ChildGraph is { } child) foreach (var item in Particles(child, owner + node.Name + "/")) yield return item;
    }

    private static string Short(Exception error) => (error is GpuValidationException check ? string.Join("; ", check.Diagnostics.Take(2).Select(item => item.Code + ": " + item.Message)) : $"{error.GetType().Name}: {error.Message}")
        .ReplaceLineEndings(" ").Replace('\t', ' ');

    private static string Look(IntPtr library, GraphNodeSnapshot particle, GraphNodeSnapshot[] layers)
    {
        var flags = new SortedSet<string>(StringComparer.Ordinal);
        GraphSnapshot Bare(GraphSnapshot graph)
        {
            var gone = new HashSet<Guid>();
            var nodes = new List<GraphNodeSnapshot>();
            foreach (var node in graph.Nodes)
            {
                if (!CpuParticleSchema.IsBoundary(node.Kind)) { nodes.Add(node.ChildGraph is { } child ? node with { ChildGraph = Bare(child) } : node); continue; }
                var input = CpuParticleSchema.IsInput(node.Kind);
                if (node.PortCategory == GraphPortCategory.Signal) flags.Add("SIGNAL");
                else flags.Add(input ? "input" : "output");
                if (input && node.PortCategory != GraphPortCategory.Signal) nodes.Add(node with { Kind = new(node.PortType), ChildGraph = null });
                else gone.Add(node.Id);
            }
            return graph with { Nodes = nodes.ToArray(), Connections = graph.Connections.Where(edge => !gone.Contains(edge.SourceNodeId) && !gone.Contains(edge.TargetNodeId))
                .Select(edge => graph.Nodes.Any(node => node.Id == edge.SourceNodeId && CpuParticleSchema.IsBoundary(node.Kind)) ? edge with { SourcePortId = null } : edge).ToArray() };
        }
        particle = particle with { ChildGraph = Bare(particle.ChildGraph!) };
        string Line(string verdict, string text) => $"{verdict}\t{string.Join(",", flags)}\t{text}";
        if (flags.Contains("SIGNAL")) return Line("SIGNALS", "");
        // The renderers draw; they change no particle.
        particle = particle with { ChildGraph = particle.ChildGraph! with { Nodes = particle.ChildGraph.Nodes.Where(node => node.Kind.Value.Contains("Spawn", StringComparison.Ordinal) || node.Kind.Value.Contains("Update", StringComparison.Ordinal) || node.Kind.Value.Contains("Emission", StringComparison.Ordinal) || node.Kind.Value.Contains("Constraint", StringComparison.Ordinal) || node.Kind.Value.Contains("Connect", StringComparison.Ordinal)).ToArray(), Connections = [] } };
        var document = new GraphSnapshot([particle, .. layers], []);
        GpuProgram program;
        uint seed;
        try
        {
            var prepared = GpuKernelGroups.PrepareStages(document);
            var ready = prepared.Nodes.Single(node => node.Id == particle.Id);
            seed = (uint)CpuParticleCompilation.Parameter(ready, "seed").GetDouble();
            var capacity = CpuParticleCompilation.Parameter(ready, "capacity").GetUInt32();
            program = GpuKernelGroups.LowerStages(ready, seed, capacity);
            _ = GpuCompiler.Compile(program);
        }
        catch (Exception error) when (error is not OutOfMemoryException) { return Line("REFUSED", Short(error)); }
        var lowered = GpuCompiler.Lower(program);
        var external = lowered.Kernels.SelectMany(kernel => kernel.Nodes).Select(node => node.Op).Where(op => op is GpuOp.WorldField or GpuOp.PointSetSample or GpuOp.PointSetRead or GpuOp.PointSetCount or GpuOp.SceneDepth or GpuOp.SceneCollide or GpuOp.ReadAttributeById)
            .Distinct().Order().ToArray();
        if (s_fixtures is not null) { try { Pair(document, particle, program); } catch (Exception error) when (error is not OutOfMemoryException) { return Line("NO PAIR", Short(error)); } return Line("PAIR", (s_written - 1).ToString("D3")); }
        if (external.Length > 0) return Line("CONVERTS", "not compared: reads " + string.Join(" ", external));
        if (particle.ChildGraph!.Nodes.Any(node => node.Kind.Value.Contains("Constraint", StringComparison.Ordinal) || node.Kind.Value.Contains("Connect", StringComparison.Ordinal) && node.ChildGraph?.Nodes.Count > 0)) return Line("CONVERTS", "not compared: Constraints run in the engine");
        try { return Line("COMPARED", Compare(library, document, particle.Id, lowered, seed)); }
        catch (Exception error) when (error is not OutOfMemoryException) { return Line("CONVERTS", "not compared: " + Short(error)); }
    }

    private static void Pair(GraphSnapshot document, GraphNodeSnapshot particle, GpuProgram program)
    {
        var workspace = new ViewModels.Graph.GraphWorkspaceViewModel(new Models.Commands.UndoRedoManager());
        var id = GpuParticleEditorService.Create(workspace).Id;
        var card = workspace.CreateSnapshot().Nodes.Single(node => node.Id == id);
        static bool Shared(GraphNodeSnapshot node) => new[] { "Emission", "Constraint", "Connect" }.Any(part => node.Kind.Value.Contains(part, StringComparison.Ordinal));
        var emission = particle.ChildGraph!.Nodes.Where(node => Shared(node)).ToArray();
        var child = card.ChildGraph! with { Nodes = [.. card.ChildGraph.Nodes.Where(node => !Shared(node)), .. emission] };
        var state = GpuParticleEditorService.ReadState(card);
        state = GpuParticleEditorService.WithEmissionDefaults(state with { Program = program with { Id = state.Program.Id, Flow = [.. program.Flow.Select((step, index) => index == 2 ? state.Program.Flow.Single(item => item.Kind == FlowKind.RenderSprite) : step)] } }, child);
        card = GpuParticleEditorService.WithState(card, state) with { ChildGraph = child, Name = particle.Name };
        var gpu = document with { Nodes = [.. document.Nodes.Select(node => node.Id == particle.Id ? card : node)] };
        byte[] Package(GraphSnapshot graph) => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        var (one, two) = (Package(document), Package(gpu));
        var name = Path.Combine(s_fixtures!, $"{s_written++:D3}");
        File.WriteAllBytes(name + "-cpu.lfxp", one);
        File.WriteAllBytes(name + "-gpu.lfxp", two);
        File.WriteAllText(name + ".txt", particle.Id.ToString("D"));
    }

    private static string Compare(IntPtr library, GraphSnapshot document, Guid id, GpuProgram program, uint seed)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(document));
        var system = id.ToByteArray(true);
        var (advance, at, count) = (Export<HostAdvance>("libera_spawnable_host_advance"), Export<ParticleAt>("libera_spawnable_host_cpu_particle_at"), Export<Count>("libera_spawnable_host_cpu_particle_count"));
        var made = Export<HostCreate>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 << 20, 4096, 10000, out var host);
        if (made != 0) throw new InvalidOperationException($"host {made}");
        try
        {
            var followed = new Dictionary<ulong, Twin>();
            var seen = new HashSet<ulong>();
            var worst = new double[4];
            int values = 0, lives = 0, first = -1;
            var firstText = "";
            var buffer = new byte[48];
            for (var frame = 0; frame <= Frames; frame++)
            {
                var result = advance(host, frame * Frame, frame == 0 ? 0 : Frame);
                if (result != 0) throw new InvalidOperationException($"step {frame} gave {result}");
                if (count(host, system, out var many) != 0) throw new InvalidOperationException("no count");
                var now = new Dictionary<ulong, float[]>();
                for (var index = 0u; index < many; index++)
                {
                    if (at(host, system, index, buffer) != 0) break;
                    now[BitConverter.ToUInt64(buffer)] = Enumerable.Range(0, 9).Select(lane => BitConverter.ToSingle(buffer, 8 + lane * 4)).ToArray();
                }
                foreach (var twin in followed.Values) twin.Update(frame * Frame, Frame);
                var born = now.Keys.Where(seen.Add).Order().ToArray();
                foreach (var one in born.Where((_, index) => followed.Count < Followed || index == born.Length - 1 && followed.Count < Followed * 3))
                    followed[one] = new(program, seed, one, one - born[0], frame * Frame);
                foreach (var (one, twin) in followed)
                {
                    var lives2 = now.TryGetValue(one, out var cpu);
                    if (lives2 != twin.Alive)
                    {
                        if (twin.Apart++ == 0) continue; // one step apart: the last bit of an Age
                        lives++;
                        if (first < 0) { first = frame; firstText = $"particle {one} {(lives2 ? "lives" : "is dead")} on the CPU only"; }
                        twin.Alive = false;
                        continue;
                    }
                    if (!lives2) continue;
                    var gpu = twin.Look();
                    for (var lane = 0; lane < 9; lane++)
                    {
                        var kind = lane < 3 ? 0 : lane < 7 ? 1 : 2;
                        double difference = Math.Abs(cpu![lane] - gpu[lane]), scale = Math.Max(1, Math.Abs(cpu[lane]));
                        if (!double.IsFinite(difference)) difference = 1e9;
                        worst[kind] = Math.Max(worst[kind], difference / scale);
                        if (difference / scale > 1e-3 && first < 0) { first = frame; firstText = $"particle {one} lane {lane}: CPU {cpu[lane]}, GPU {gpu[lane]}"; }
                    }
                    values++;
                }
            }
            if (values == 0) return "no particle";
            var same = lives == 0 && worst.Max() <= 1e-3;
            return $"{(same ? "same" : "DIFFERS")}: {followed.Count} particles, {values} looks, position {worst[0]:0.0e0}, color {worst[1]:0.0e0}, size {worst[2]:0.0e0}{(lives > 0 ? $", {lives} lives" : "")}{(first >= 0 ? $"; first at step {first}: {firstText}" : "")}";
        }
        finally { Export<HostRelease>("libera_spawnable_host_release")(host); }
    }

    /// <summary>One GPU particle: its kernels run with the GPU interpreter's own operations.</summary>
    internal sealed class Twin
    {
        private readonly GpuProgram _program;
        private readonly Dictionary<string, uint[]> _state = new(StringComparer.Ordinal);
        private readonly ulong _id;
        public bool Alive = true;
        /// <summary>Where the emitter stands, and whether what is outside the particle gives made-up numbers in place of an error.</summary>
        private readonly double[] _emitter;
        private readonly bool _pretend;
        public Dictionary<string, uint[]> State => _state;
        public int Apart;

        public Twin(GpuProgram program, uint seed, ulong id, ulong index, double time, double[]? emitter = null, bool pretend = false)
        {
            (_emitter, _pretend) = (emitter ?? [0, 0, 0], pretend);
            (_program, _id) = (program, id);
            foreach (var attribute in program.Attributes) _state[attribute.Id] = new uint[4];
            void Set(string name, params float[] value) => _state[name] = Four(value.Select(BitConverter.SingleToUInt32Bits));
            Set("Lifetime", 2); Set("Color", 1, 1, 1, 1); Set("Size", 1, 1);
            foreach (var name in new[] { "Position", "Velocity", "Age", "Rotation" }) Set(name);
            _state["Seed"] = [CoreValues.ParticleSeed(CoreValues.InstanceSystemSeed(seed, 0), id), 0, 0, 0];
            Step("spawn", time, 0, index);
            Update(time, 0); // in the same step, with a step of 0
        }

        public void Update(double time, double delta)
        {
            if (!Alive) return;
            if (!(F("Lifetime") > 0)) { Alive = false; return; }
            if (_program.Kernels[1].Writes.All(write => write.Attribute != "Age")) _state["Age"] = Four([Bits(F("Age") + (float)delta)]);
            if (F("Age") >= F("Lifetime")) { Alive = false; return; }
            Step("update", time, delta, null);
            if (!(F("Lifetime") > 0) || F("Age") >= F("Lifetime")) Alive = false;
        }

        public float[] Look() => [.. Lanes("Position", 3), .. Lanes("Color", 4), .. Lanes("Size", 2)];
        private float F(string name) => BitConverter.UInt32BitsToSingle(_state[name][0]);
        private IEnumerable<float> Lanes(string name, int count) => _state[name].Take(count).Select(BitConverter.UInt32BitsToSingle);
        private static uint Bits(double value) => BitConverter.SingleToUInt32Bits((float)value);
        private static uint[] Four(IEnumerable<uint> words) => [.. words.Concat(new uint[4]).Take(4)];

        private void Step(string id, double time, double delta, ulong? spawnIndex)
        {
            var kernel = _program.Kernels.Single(item => item.Id == id);
            var nodes = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
            var values = new Dictionary<string, (uint Type, uint[] Words)>(StringComparer.Ordinal);
            float[] Uniform(string name) => name switch
            {
                "deltaTime" => [(float)delta], "time" => [(float)time], "birthNumber" => [_id], "particleId" => [_id - 1], "spawnIndex" => [spawnIndex is { } index ? index : -1],
                // An engine gives no emitter position; the matrix of the emitter turns and moves.
                "emitterPosition" when _pretend => [0, 0, 0], "emitterRow0" when _pretend => [0, -1, 0, (float)_emitter[0]], "emitterRow1" when _pretend => [1, 0, 0, (float)_emitter[1]],
                "emitterRow0" => [1, 0, 0, (float)_emitter[0]], "emitterRow1" => [0, 1, 0, (float)_emitter[1]], "emitterRow2" => [0, 0, 1, (float)_emitter[2]],
                "emitterDeltaRow0" => [1, 0, 0, 0], "emitterDeltaRow1" => [0, 1, 0, 0], "emitterDeltaRow2" => [0, 0, 1, 0], "emitterRow3" or "emitterDeltaRow3" => [0, 0, 0, 1],
                "emitterPosition" => [.. _emitter.Select(value => (float)value)], "emitterDeltaPosition" => [0, 0, 0], "qualityTier" => [2],
                "isFinishing" or "timeSinceFinish" or "finishProgress" => [0],
                // The same number everywhere: a card may read a value of the jump in another row than its kernel did.
                _ when _pretend && ParticleAbi.IsDiscontinuityUniform(name) => [1, 1, 1, 1], _ => throw new InvalidDataException($"uniform {name}")
            };
            (uint Type, uint[] Words) Value(string key)
            {
                if (values.TryGetValue(key, out var known)) return known;
                var node = nodes[key];
                var type = node.Type switch { GpuType.Float => 0u, GpuType.Int => 1u, GpuType.UInt => 2u, GpuType.Bool => 3u, _ => (uint)ParticleAbi.FloatComponentCount(node.Type) + 2 };
                var inputs = node.Inputs.Select(Value).ToArray();
                uint[] words;
                switch (node.Op)
                {
                    case GpuOp.Constant:
                        var width = ParticleAbi.FloatComponentCount(node.Type);
                        words = Four(Enumerable.Range(0, width).Select(lane => node.Value[node.Value.Count == width ? lane : 0]).Select(number => type is 1 or 2 ? (uint)(long)number : type == 3 ? number != 0 ? 1u : 0u : Bits(number)));
                        break;
                    case GpuOp.ReadAttribute: words = _state.TryGetValue(node.Attribute!, out var state) ? state : new uint[4]; break;
                    case GpuOp.ReadUniform when node.Uniform == GpuBirthNumber.WholeUniform: words = Four([(uint)_id]); break;
                    case GpuOp.ReadUniform: words = Four(Uniform(node.Uniform!).Select(BitConverter.SingleToUInt32Bits)); break;
                    case GpuOp.Random: words = Four([Bits(CoreValues.RandomUnit(inputs[0].Words[0], inputs.Length > 1 ? inputs[1].Words[0] : 0, inputs.Length > 2 ? inputs[2].Words[0] : 0))]); break;
                    case GpuOp.WorldField or GpuOp.PointSetSample or GpuOp.PointSetRead or GpuOp.PointSetCount or GpuOp.CollideShape when _pretend:
                        // Smooth, so that a last bit in an input stays a last bit in the result.
                        var hash = System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(
                            $"{node.Op} {node.Resource} {node.ComponentIndex} {string.Join(' ', node.Value)} {node.RadiusFromSize}"));
                        var given = inputs.SelectMany(input => input.Words.Take(Math.Max(1, (int)input.Type - 2))).Select((word, at) => BitConverter.UInt32BitsToSingle(word) * (at + 1d)).Sum();
                        words = Four(Enumerable.Range(0, Math.Max(1, ParticleAbi.FloatComponentCount(node.Type))).Select(lane => Bits(0.5 + 0.5 * Math.Sin(given + hash[lane]))));
                        break;
                    case GpuOp.EmitEvent: words = Four([Bits(BitConverter.UInt32BitsToSingle(inputs[0].Words[0]) > 0.5 ? 1 : 0)]); break;
                    case GpuOp.Reroute: words = inputs[0].Words; break;
                    default:
                        uint[] instruction = [(uint)node.Op | type << 16, 0, ~0u, ~0u, ~0u, ~0u, (uint)(node.ComponentIndex ?? 0), 0], operands = new uint[16];
                        words = new uint[4];
                        for (var index = 0; index < inputs.Length; index++) { instruction[2 + index] = inputs[index].Type << 24 | (uint)(index * 4); inputs[index].Words.CopyTo(operands, index * 4); }
                        if (node.Op == GpuOp.FCurve) { words = Four([Bits((node.CurveTable ?? node.Curve!.Table(GpuCurveTable.DefaultSamples, GpuCurveTable.DefaultBits)).Lookup(BitConverter.UInt32BitsToSingle(inputs[0].Words[0])))]); break; }
                        if (libera_gpu_pure_operation(instruction, operands, null, 0, words) != 0) throw new InvalidDataException($"no twin of {node.Op}");
                        break;
                }
                return values[key] = (type, words);
            }
            var written = kernel.Writes.Select(write => (write.Attribute, Value(write.Value).Words)).ToArray();
            var events = _pretend ? kernel.Nodes.Where(node => node.Op == GpuOp.EmitEvent).Select(node => Value(node.Id).Words).ToArray() : [];
            foreach (var (attribute, words) in written) _state[attribute] = words;
            foreach (var words in events) _state["event"] = words;
        }
    }
}
