using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Assets;

// #106 Point Attributes: the CpuPointAttributes sample's per-point graph (one Point Noise picks orange or blue, another goes into alpha)
// compiles to an LFPA rule on its Point Set; the editor's preview runs it as Core does; the native CPU particles are born
// with those colours (the Point Set Weight reads them, so the sparks are born on the patches only).
internal static partial class PointSetCompilationTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int AttributesPreview(byte[] rule, uint ruleBytes, float[] vertices, uint count, float[] colors, float[]? normals);

    public static void PointAttributes()
    {
        var graph = BundledSamples.Open("CpuPointAttributes");
        var table = PointSetTable.Extract(graph);
        var set = table.Find("Patches") ?? throw new InvalidOperationException("The sample names its Point Set.");
        Require(set.AttributeRule is { Length: > 16 } && set.Weighting is { Attribute: 5, Lane: 3, Low: .55f, High: .55f },
            "The Point Set carries its Point Attributes rule and its Point Set Weight.");

        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var preview = Marshal.GetDelegateForFunctionPointer<AttributesPreview>(NativeLibrary.GetExport(library, "libera_point_set_attributes_preview"));
        var vertices = new float[3 * 18];
        for (var point = 0; point < 3; point++)
        {
            vertices[point * 18] = point * .37f;
            vertices[point * 18 + 1] = .5f - point * .21f;
            vertices[point * 18 + 4] = 1;
            for (var lane = 14; lane < 18; lane++) vertices[point * 18 + lane] = 1;
        }
        var colors = new float[12];
        Check(preview(set.AttributeRule!, (uint)set.AttributeRule!.Length, vertices, 3, colors, null));
        for (var point = 0; point < 3; point++)
            Require(OrangeToBlue(colors[point * 4], colors[point * 4 + 1], colors[point * 4 + 2]) && colors[point * 4 + 3] is >= 0 and <= 1,
                $"Point {point} is coloured by the rule: ({string.Join(", ", colors.Skip(point * 4).Take(4))}).");
        Require(colors[3] != colors[7] || colors[7] != colors[11], "Point Noise varies with the position.");
        Require(preview([1, 2, 3], 3, vertices, 3, colors, null) != 0, "A malformed rule is refused.");

        var create = Export<Create>("libera_spawnable_host_create");
        var advance = Export<Advance>("libera_spawnable_host_advance");
        var release = Export<Release>("libera_spawnable_host_release");
        var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
        var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
        var system = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle");
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            for (var step = 1; step <= 4; step++) Check(advance(host, step * .1, .1));
            var id = system.Id.ToByteArray(true);
            Check(count(host, id, out var alive));
            Require(alive > 20, $"The sparks are born ({alive}).");
            var (orange, blue) = (0, 0);
            for (uint index = 0; index < alive; ++index)
            {
                Check(particle(host, id, index, memory));
                var c = Enumerable.Range(0, 4).Select(lane => CpuParticleSnapshotLayout.Lane(memory, 3 + lane)).ToArray();
                Require(OrangeToBlue(c[0], c[1], c[2]), $"Particle {index} has its point's colour ({string.Join(", ", c)}).");
                if (c[0] > .9) orange++;
                if (c[2] > .9) blue++;
            }
            Require(orange > alive / 8 && blue > alive / 8 && orange + blue > alive * .7, $"The patches are clearly orange or blue: {orange} and {blue} of {alive}.");
        }
        finally { Marshal.FreeHGlobal(memory); Check(release(host)); }

        // A second Point Attributes card on the same Point Set is an error that says what to do.
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var attributes = layer.ChildGraph!.Nodes.Single(node => node.Kind.Value == PointSetTable.AttributesKind);
        var second = attributes with { Id = Guid.NewGuid() };
        var edge = layer.ChildGraph.Connections.Single(item => item.TargetNodeId == attributes.Id);
        var doubled = layer.ChildGraph with
        {
            Nodes = [.. layer.ChildGraph.Nodes, second],
            Connections = [.. layer.ChildGraph.Connections.Where(item => item != edge), edge with { TargetNodeId = second.Id },
                new(second.Id, attributes.Id, "value", "points")]
        };
        Expect(() => PointSetTable.Extract(graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = doubled } : node).ToArray() }),
            "one Point Attributes card");
        UserColumns(graph);
        Console.WriteLine("Point Attributes: rule compiled, editor preview, native particles coloured by their points, one card a Point Set, user attribute columns passed.");
    }

    // A colour on the way from orange (1, .3, .03) to blue (.05, .4, 1).
    private static bool OrangeToBlue(double red, double green, double blue)
    {
        var part = (1 - red) / .95;
        return part is > -1e-4 and < 1 + 1e-4 && Math.Abs(green - (.3 + .1 * part)) < 1e-3 && Math.Abs(blue - (.03 + .97 * part)) < 1e-3;
    }

    // #107: the card declares "Glow:Float" on its Render Output; the noise feeds the new attr_Glow pin. The scope gets
    // the column (the first user attribute), the LFPA rule ends with its column table, and the native host loads it.
    private static void UserColumns(GraphSnapshot graph)
    {
        Require(PointAttributeColumns.Parse("Glow:Float, Tint:Float3; Mask") is [{ Name: "Glow", Width: 1 }, { Name: "Tint", Width: 3 }, { Name: "Mask", Width: 1 }],
            "Declarations parse names and types (a missing type is Float).");
        foreach (var (bad, message) in new[] { ("Color:Float", "built-in"), ("Glow, Glow", "twice"), ("Glow:Int", "not Float"), ("1st", "must start") })
            Expect(() => PointAttributeColumns.Parse(bad), message);
        Expect(() => PointAttributeColumns.Parse(new string('a', 59)), "has 59 letters; a name can have 58");
        Require(PointAttributeColumns.MaximumNameLength + PointAttributeColumns.PinPrefix.Length == 63, "The pin of the longest name fits the runtime.");
        Require(PointAttributeColumns.Parse(string.Join(",", Enumerable.Range(0, 300).Select(i => $"A{i}"))).Count == 300, "A card declares as many attributes as one wants.");

        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var card = layer.ChildGraph!.Nodes.Single(node => node.Kind.Value == PointSetTable.AttributesKind);
        var value = card.ChildGraph!;
        var output = value.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var noise = value.Nodes.Single(node => node.Name == "Patches");
        var declared = output with
        {
            Parameters = [.. (output.Parameters ?? []).Where(p => p.Id != PointAttributeColumns.Parameter),
                new NodeParameterSnapshot(PointAttributeColumns.Parameter, "string", System.Text.Json.JsonSerializer.SerializeToElement("Glow:Float"))]
        };
        var pins = RenderGraphSchema.Effective(GraphNodeDefinition.Find(output.Kind)!, declared.Parameters);
        Require(pins.InputPorts!.Any(port => port.Id == "attr_Glow" && port.PortType == "Float"), "The Render Output grows an attr_Glow pin.");
        var newValue = value with
        {
            Nodes = value.Nodes.Select(node => node.Id == output.Id ? declared : node).ToArray(),
            Connections = [.. value.Connections, new(noise.Id, output.Id, "attr_Glow", "value")]
        };
        var newLayer = layer.ChildGraph with { Nodes = layer.ChildGraph.Nodes.Select(node => node.Id == card.Id ? card with { ChildGraph = newValue } : node).ToArray() };
        var withColumn = graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = newLayer } : node).ToArray() };

        var table = PointSetTable.Extract(withColumn);
        Require(table.Columns is [{ Name: "Glow", Width: 1 }] && table.ColumnAttribute("Glow", "test") == PointAttributeColumns.FirstColumn,
            "The scope has the Glow column as the first user attribute.");
        Expect(() => table.ColumnAttribute("Missing", "test"), "Missing");
        var rule = table.Find("Patches")!.AttributeRule!;
        Require(rule.AsSpan(rule.Length - 10, 5).SequenceEqual(new byte[] { 1, 0, 0, 0, 1 }) && rule[^1] == 0,
            "The LFPA rule ends with one column (scope index 0, one lane), then an empty texture table (#102).");

        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(withColumn));
        Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        try { Check(Export<Advance>("libera_spawnable_host_advance")(host, .1, .1)); }
        finally { Check(Export<Release>("libera_spawnable_host_release")(host)); }

        // #356: 40 attributes on one card, each with a noise of its own (past the 32 inputs of before) and the longest name at the end: 41 outputs of one Render Graph, and Core takes them.
        var longest = new string('a', PointAttributeColumns.MaximumNameLength);
        var names = Enumerable.Range(0, 38).Select(i => $"A{i}").Append(longest).ToArray();
        var texts = string.Join(", ", names.Append("Glow").Select(name => $"{name}:Float"));
        var noises = names.Select((_, i) => noise with { Id = Guid.NewGuid(), Parameters = [.. (noise.Parameters ?? []).Where(p => p.Id != "seed"),
            new NodeParameterSnapshot("seed", "int", System.Text.Json.JsonSerializer.SerializeToElement(1000 + i))] }).ToArray();
        var manyOutput = declared with { Parameters = [.. declared.Parameters!.Where(p => p.Id != PointAttributeColumns.Parameter),
            new NodeParameterSnapshot(PointAttributeColumns.Parameter, "string", System.Text.Json.JsonSerializer.SerializeToElement(texts))] };
        var manyValue = newValue with
        {
            Nodes = [.. newValue.Nodes.Select(node => node.Id == output.Id ? manyOutput : node), .. noises],
            Connections = [.. newValue.Connections, .. names.Select((name, i) => new GraphConnectionSnapshot(noises[i].Id, output.Id, PointAttributeColumns.PinPrefix + name, "value"))]
        };
        var many = graph with { Nodes = graph.Nodes.Select(node => node.Id != layer.Id ? node : node with { ChildGraph = layer.ChildGraph with
            { Nodes = layer.ChildGraph.Nodes.Select(item => item.Id == card.Id ? card with { ChildGraph = manyValue } : item).ToArray() } }).ToArray() };
        Require(PointSetTable.Extract(many).ColumnAttribute("Glow", "test") == PointAttributeColumns.FirstColumn + 39, "The fortieth attribute has the fortieth number.");
        bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(many));
        Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out host));
        try { Check(Export<Advance>("libera_spawnable_host_advance")(host, .1, .1)); }
        finally { Check(Export<Release>("libera_spawnable_host_release")(host)); }
    }
}
