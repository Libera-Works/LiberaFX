using System.Buffers.Binary;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

// #515 (docs/design/effect-node.md, "Pause from the graph"): the pin Paused of a Spawnable Group and what the package says of it.
// How it plays: Core/tests/Host/PausedGroupTests.cpp, with the packages of SpreadBirthsFixtures.Paused.cs. --paused-groups
internal static class PausedGroupTests
{
    private const uint HeaderPauses = 4194304;
    private const int RowBytes = 4 + 16 + 1; // index, node, component

    public static void Run()
    {
        Package();
        Damaged();
        Editor();
        Console.WriteLine("PASS Paused of Spawnable Groups (#515: package and pin)");
    }

    private static void Package()
    {
        // The same nodes with and without the wire.
        var graph = SpreadBirthsFixtures.PausedGraph(wired: true, out var names);
        var held = names[0].Id;
        var hold = graph.Nodes.Single(node => node.Kind.Value == "InputProperty").Id;
        GraphValidator.ValidateDocument(graph);
        var wired = SpawnableGroupPackage.Compile(graph);
        var plain = SpawnableGroupPackage.Compile(graph with { Connections = graph.Connections.Where(edge => edge.TargetPortId != SpawnableGroupSchema.PausedPortId).ToArray() });

        Require(wired.Templates.Single(template => template.PausedBy is not null) is { } template && template.ContainerId == held &&
            template.PausedBy == new SpawnablePauseSource(hold, 0), "Only the group with the wire names its source.");
        Require(plain.Templates.All(item => item.PausedBy is null), "Without a wire nothing is named.");

        byte[] with = SpawnableGroupPackageBinary.Serialize(wired), without = SpawnableGroupPackageBinary.Serialize(plain);
        Require((Flags(with) & HeaderPauses) != 0 && (Flags(without) & HeaderPauses) == 0, "The header flag says whether a group can be paused.");
        Require(with.Length == without.Length + 4 + RowBytes, $"The wire costs one row and nothing else ({with.Length - without.Length} bytes).");
        Require(wired.ParentBytecode.AsSpan().SequenceEqual(plain.ParentBytecode) &&
            wired.Templates.Zip(plain.Templates).All(pair => pair.First.Bytecode.AsSpan().SequenceEqual(pair.Second.Bytecode)), "The host reads the value: no program has an instruction for it.");

        var again = SpawnableGroupPackageBinary.Deserialize(with);
        Require(again.Templates.Zip(wired.Templates).All(pair => pair.First.PausedBy == pair.Second.PausedBy), "The source comes back from the package.");
        Require(SpawnableGroupPackageBinary.Serialize(again).AsSpan().SequenceEqual(with), "The package is written again with the same bytes.");
    }

    private static void Damaged()
    {
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(SpreadBirthsFixtures.PausedGraph(wired: true, out _)));
        var row = bytes.Length - 4 - RowBytes; // without an asset id the rows close the package
        Require(BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(row)) == 1, "The rows are at the end.");
        foreach (var (at, value, what) in new[] { (row, 0u, "no row"), (row, 99u, "more rows than groups"), (row + 4, 99u, "a group that is not there") })
        {
            var changed = bytes.ToArray();
            BinaryPrimitives.WriteUInt32LittleEndian(changed.AsSpan(at), value);
            Refused(changed, what);
        }
        var component = bytes.ToArray();
        component[^1] = 4;
        Refused(component, "a fifth component");
        var nobody = bytes.ToArray();
        nobody.AsSpan(row + 8, 16).Clear();
        Refused(nobody, "no node");
    }

    private static void Refused(byte[] bytes, string what)
    {
        try { SpawnableGroupPackageBinary.Deserialize(bytes); }
        catch (InvalidDataException) { return; }
        throw new InvalidOperationException("A package is taken with " + what + ".");
    }

    private static void Editor()
    {
        var group = SpreadBirthsFixtures.PausedGraph(wired: true, out var names).Nodes.Single(node => node.Id == names[0].Id);
        var shown = SpawnableGroupSchema.Effective(GraphNodeDefinition.Find(group.Kind)!, group.ChildGraph);
        Require(shown.InputPorts!.Single(port => port.Id == SpawnableGroupSchema.PausedPortId) is { PortType: "Bool", Category: GraphPortCategory.Parameter },
            "Every Spawnable Group shows the pin Paused.");
    }

    private static uint Flags(byte[] package) => BinaryPrimitives.ReadUInt32LittleEndian(package.AsSpan(20));
    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
}
