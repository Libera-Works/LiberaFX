using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.PointSets;
using LiberaFx.Tests;

// #539 (docs/design/letters-as-shapes.md): the curves of a Text know their letters, a Fill keeps them apart, and a particle that is born on a face knows its letter.
internal static partial class PointSetCompilationTests
{
    private static void LettersAsShapes(nint library)
    {
        static NodeParameterSnapshot Value(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));
        static GraphNodeSnapshot Node(string kind, string name, params NodeParameterSnapshot[] values)
        {
            var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
            return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory, Parameters: values);
        }
        static GraphNodeSnapshot Word(string points) => Node(TextPointSource.TextKind, "Word", Value("points", "string", points), Value("size", "float", .5));
        static GraphNodeSnapshot Solid()
        {
            GraphNodeSnapshot[] line = [Node(ProceduralGeometryGraph.FillKind, "Faces", Value("pointSet", "string", "Word")), Node("GeometrySolidify", "Thickness", Value("thickness", "float", .1f)),
                Node(ProceduralGeometryGraph.ResultKind, "Result")];
            return Node("ProceduralModel", "Letters") with { ChildGraph = new(line, [.. line.Skip(1).Select((node, index) => new GraphConnectionSnapshot(line[index].Id, node.Id, "geometry", "value"))]) };
        }

        // The card: the same letters, in the same order, with the same middle as the points of that text have.
        var curve = TextPointSource.Instance.Curve(Word("curves"), "Word")!;
        var dots = BakeFile.Read(TextPointSource.Instance.Points(Word("outline"), "Word").Bytes);
        var parts = curve.Parts!;
        float[] Dots(string name) => dots.Columns.Single(column => column.Name == name).Values;
        CurveParts.Column Of(string name) => parts.Columns.Single(column => column.Name == name);
        Require(parts.Strips.Count == 6 && parts.Strips.Sum() == curve.Strips!.Count && parts.Columns.Select(column => column.Name).SequenceEqual(["Letter", "Line", "LetterPlace", "LetterCenter"]),
            "LIBERA has six parts with the attributes of its letters.");
        for (var dot = 0; dot < Dots("Letter").Length; dot++)
        {
            var letter = (int)Dots("Letter")[dot];
            var (x, y) = (dots.Values[dot * BakeFile.PointChannels], dots.Values[dot * BakeFile.PointChannels + 1]);
            Require(Of("Letter").At(letter, 0, x, y) == letter && Of("Line").At(letter, 0, x, y) == Dots("Line")[dot], $"Point {dot}: its letter and its line.");
            for (var lane = 0; lane < 3; lane++) Require(Math.Abs(Of("LetterCenter").At(letter, lane, x, y) - Dots("LetterCenter")[dot * 3 + lane]) < 1e-5, $"Point {dot}: the middle of its letter.");
            for (var lane = 0; lane < 2; lane++) Require(Math.Abs(Of("LetterPlace").At(letter, lane, x, y) - Dots("LetterPlace")[dot * 2 + lane]) < 1e-4, $"Point {dot}: its place in the letter.");
        }
        var table = CurvePreviewTable.Evaluate("Word", curve);
        var shown = table.ColumnsFor(PointSetDomain.Point).Single(column => column.Name == "Letter");
        Require(table.Values(PointSetDomain.Point, 0, shown) is [0] && table.Values(PointSetDomain.Point, table.KnotCount - 1, shown) is [5] && !table.IsEditable(PointSetDomain.Point, shown),
            "The viewer shows the letter of each knot.");

        // The package: only what is read; a library names all. One that nothing reads is as long as its parts.
        static byte[] Bytes(Action<BinaryWriter> write)
        {
            using var stream = new MemoryStream();
            using (var writer = new BinaryWriter(stream)) write(writer);
            return stream.ToArray();
        }
        var bare = Bytes(writer => (curve with { Parts = null }).Write(writer)).Length;
        int Size(params string[] reads) => Bytes(writer => curve.Write(writer, "Word", [new("Other", 1), .. parts.Attributes], reads.ToHashSet())).Length - bare;
        Require(Size() == 4 + 6 * 4 + 2 && Size("Letter") == Size() + 3 + 6 * 16 && Size("Letter", "LetterCenter") == Size() + 2 * (3 + 6 * 16), "An attribute costs 16 bytes a letter, and only when something reads it.");
        var payload = Bytes(writer => { writer.Write((byte)5); curve.Write(writer); });
        Require(PointSetLibraryColumns.Of(payload).TakeLast(4).SequenceEqual(parts.Attributes), "A library tells the attributes of its letters.");
        // #356: as many as one wants, with the numbers of an effect and with the names of a library.
        foreach (var count in new[] { 127, 128, 200, 300 })
        {
            var many = curve with { Parts = new(parts.Strips, [.. Enumerable.Range(0, count).Select(index => new CurveParts.Column($"Value{index}", 1, false, new float[6 * 4]))]) };
            var own = many.Parts!.Attributes;
            var record = Bytes(writer => many.Write(writer, "Word", own, own.Select(column => column.Name).ToHashSet()));
            var at = bare + 4 + 6 * 4;
            Require(record.Length == at + 2 + count * (3 + 6 * 16) && record[at] + record[at + 1] * 256 == count, $"{count} attributes of letters in an effect.");
            Require(PointSetLibraryColumns.Of(Bytes(writer => { writer.Write((byte)5); many.Write(writer); })).TakeLast(count).SequenceEqual(own), $"{count} attributes of letters in a library.");
        }

        var crowd = curve with { Parts = new(parts.Strips, [.. Enumerable.Range(0, PointAttributeColumns.MaximumColumns + 1).Select(index => new CurveParts.Column($"Value{index}", 1, false, new float[6 * 4]))]) };
        try
        {
            Bytes(writer => crowd.Write(writer));
            Require(false, "More attributes than a Point Set can have are refused.");
        }
        catch (InvalidDataException error) when (error.Message.Contains("'Value0'")) { }

        // The quiet note: letters that overlap are no lines without a hole.
        Require(SurfaceFillNotes.Ask(curve, new())[..3].SequenceEqual([0u, 0u, 0u]), "A word has nothing to say.");
        float[] Square(float half) => [.. new[] { (-half, -half), (half, -half), (half, half), (-half, half) }.SelectMany(corner => new float[] { corner.Item1, corner.Item2, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1, 0, 1, 1, 1 })];
        var heap = new ProceduralCurve(ProceduralCurve.Bezier, true, [.. Square(1), .. Square(.3f)]) { Strips = [(4, true), (4, true)] };
        Require(SurfaceFillNotes.Ask(heap, new())[2] == 1 && SurfaceFillNotes.Ask(heap with { Parts = new([1, 1], []) }, new())[2] == 0, "Each letter is filled alone.");

        // Drawn: front, back and sides; UV1 is the place in the letter.
        var drawn = SpawnableGroupPackage.Compile(ModelInPlanTests.Effect(Solid(), ("Word", Word("curves"))));
        var resources = JsonDocument.Parse(drawn.RootRenderConfiguration).RootElement.GetProperty("proceduralResources").EnumerateArray().ToList();
        var (vertices, indices) = ProceduralModelPlayback.Mesh(SpawnableGroupPackageBinary.Serialize(drawn), drawn.RootRenderConfiguration, resources.FindIndex(item => item.GetProperty("kind").GetString() == "ProceduralModel"), "", []);
        Require(vertices.Max(v => v[2]) - vertices.Min(v => v[2]) is > .099f and < .101f, "The letters have thickness.");
        for (var letter = 0; letter < 6; letter++)
        {
            var (low, high) = (Of("LetterPlace").Values[letter * 4], Of("LetterPlace").Values[letter * 4] + 1 / Of("LetterPlace").Values[letter * 4 + 2]);
            Require(vertices.Any(v => Math.Abs(v[0] - low) < 1e-3 && Math.Abs(v[12]) < 1e-3) && vertices.Any(v => Math.Abs(v[0] - high) < 1e-3 && Math.Abs(v[12] - 1) < 1e-3), $"Letter {letter}: UV1 runs from 0 to 1.");
        }
        // Closed: each side of a triangle has its partner, by places.
        var ids = new Dictionary<(int, int, int), int>();
        var place = vertices.Select(v => ((int)MathF.Round(v[0] * 1e5f), (int)MathF.Round(v[1] * 1e5f), (int)MathF.Round(v[2] * 1e5f))).Select(key => ids.TryGetValue(key, out var id) ? id : ids[key] = ids.Count).ToArray();
        var sides = new Dictionary<(int, int), int>();
        foreach (var corner in indices.Chunk(3))
            for (var side = 0; side < 3; side++)
            {
                var (a, b) = (place[corner[side]], place[corner[(side + 1) % 3]]);
                if (a != b) sides[(Math.Min(a, b), Math.Max(a, b))] = sides.GetValueOrDefault((Math.Min(a, b), Math.Max(a, b))) + (a < b ? 1 : -1);
            }
        Require(sides.Values.All(sum => sum == 0), "The letters are closed.");

        // Born on the faces: the model is a Point Set itself, and each particle goes to the middle of its letter.
        var graph = MeshSurfaceFixture.Create();
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var mesh = layer.ChildGraph!.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind);
        var (word, solid, named) = (Word("curves"), Solid(), Node(PointSetTable.OutputKind, "Word", Value("name", "string", "Word")));
        GraphConnectionSnapshot Wire(GraphNodeSnapshot from, GraphNodeSnapshot to) => new(from.Id, to.Id, "model", GraphNodeDefinition.Find(from.Kind)!.OutputPorts?.FirstOrDefault()?.Id ?? "value");
        layer = layer with { ChildGraph = new([word, named, solid, mesh], [Wire(word, named), Wire(solid, mesh)]) };
        graph = ReadPlace(graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == layer.Id ? layer : node)] }, "LetterCenter");
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        // Parts that do not fit the curves, or an attribute without a width, are a broken package.
        var header = Bytes(writer => { writer.Write(6); foreach (var strips in parts.Strips) writer.Write(strips); });
        var start = package.AsSpan().IndexOf(header);
        Require(start > 0 && package[start + header.Length] == 1, "The package holds the parts with the one attribute that is read.");
        foreach (var (at, value) in new[] { (0, 0), (0, 5), (0, 255), (4, 0), (4, 200), (header.Length, 127), (header.Length + 1, 1), (header.Length + 4, 0), (header.Length + 4, 5) })
        {
            var damaged = package.ToArray();
            damaged[start + at] = (byte)value;
            Require(Export<Create>("libera_spawnable_host_create")(damaged, (ulong)damaged.Length, 32, 64 * 1024 * 1024, 4096, 10000, out _) != 0, $"Byte {at} of the parts as {value} is refused.");
        }
        var middles = Of("LetterCenter").Values.Chunk(4).ToArray();
        var hit = Born(graph, package).Select(p => Array.FindIndex(middles, middle => Math.Abs(middle[0] - p.X) < 1e-3 && Math.Abs(middle[1] - p.Y) < 1e-3 && Math.Abs(p.Z) < 1e-3)).ToArray();
        Require(hit.Length == 256 && hit.Distinct().Order().SequenceEqual([0, 1, 2, 3, 4, 5]), $"Particles that are born on a face know the middle of their letter: {string.Join(", ", hit.Distinct().Order())}.");

        // The same with copies: no Point Set has CopyCenter, the model gives it.
        var copies = GeometryValueTests.Copies();
        layer = layer with { ChildGraph = new([copies, mesh], [Wire(copies, mesh)]) };
        var sample = MeshSurfaceFixture.Create();
        graph = ReadPlace(sample with { Nodes = [.. sample.Nodes.Select(node => node.Kind == GraphLayers.AttributeKind ? layer : node)] }, "CopyCenter");
        var centers = GeometryValueTests.Places();
        hit = Born(graph, SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph))).Select(p => Array.FindIndex(centers, at => Math.Abs(at[0] - p.X) < 1e-3 && Math.Abs(at[1] - p.Y) < 1e-3 && Math.Abs(at[2] - p.Z) < 1e-3)).ToArray();
        Require(hit.Length == 256 && hit.All(copy => copy >= 0) && hit.Distinct().Count() == centers.Length, $"Particles that are born on a copy know where it stands: {string.Join(", ", hit.Distinct().Order())}.");
        Console.WriteLine("Letters as shapes: six letters with their attributes, as faces, as closed solids, and as the birth place of particles passed.");

        (double X, double Y, double Z)[] Born(GraphSnapshot effect, byte[] bytes)
        {
            Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
            try
            {
                Check(Export<Advance>("libera_spawnable_host_advance")(host, 0, 0));
                return [.. Positions(host, effect.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id, Export<Count>("libera_spawnable_host_cpu_particle_count"),
                    Export<Particle>("libera_spawnable_host_cpu_particle_at"), memory).Select(p => ((double)p.X, (double)p.Y, (double)p.Z))];
            }
            finally { Marshal.FreeHGlobal(memory); Check(Export<Release>("libera_spawnable_host_release")(host)); }
        }
    }
}
