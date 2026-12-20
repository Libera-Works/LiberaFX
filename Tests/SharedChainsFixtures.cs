using System.Globalization;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #193 The shared chain in the engines (Unreal Libera.Runtime.SharedChains, Unity LiberaSharedChainsVerification, Godot
// shared_chains_smoke): the DirectSharedChains sample with a particle system that shows where its constrained points are.
// --shared-chains-fixtures DIR writes shared-chains.lfxp and shared-chains.txt: every lamp's hook in Libera metres (Y up);
// a lamp publishes `points` points from its hook along +X, `spacing` apart, InvMass 0 at the hook and 1 at the others.
// The engines expect every chain to hang from its hook, to follow the hook of the lamp that moves and to leave with the
// lamp that goes.
internal static class SharedChainsFixtures
{
    private const int Points = 9;
    private const double Spacing = .1;
    private static readonly (string Name, double[] Hook)[] Lamps = [("A", [0, 3, 0]), ("B", [3, 3.5, 1]), ("C", [-2.5, 2.5, 2])];

    internal static void Write(string directory)
    {
        Directory.CreateDirectory(directory);
        var graph = Graph();
        File.WriteAllBytes(Path.Combine(directory, "shared-chains.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        static string F(double value) => value.ToString("R", CultureInfo.InvariantCulture);
        File.WriteAllLines(Path.Combine(directory, "shared-chains.txt"), new[]
        {
            "system " + SharedChandelierFixtures.System(graph).ToString("D"),
            "name " + ParticleSamples.SharedChainsPoints,
            "points " + Points,
            "spacing " + F(Spacing),
            "size " + F(ParticleSamples.SharedChandelierSize),
            "tolerance " + F(.002),
            "move A 0 0.5 0",
            "remove B"
        }.Concat(Lamps.Select(lamp => $"lamp {lamp.Name} {string.Join(' ', lamp.Hook.Select(F))}")));
        Console.WriteLine($"Shared chains fixtures written to {directory}.");
    }

    // The sample and the Flames of CpuSharedChandelier: they take the constrained points in turn, stay where they are born
    // for 0.2 s, and have size 0 on a point that is gone.
    internal static GraphSnapshot Graph()
    {
        var saved = SharedPointNames.Current;
        SharedPointNames.Current = ParticleSamples.AllSharedNames;
        try
        {
            var chains = ParticleSamples.Create(ParticleSamples.SharedChainsName);
            var flames = ParticleSamples.Create(ParticleSamples.SharedChandelierName);
            var nodes = flames.Nodes.Where(node => node.Kind != GraphNodeKind.Comment && node.Kind.Value != GraphLayers.AttributeLayerKind)
                .Select(Probe).ToArray();
            var ids = nodes.Select(node => node.Id).ToHashSet();
            var graph = chains with
            {
                Nodes = chains.Nodes.Concat(nodes).ToArray(),
                Connections = chains.Connections.Concat(flames.Connections.Where(edge => ids.Contains(edge.SourceNodeId) && ids.Contains(edge.TargetNodeId))).ToArray()
            };
            GraphValidator.ValidateDocument(graph);
            return graph;
        }
        finally { SharedPointNames.Current = saved; }
    }

    private static GraphNodeSnapshot Probe(GraphNodeSnapshot node) => node with
    {
        Parameters = node.Parameters?.Select(item => (node.Name, item.Id) switch
        {
            (_, "pointSet") => item with { Value = JsonSerializer.SerializeToElement(ParticleSamples.SharedChainsSet) },
            ("Rise", "value") => item with { Value = JsonSerializer.SerializeToElement(new double[] { 0, 0, 0 }) },
            ("Life", "value") => item with { Value = JsonSerializer.SerializeToElement(.2) },
            _ => item
        }).ToArray(),
        ChildGraph = node.ChildGraph is { } child ? child with { Nodes = child.Nodes.Select(Probe).ToArray() } : null
    };
}
