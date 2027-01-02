using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

/// <summary>
/// #648, step 9 (docs/design/nodes-out-of-the-body.md, section 8): nodes that did not exist, each added with one file and nothing else. They are fixtures: the tool does not get them.
/// Each has the values of its formula on the CPU, and the GPU gives the same.
/// </summary>
internal static partial class TrialNodeTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostCreate(byte[] bytes, ulong size, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostAdvance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostRelease(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostCount(ulong host, byte[] system, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ParticleAt(ulong host, byte[] system, uint index, byte[] particle);

    private static readonly string Fixtures = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Tests", "Fixtures");
    private static IReadOnlyList<GraphNodeDefinition>? _nodes;

    private static GraphNodeDefinition Node(string name)
    {
        if (_nodes is null)
        {
            _nodes = GraphNodeDefinition.LoadDirectory(Path.Combine(Fixtures, "TrialNodes"), out var warnings);
            Require(warnings.Count == 0, string.Join("\n", warnings));
        }
        return _nodes.Single(item => item.TypeName == name);
    }

    public static void Run()
    {
        var library = NativeLibrary.Load(TestEnvironment.NativeLibrary());
        try
        {
            SoftLimit(library);
            SwayInAPack(library);
            Ring(library);
            Lean(library);
        }
        finally { NativeLibrary.Free(library); }
        Console.WriteLine("PASS the nodes of the trial");
    }

    /// <summary>Each node of the trial in the graphs where it can stand, for <see cref="IrOwnerTests"/>.</summary>
    internal static void EachGraph(Action<string, GraphSnapshot> look)
    {
        foreach (var place in NodeContentTests.Places) look($"Soft Limit in {place}", NodeContentTests.Host(place, SoftLimitLines()));
        EachGraphOfSway(look);
        EachGraphOfRing(look);
        EachGraphOfLean(look);
    }

    // ---- 1: a calculation of any width

    private static string[] SoftLimitLines(string limit = "2")
    {
        _ = Node("SoftLimit");
        return ["src = vector3(NUMBER, 1, -4)", $"wide = TrialNodes.SoftLimit(value: src, limit: {limit})", $"alone = TrialNodes.SoftLimit(value: NUMBER, limit: {limit})", "lanes = breakVector3(wide)", "final = vector3(alone, lanes.y, lanes.z)"];
    }

    private static void SoftLimit(IntPtr library)
    {
        Right(Node("SoftLimit"));
        var graph = Particle(SoftLimitLines());
        foreach (var steps in Play(library, graph))
        {
            Require(steps.All(at => at.X is >= 0 and < 2 && Near(at.Y, 2 / 3.0) && Near(at.Z, -4 / 3.0)), $"Soft Limit gives {steps[^1]}.");
            Require(steps.Zip(steps.Skip(1)).All(pair => pair.Second.X > pair.First.X), "Soft Limit grows with its value.");
        }
        // A number and the first lane of a vector are the same calculation.
        var wide = Particle([.. SoftLimitLines()[..2], "final = addVector3(wide, (0, 0, 0))"]);
        Require(Play(library, graph).Zip(Play(library, wide)).All(pair => pair.First.Zip(pair.Second).All(at => at.First == at.Second)), "Soft Limit of a number and of a vector differ.");
        SameOnTheGpu(library, "Soft Limit", graph);

        // A number in the box goes live where its graph is played from its nodes, and needs a new conversion elsewhere (section 3.2).
        foreach (var place in NodeContentTests.Places)
        {
            var ids = new[] { "wide", "alone" }.ToDictionary(name => name, NodeContentTests.Given);
            GraphSnapshot With(string limit) => NodeContentTests.Host(place, SoftLimitLines(limit), ids);
            Require(NodeContentTests.Package(With("2")).Length > 0, $"{place}: no package.");
            Require(PackageParameterDelta.TryCreatePayload(With("2"), With("3"), 1, out _) == (place.Graph == "main"), $"{place}: a changed Limit does not go live as it should.");
        }
    }

    // ---- What the additions share

    private static void Right(GraphNodeDefinition node)
    {
        var problems = ContentReading.Check(node);
        Require(problems.Count == 0, $"{node.Name}: {string.Join("\n", problems)}");
    }

    private static bool Near(double a, double b) => Math.Abs(a - b) < 1e-4;

    /// <summary>A CPU particle that is born at a place of its own, and whose Update writes <c>final</c> of these lines to Position. NUMBER is three times its age.</summary>
    private static GraphSnapshot Particle(IReadOnlyList<string> lines)
    {
        var file = EffectFile.Read(File.ReadAllText(Path.Combine(Fixtures, "Nodes", "ContentInCpuParticles.lfxproj")));
        void Change(string graph, string old, string now)
        {
            var code = file.Graphs[graph].Code;
            var at = Enumerable.Range(0, code.Count).Single(index => code[index].Contains(old, StringComparison.Ordinal));
            code[at] = code[at].Replace(old, now, StringComparison.Ordinal);
        }
        Change("Fountain/spawn", "position: emitterPosition", "position: spread");
        Change("Fountain/update", "position: moved20", "position: final");
        file.Graphs["Fountain/update"].Code.AddRange(lines.Select(line => line.Replace("NUMBER", "numberA", StringComparison.Ordinal)));
        var read = EffectReader.Read(file);
        Require(read.Problems.Count == 0, string.Join("; ", read.Problems));
        return new GroupCompilationResolver([]).Resolve(read.Graph, "trial.lfxproj") with { AssetId = read.Graph.AssetId };
    }

    /// <summary>The places of each particle of the CPU, step by step, in the order of their births. Only those that were seen in two steps or more.</summary>
    private static List<List<(float X, float Y, float Z)>> Play(IntPtr library, GraphSnapshot graph)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).Id.ToByteArray(true);
        var (advance, count, at) = (Export<HostAdvance>("libera_spawnable_host_advance"), Export<HostCount>("libera_spawnable_host_cpu_particle_count"), Export<ParticleAt>("libera_spawnable_host_cpu_particle_at"));
        Require(Export<HostCreate>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 << 20, 4096, 10000, out var host) == 0, "The package loads.");
        try
        {
            var seen = new SortedDictionary<ulong, List<(float, float, float)>>();
            var particle = new byte[48];
            for (var step = 0; step <= 30; step++)
            {
                Require(advance(host, step / 60.0, step == 0 ? 0 : 1 / 60.0) == 0 && count(host, system, out _) == 0, $"Step {step} runs.");
                count(host, system, out var many);
                for (var index = 0u; index < many; index++)
                {
                    Require(at(host, system, index, particle) == 0, "The particle can be read.");
                    var id = BitConverter.ToUInt64(particle);
                    if (!seen.TryGetValue(id, out var places)) seen[id] = places = [];
                    places.Add((BitConverter.ToSingle(particle, 8), BitConverter.ToSingle(particle, 12), BitConverter.ToSingle(particle, 16)));
                }
            }
            var found = seen.Values.Where(places => places.Count > 1).ToList();
            Require(found.Count > 20, $"Only {found.Count} particles were born.");
            return found;
        }
        finally { Export<HostRelease>("libera_spawnable_host_release")(host); }
    }

    /// <summary>All particles are born at one moment. The births of a rate come at a time within the step (#437), and the kernels of this comparison count whole steps: so every
    /// particle of a rate has another age on the two sides, whatever the node calculates.</summary>
    private static GraphSnapshot AtOnce(GraphSnapshot graph)
    {
        static GraphNodeSnapshot With(GraphNodeSnapshot node, string id, double value) => node with
        {
            Parameters = [.. (node.Parameters ?? []).Where(item => item.Id != id), new NodeParameterSnapshot(id, "float", JsonSerializer.SerializeToElement(value))]
        };
        return graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node with { ChildGraph = node.ChildGraph is { } child ? AtOnce(child) : null })
                .Select(node => node.Kind.Value switch { "EmitterRate" => With(node, "rate", 0), "EmissionBurst" => With(node, "value", 36), _ => node })]
        };
    }

    /// <summary>The same stages as kernels, with the GPU interpreter's own operations, particle by particle.</summary>
    private static void SameOnTheGpu(IntPtr library, string what, GraphSnapshot graph)
    {
        graph = AtOnce(NodeContent.Expand(graph));
        var said = StageTrialTests.Look(library, graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)), [.. GraphLayers.Containers(graph)]);
        Require(said.Contains("\tsame: ", StringComparison.Ordinal), $"{what}, CPU and GPU: {said}");
        Console.WriteLine($"{what}: {said[(said.LastIndexOf('\t') + 1)..]}");
    }

    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException("The trial: " + message); }
}
