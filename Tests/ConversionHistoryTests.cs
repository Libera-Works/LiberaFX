using System.IO.Compression;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Conversion;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

// #564: the Undo history goes through the conversion chain without the editor's types. The editor writes the blocks here and reads
// them again, so a change of the form of a block on one side alone is found.
internal static class ConversionHistoryTests
{
    private const string Old = "Multiply";

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Conversion of the Undo history: " + message);
    }

    /// <summary>Gives each Multiply another name and a second node beside it.</summary>
    private sealed class RenameStep : IConversionStep
    {
        public string Id => "rename";
        public string Title => "Renamed.";
        public bool IsOldForm(JsonObject node) => (string?)node["Kind"] == Old && ((string?)node["Name"])?.StartsWith("New ", StringComparison.Ordinal) != true;

        public void Convert(GraphLevel level, JsonObject node)
        {
            node["Name"] = "New " + (string?)node["Name"];
            var made = node.DeepClone().AsObject();
            made["Id"] = level.NewId(Guid.Parse((string)node["Id"]!), "copy").ToString("D");
            level.Nodes.Add(made);
        }
    }

    public static void Run(string samples)
    {
        // From memory: nothing waits then, so the thread of the user interface may ask for the result.
        using var stream = new MemoryStream(File.ReadAllBytes(Path.Combine(samples, "ElementHits.lfxproj")));
        var graph = ProjectDocumentReader.LoadAsync(stream, withHistory: false).GetAwaiter().GetResult().Graph;
        var states = States(graph, 130);
        var block = UndoHistoryArchive.Compress(states);
        var chain = new ConversionChain([], [new RenameStep()]);

        var made = HistoryStates.OpenOld(chain, block.Data, block.UncompressedBytes, 1)!;
        Require(HistoryStates.OpenOld(new ConversionChain([], []), block.Data, block.UncompressedBytes, 1) is null, "a block in today's form counts as old.");
        Require(made.Count == states.Length, "states are missing.");
        foreach (var index in Enumerable.Range(0, states.Length).Where(index => index % 9 < 7).Append(states.Length - 1)) Same(chain, states[index], made.Read(index), index);
        Require(made.Read(-1) is null && made.Read(states.Length) is null, "there is a state outside the block.");
        Damaged(chain, states, block);
    }

    // Everything that a change can hold: a moved node inside a group, a new node, one that goes, wires, another order, settings, nothing.
    private static GraphSnapshot[] States(GraphSnapshot graph, int count)
    {
        var states = new List<GraphSnapshot> { graph };
        var group = Enumerable.Range(0, graph.Nodes.Count).First(index => graph.Nodes[index].ChildGraph is { Nodes.Count: > 0 });
        while (states.Count < count)
        {
            var before = states[^1];
            var nodes = before.Nodes.ToList();
            var index = states.Count;
            states.Add((index % 7) switch
            {
                0 => before,
                1 => before with { Nodes = Moved(nodes, group, index) },
                2 => before with { Nodes = [.. nodes, nodes[0] with { Id = Guid.NewGuid(), Name = "Extra" }] },
                3 => before with { Nodes = nodes.Take(nodes.Count - 1).ToArray() },
                4 => before with { Connections = before.Connections.Skip(1).Concat(before.Connections.Take(1)).ToArray() },
                5 => before with { WarmupTime = index },
                _ => before with { Nodes = nodes.Skip(1).Concat(nodes.Take(1)).ToArray() }
            });
            if (index % 7 == 6) group = (group + nodes.Count - 1) % nodes.Count;
        }
        return states.ToArray();
    }

    private static GraphNodeSnapshot[] Moved(List<GraphNodeSnapshot> nodes, int group, int x)
    {
        var child = nodes[group].ChildGraph!;
        var inside = child.Nodes.ToArray();
        inside[x % inside.Length] = inside[x % inside.Length] with { X = x };
        nodes[group] = nodes[group] with { ChildGraph = child with { Nodes = inside } };
        return nodes.ToArray();
    }

    // The state in the block is the one that the chain makes of this state alone.
    private static void Same(ConversionChain chain, GraphSnapshot before, byte[]? after, int index)
    {
        var alone = JsonSerializer.SerializeToNode(before, GraphSharing.Json)!.AsObject();
        Require(chain.ConvertGraph(alone, 1).Changed, "the test has nothing to convert.");
        Require(after is not null && GraphSnapshot.ContentEquals(alone.Deserialize<GraphSnapshot>(GraphSharing.Json)!, JsonSerializer.Deserialize<GraphSnapshot>(after, GraphSharing.Json)!),
            $"state {index} is not what the steps make of it.");
    }

    // The states before a damaged one and those from the next whole state on are there.
    private static void Damaged(ConversionChain chain, GraphSnapshot[] states, UndoHistoryArchive block)
    {
        const int Header = 13;
        using var bytes = new MemoryStream();
        using (var stream = new BrotliStream(new MemoryStream(block.Data), CompressionMode.Decompress)) stream.CopyTo(bytes);
        var data = bytes.ToArray();
        var place = 0;
        for (var index = 0; index < 41; index++) place += Header + BitConverter.ToInt32(data, place + 1);
        data[place + Header + 1] ^= 0x55;
        using var packed = new MemoryStream();
        using (var stream = new BrotliStream(packed, CompressionLevel.Fastest, leaveOpen: true)) stream.Write(data);
        var made = HistoryStates.OpenOld(chain, packed.ToArray(), data.Length, 1)!;
        Require(made.Read(41) is null && made.Read(99) is null && !made.Has(99) && made.Has(100), "a damaged state was read.");
        Same(chain, states[40], made.Read(40), 40);
        Same(chain, states[120], made.Read(120), 120);
    }
}
