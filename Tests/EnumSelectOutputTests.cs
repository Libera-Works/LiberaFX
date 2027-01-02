using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using static LiberaFx.Tests.InnerGameIoTests;

namespace LiberaFx.Tests;

/// <summary>#648: an Enum Select gives the output that its wire comes from, also when it is not the first one of its node. Converted whole and played in Core.</summary>
internal static class EnumSelectOutputTests
{
    public static void Run()
    {
        var wrong = new List<string>();
        void Compare(string what, IEnumerable<double> seen, params double[] wanted)
        {
            if (!seen.SequenceEqual(wanted)) wrong.Add($"{what}: {string.Join(" ", seen)}, not {string.Join(" ", wanted)}");
        }
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path ? path : PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            foreach (var byDefault in new[] { false, true })
            {
                var pins = byDefault ? "default" : "cases";
                foreach (var (output, wanted) in new[] { ("x", 3d), ("y", 5), ("z", 7) }) Compare($"{pins} from {output}", InAnEffect(output, byDefault), wanted);
                Compare($"{pins} from value in a CPU particle", InAParticle(library, "value", byDefault), 0, 9, 0);
                Compare($"{pins} from velocity in a CPU particle", InAParticle(library, "velocity", byDefault), 3, 5, 7);
            }
        }
        finally { NativeLibrary.Free(library); }
        Require(wrong.Count == 0, "an Enum Select reads another output: " + string.Join("; ", wrong));

        // No standard node has an Enum that is not its first output, so a selector has nothing to read wrongly. One that comes needs a case here.
        var enums = GraphNodeDefinition.All.Where(item => (item.OutputPorts ?? []).Where(port => item.GetOutputPortCategory(port.Id) == GraphPortCategory.Parameter)
            .Skip(1).Any(port => GraphEnumBranchSchema.IsEnumPort(item.GetOutputPortType(port.Id)))).Select(item => item.Kind.Value).ToArray();
        Require(enums.Length == 0, "these nodes have an Enum as a later output: " + string.Join(", ", enums));
        Console.WriteLine("PASS an Enum Select reads the output of its wire");
    }

    private static double[] InAnEffect(string output, bool byDefault)
    {
        var (input, split, shown) = (Node("InputProperty", ("name", "In"), ("valueType", 2)), Node("BreakVector3"), Node("OutputProperty", ("name", "Shown")));
        var (phase, select, edges) = Select("Float", split, output, byDefault);
        using var host = new Host(SpawnableGroupPackage.Compile(new([input, split, shown, phase, select],
            [.. edges, new(input.Id, split.Id, "a", "value"), new(select.Id, shown.Id, GraphNodeDefinition.Find(shown.Kind)!.InputPorts!.First().Id)])));
        host.Set("In", 3, 5, 7);
        host.Advance(1);
        return host.Events().Last(item => !item.IsSignal).Values;
    }

    private static double[] InAParticle(IntPtr library, string output, bool byDefault)
    {
        var graph = VariableTests.Particle((_, particle) =>
        {
            var (collide, wide, color) = (Node("CollidePlane", ("position", new[] { 0d, 9, 0 }), ("velocity", new[] { 3d, 5, 7 })), Node("Vector3ToVector4"), Node("Vector4ToColor"));
            var (phase, select, edges) = Select("FloatX3", collide, output, byDefault);
            return ([collide, wide, color, phase, select], [.. edges, new(select.Id, wide.Id, "a"), new(wide.Id, color.Id, "a", First(wide)), new(color.Id, particle.Id, "color", First(color))]);
        });
        var seen = new double[3];
        VariableTests.Steps(library, graph, "Enum Select in a stage", 3, (_, lane) => seen = [lane(0), lane(1), lane(2)]);
        return seen;
    }

    /// <summary>An Enum Select of the phase whose cases, or whose default alone, have a wire from one output.</summary>
    private static (GraphNodeSnapshot Phase, GraphNodeSnapshot Select, GraphConnectionSnapshot[] Edges) Select(string type, GraphNodeSnapshot source, string output, bool byDefault)
    {
        var phase = Node("CurrentPhase");
        var kind = GraphNodeDefinition.All.Single(item => GraphEnumBranchSchema.TryGetSelector(item.Kind, out var id, out var gives, out _) && gives == type &&
            GraphEnumBranchSchema.EnumPortType(id) == phase.PortType).Kind;
        GraphEnumBranchSchema.TryGetSelector(kind, out _, out _, out var phases);
        var select = Node(kind.Value);
        string[] pins = byDefault ? ["default"] : [.. phases.Select(item => GraphEnumBranchSchema.CasePortId(item.Value))];
        return (phase, select, [new(phase.Id, select.Id, "selector", First(phase)), .. pins.Select(pin => new GraphConnectionSnapshot(source.Id, select.Id, pin, output))]);
    }

    private static string? First(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind)!.OutputPorts?.FirstOrDefault()?.Id;
}
