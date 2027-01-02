using System.Buffers.Binary;
using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Assets;

// #116 Named columns of baked points (docs/design/bake.md §2.1): the file, what the package keeps of it, and a native particle that is
// born at the place a column says.
internal static partial class PointSetCompilationTests
{
    private static byte[] BakedTriangle(float shift, params BakeFile.PointColumn[] more)
    {
        float[] points = [0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 0, 0,   1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 0,   0, 1, 0, 0, 0, 1, 1, 1, 1, 1, 0, 1];
        BakeFile.PointColumn place = new("Place", 3, [shift, 0, 0, shift + 1, 0, 0, shift, 1, 0]);
        return BakeFile.WritePoints([0, 0, 0], [1, 1, 0], new byte[32], points, BakeFile.Primitive.Triangles, [0, 1, 2], [place, .. more]);
    }

    private static void BakedColumns(nint library)
    {
        // The file: a round trip, then every length and every damaged count.
        var letter = new BakeFile.PointColumn("Letter", 1, [0, 1, 2]);
        var bytes = BakedTriangle(10, letter);
        var read = BakeFile.Read(bytes);
        Require(read.Columns is [{ Name: "Place", Width: 3 }, { Name: "Letter", Width: 1 }] && read.Columns[0].Values[3] == 11 &&
            read.Columns[1].Values.SequenceEqual(letter.Values) && read.Indices is [0, 1, 2], "Baked points keep their named columns.");
        var block = bytes.Length - (4 + 8 + 5 + 36 + 8 + 6 + 12);
        for (var size = block; size < bytes.Length; size++)
            Expect(() => BakeFile.Read(bytes.AsSpan(0, size)), "do not match their size");
        Expect(() => BakeFile.Read([.. bytes, 0]), "do not match their size");
        foreach (var (at, value) in new[] { (0, 1u), (0, 3u), (0, 17u), (0, uint.MaxValue), (4, 0u), (4, 65u), (4, uint.MaxValue), (13, 0u), (13, 4u), (13, 5u), (13, uint.MaxValue) })
        {
            var damaged = (byte[])bytes.Clone();
            BinaryPrimitives.WriteUInt32LittleEndian(damaged.AsSpan(block + at), value);
            Expect(() => BakeFile.Read(damaged), "do not match their size");
        }
        Expect(() => BakedTriangle(0, new BakeFile.PointColumn("Color", 1, [0, 0, 0])), "no attribute name");
        Expect(() => BakedTriangle(0, new BakeFile.PointColumn("Place", 1, [0, 0, 0])), "there twice");
        Expect(() => BakedTriangle(0, new BakeFile.PointColumn("Letter", 1, [0, 0])), "for each point");
        Expect(() => BakedTriangle(0, new BakeFile.PointColumn("Letter", 1, [0, float.NaN, 0])), "for each point");

        // The scope lists both; the package holds the one that something reads.
        var graph = LiberaFx.Tests.MeshSurfaceFixture.Create();
        var output = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind).ChildGraph!.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind);
        var baked = ReadPlace(WithAttributeNode(graph, output with { Parameters = PointSetBaker.FrozenParameters(output, bytes) }));
        var table = PointSetTable.Extract(baked);
        Require(table.Columns is [{ Name: "Place", Width: 3 }, { Name: "Letter", Width: 1 }], "The columns of baked points are user columns of the scope.");
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream)) table.Sets.Single().Baked!.Write(writer, "Mesh", [new("Other", 1), .. table.Columns], new HashSet<string> { "Letter" });
        var record = stream.ToArray();
        var length = BinaryPrimitives.ReadInt32LittleEndian(record.AsSpan(1));
        Require(record[0] == 8 && BakeFile.Read(record.AsSpan(5, length)).Columns is [{ Name: "Letter" }] && record.AsSpan(5 + length).SequenceEqual(new byte[] { 1, 0, 2, 0 }),
            "A column that nothing reads stays out of the package; the others name their column of the scope.");

        // #356: twenty attributes stand before it in the effect, so its number is past sixteen.
        baked = WithAttributeNode(baked, output with { Parameters = PointSetBaker.FrozenParameters(output, BakeFile.WritePoints([0, 0, 0], [1, 1, 0], new byte[32],
            BakeFile.Read(bytes).Values, BakeFile.Primitive.Triangles, [0, 1, 2],
            [.. Enumerable.Range(0, 20).Select(i => new BakeFile.PointColumn($"Other{i}", 1, [i, i, i])), .. BakeFile.Read(bytes).Columns])) });
        Require(PointSetTable.Extract(baked).ColumnAttribute("Place", "test") == PointAttributeColumns.FirstColumn + 20, "Place is column 20.");

        // The game: born at the place of the column, ten metres beside the triangle.
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(baked));
        Check(Export<Create>("libera_spawnable_host_create")(package, (ulong)package.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            Check(Export<Advance>("libera_spawnable_host_advance")(host, 0, 0));
            var born = Positions(host, graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id, Export<Count>("libera_spawnable_host_cpu_particle_count"),
                Export<Particle>("libera_spawnable_host_cpu_particle_at"), memory);
            Require(born.Length == 256 && born.All(p => p.X is >= 9.999 and <= 11.001 && p.Y is >= -.001 and <= 1.001 && p.X - 10 + p.Y <= 1.001) &&
                born.Max(p => p.X) > 10.8 && born.Max(p => p.Y) > .8, "Particles read the named column, blended over the triangle.");
        }
        finally { Marshal.FreeHGlobal(memory); Check(Export<Release>("libera_spawnable_host_release")(host)); }

        // Another type for the same name is an error; so is a name that no set has.
        var second = output with { Id = Guid.NewGuid(), Parameters = PointSetBaker.FrozenParameters(output with { Parameters = [new("name", "string", JsonSerializer.SerializeToElement("Other"))] },
            BakeFile.WritePoints([0, 0, 0], [0, 0, 0], new byte[32], new float[12], BakeFile.Primitive.Points, [], [new("Place", 1, [0])])) };
        var layer = baked.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        Expect(() => PointSetTable.Extract(baked with { Nodes = [.. baked.Nodes.Select(node => node.Id != layer.Id ? node
            : node with { ChildGraph = layer.ChildGraph! with { Nodes = [.. layer.ChildGraph.Nodes, second] } })] }), "Give it one type");
        Reject(ReadPlace(graph), "which no Point Set of this effect has");
        Console.WriteLine("Baked points: named columns in the file, in the package and in a particle passed.");
    }

    // The sample's particles are born where the attribute Place of their point says.
    internal static GraphSnapshot ReadPlace(GraphSnapshot graph, string attribute = "Place") => MapStages(graph, (name, stage) =>
    {
        if (name != "CpuParticleSpawn") return stage;
        var place = stage.Connections.Single(edge => edge.SourcePortId == "Position");
        var location = stage.Connections.Single(edge => edge.TargetNodeId == place.SourceNodeId);
        var definition = GraphNodeDefinition.Find(new("PointSetReadAttribute"))!;
        var read = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Place", 0, 0, definition.PortType, definition.PortCategory, Parameters:
            [new("attribute", "string", JsonSerializer.SerializeToElement(attribute)), new("type", "string", JsonSerializer.SerializeToElement("Float3"))]);
        return stage with
        {
            Nodes = [.. stage.Nodes, read],
            Connections = [.. stage.Connections.Where(edge => edge != place), location with { TargetNodeId = read.Id }, place with { SourceNodeId = read.Id, SourcePortId = "value" }]
        };
    });
}
